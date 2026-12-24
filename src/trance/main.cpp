#include <common/common.h>
#include <common/session.h>
#include <common/session_archive.h>
#include <common/session_json.h>
#include <common/session_legacy.h>
#include <common/util.h>
#include <trance/director.h>
#include <trance/frame_pacer.h>
#include <trance/media/audio.h>
#include <trance/net/command_channel.h>
#include <trance/net/command_protocol.h>
#include <trance/net/mcp_stdio.h>
#include <trance/platform/overlay_hints.h>
#include <trance/playlist_runner.h>
#include <trance/platform/system_control.h>
#include <trance/render/render.h>
#include <trance/runtime_state.h>
#include <trance/theme_bank.h>
#include <trance/ui/app_ui.h>
#include <trance/visual/builtin_patterns.h>
#include <trance/visual/builtin_visuals.h>
#include <trance/visual/cyclers.h>
#include <trance/visual/pattern_compiler.h>
#include <trance/visual/pattern_parser.h>
#include <trance/visual/pattern_preview.h>
#include <trance/visual/render_eval.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>

#include <csignal>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#pragma warning(push, 0)
#include <common/trance.pb.h>
#include <gflags/gflags.h>
#include <SFML/Graphics.hpp>
#include <SFML/Window.hpp>
#pragma warning(pop)

#ifdef _WIN32
// Hybrid-GPU opt-in. These two symbols look like dead code -- nothing in this program
// ever reads them -- but the graphics drivers scan the EXE's export table for them at
// process start, and their absence is what silently strands us on the integrated GPU.
//
// NVIDIA's documented Optimus policy is that an OpenGL application not present in the
// driver's profile database renders on the INTEGRATED adapter; exporting
// NvOptimusEnablement != 0 forces the discrete GPU instead.
// AmdPowerXpressRequestHighPerformance is the equivalent for AMD switchable graphics.
//
// This matters far more than "the frame rate is lower on the iGPU": XR_KHR_opengl_enable
// REQUIRES the runtime to fail xrCreateSession with XR_ERROR_GRAPHICS_DEVICE_INVALID when
// the GL context lives on a different GPU than the one driving the headset, and unlike
// D3D11 (XrGraphicsRequirementsD3D11KHR::adapterLuid) OpenGL exposes NO adapter-selection
// mechanism at all -- XrGraphicsRequirementsOpenGLKHR carries only a version range. The
// ONLY lever an OpenGL XR app has over which GPU it lands on is which one Windows assigns
// the process, i.e. exactly these exports.
//
// Declared as `unsigned long` rather than DWORD deliberately: that is DWORD's exact
// underlying type on Windows, and it keeps <windows.h> out of this translation unit (the
// same reason system_control.h stores its HWND as void*). The driver only reads the
// symbol's name and value.
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

// Overlay mode: the window is click-through by design, so it can never receive its
// own in-window input (the Escape/F2 panel toggle in handle_events() below never
// arrives, nor does the window close button). The user-facing ways out are
// SystemControl: global Shift+F11 (hide, pause, mute) and the Windows tray (Quit,
// or Show control panel). The command channel can also disengage the overlay.
// SIGINT/SIGTERM are not that control. If a console delivers one while the overlay
// started visible, the handler flips this flag so teardown still goes through
// play_session() instead of aborting mid-frame. It does not hide, and it does not
// restore the panel.
std::atomic<bool> g_overlay_stop_requested = false;

extern "C" void overlay_signal_handler(int)
{
  g_overlay_stop_requested = true;
}

static const std::string bad_alloc = "OUT OF MEMORY! TRY REDUCING USAGE IN SETTINGS...";
static const uint32_t async_millis = 10;

std::thread run_async_thread(std::atomic<bool>& running, ThemeBank& bank,
                             sf::Context& upload_context)
{
  // Run the asynchronous load/unload thread.
  return std::thread{[&] {
    if (upload_context.setActive(true)) {
      bank.begin_loader_uploads();
    }
    while (running) {
      try {
        bank.async_update();
      } catch (std::bad_alloc&) {
        std::cerr << bad_alloc << std::endl;
        running = false;
        throw;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(async_millis));
    }
    (void) upload_context.setActive(false);
  }};
}

void show_control_panel(CommandRuntimeState& state, AppUi* app_ui);

// Requested mute is what the user asked for (`--muted`, M, F2, `mute on|off`).
// Effective mute is what is audible: hidden forces silence without overwriting
// the request, so `show` restores the request rather than the forced mute.
void apply_effective_mute(CommandRuntimeState& state, Audio& audio)
{
  const bool effective = state.hidden || state.requested_mute;
  if (audio.Muted() != effective) {
    audio.ToggleMute();
  }
}

void set_requested_mute(CommandRuntimeState& state, Audio& audio, bool muted)
{
  state.requested_mute = muted;
  apply_effective_mute(state, audio);
}

// Returns whether any event arrived, i.e. whether the window might need repainting.
bool handle_events(std::atomic<bool>& running, sf::RenderWindow& window, Director& director,
                   Audio& audio, AppUi* app_ui, CommandRuntimeState& state)
{
  // TRAP 7 OBSERVATION POINT (docs/spec-xr-unified.md). Dragging or resizing the window by
  // its border puts Windows into a MODAL move/size loop INSIDE this pollEvent call: the OS
  // runs its own message loop and does not return until the mouse is released, so the
  // whole frame loop below -- including XR submission -- stalls for the duration of the
  // drag. Nothing SFML-specific; SDL3 has exactly the same pump, so phase 6 does not fix
  // it either.
  //
  // Status: NOT measured on hardware. The stall's existence is a property of the Win32
  // modal loop and needs no measurement; what phase 3 was asked to measure is whether the
  // runtime's reprojection covers it acceptably, and that reading only exists with a
  // headset attached (drag the window for several seconds during playback, watch the
  // runtime performance overlay's reprojection/stale-frame counters). It belongs to the
  // spec's §5 QA matrix pass, and no code is added here on speculation: the standard fix
  // is a WM_ENTERSIZEMOVE timer pumping the frame from inside the modal loop, and the
  // bigger hammer is the XR render thread that trap 8 already names as the escalation
  // path. Whichever is chosen should be chosen from the measurement, not from this
  // comment. Note also that this only affects a WINDOWED run: the default (and the
  // overlay) is borderless fullscreen, which has no drag handles at all.
  bool any = false;
  while (const std::optional event = window.pollEvent()) {
    any = true;
    // ImGui gets first look at input so clicks/typing inside its panels don't also
    // fall through to the F-key/Escape handling below. Null only when the ImGui backend
    // failed to initialise; in overlay mode the click-through window simply never
    // delivers events to this loop while the overlay is engaged.
    if (app_ui) {
      app_ui->process_event(window, *event);
    }
    const auto* key_pressed = event->getIf<sf::Event::KeyPressed>();
    if (event->is<sf::Event::Closed>()) {
      running = false;
    }
    if (key_pressed && key_pressed->code == sf::Keyboard::Key::F1) {
      director.toggle_debug_overlay();
    }
    // Escape quits, like the window close button above. Not while ImGui wants text
    // input: Escape's standard meaning inside an active InputText (e.g. the Session
    // section's Save As field) is "cancel the edit" -- ImGui already consumed it via
    // process_event above, and it must not ALSO tear down the app. With no panel at
    // all (failed ImGui init) there is no edit to cancel, so Escape still quits.
    if (key_pressed && key_pressed->code == sf::Keyboard::Key::Escape &&
        !(app_ui && app_ui->wants_text_input())) {
      running = false;
    }
    // F2 toggles the control panel -- open if closed, close if open. Same text-input
    // carve-out: F2 is not a text key, but a panel that owns the keyboard keeps it.
    // Opening goes through show_control_panel() rather than a bare toggle so it obeys
    // the one policy every show-the-panel path obeys: disengage the overlay first, and
    // take focus (#39). A bare toggle here could open the panel over a click-through
    // window -- drawn, unclickable, and with the seam none the wiser.
    if (key_pressed && key_pressed->code == sf::Keyboard::Key::F2 && app_ui &&
        !app_ui->wants_text_input()) {
      if (app_ui->visible()) {
        app_ui->set_visible(false);
      } else {
        show_control_panel(state, app_ui);
      }
    }
    if (key_pressed && key_pressed->code == sf::Keyboard::Key::M) {
      set_requested_mute(state, audio, !state.requested_mute);
    }
    if (const auto* resized = event->getIf<sf::Event::Resized>()) {
      glViewport(0, 0, resized->size.x, resized->size.y);
    }
  }
  return any;
}

// Command dispatch threading (docs/spec-mcp-ambient-daemon.md sec 2): CommandChannel's
// reader thread only ever pushes raw lines; the mailbox is drained and every verb
// dispatched from the main loop right after handle_events(), so only the render thread
// touches Director/Audio. The shared state lives in trance/runtime_state.h.

// The one policy invariant shared by every "show the panel" path (`ui on` verb, the
// tray's Show-control-panel item): a click-through window can't host an
// interactive panel, so showing the panel implies disengaging the overlay first --
// showing one anyway strands it on-screen, drawn but unclickable (and on Windows, once
// a click falls through and focus moves away, the window can never be re-focused by
// clicking, so not even F2-the-key could close it). Showing the panel likewise implies
// un-hiding: a panel on an invisible window is equally unreachable.
// Showing the panel also implies TAKING FOCUS: the paths that get here left the window
// unfocused by construction (the tray menu foregrounds its hidden helper window; the
// Win32 overlay clear restores styles without activation), and imgui-SFML drops every
// mouse event while its focus latch is false -- a drawn-but-unclickable panel. Only the
// request is recorded here; the apply seam grabs focus once the window is actually
// interactive again (#39).
void show_control_panel(CommandRuntimeState& state, AppUi* app_ui)
{
  state.overlay_on = false;
  state.hidden = false;
  state.focus_requested = true;
  if (app_ui) {
    app_ui->set_visible(true);
  }
}

// pause/stop suspends the audible side (music channels + entrainment bed); the
// playlist clock is frozen separately in the main loop. Shared by the command verbs
// and the SystemControl (tray/hotkey) requests, so every control surface gets
// identical pause semantics.
// While hidden, only the INTENT flag changes: the hide seam owns the audio pause
// (hidden means idle no matter what the paused flag says -- the frame drain gates
// on paused-or-hidden), and `show` applies whatever pause intent the user last
// expressed. That's what lets a pause/resume commanded while hidden -- or batched
// in the same drain as `show` -- survive the restore instead of being clobbered
// by a hide-time stash.
void set_paused(CommandRuntimeState& state, Audio& audio, bool paused)
{
  if (paused == state.paused) {
    return;
  }
  state.paused = paused;
  if (!state.hidden) {
    paused ? audio.PauseAll() : audio.ResumeAll();
  }
}

// Splits a comma-separated verb argument (`theme pin A,B`, `text pin one,two,three`) into
// trimmed, non-empty items. Commas rather than spaces because both of these take values
// that legitimately contain spaces -- a theme folder called "Deep Blue", a phrase to
// display -- so whitespace cannot be the separator.
std::vector<std::string> split_commas(const std::string& value)
{
  std::vector<std::string> out;
  std::size_t start = 0;
  while (start <= value.size()) {
    auto comma = value.find(',', start);
    auto end = comma == std::string::npos ? value.size() : comma;
    auto item = value.substr(start, end - start);
    auto first = item.find_first_not_of(" \t");
    auto last = item.find_last_not_of(" \t");
    if (first != std::string::npos) {
      out.push_back(item.substr(first, last - first + 1));
    }
    if (comma == std::string::npos) {
      break;
    }
    start = comma + 1;
  }
  return out;
}

std::string execute_command(const command_protocol::ParsedCommand& cmd, Director& director,
                            Audio& audio, ThemeBank& themes,
                            const ScreenRenderer& renderer, AppUi* app_ui,
                            CommandRuntimeState& state,
                            const std::chrono::steady_clock::time_point& start_time,
                            const std::function<trance_pb::Program*()>& active_program,
                            const std::function<void()>& apply_program_change)
{
  using command_protocol::Verb;
  if (!cmd.ok) {
    return command_protocol::format_err(cmd.error);
  }
  switch (cmd.verb) {
  case Verb::kPause:
    set_paused(state, audio, true);
    return command_protocol::format_ok();
  case Verb::kResume:
    set_paused(state, audio, false);
    return command_protocol::format_ok();
  case Verb::kOverlayOn:
    state.overlay_on = true;
    return command_protocol::format_ok();
  case Verb::kOverlayOff:
    state.overlay_on = false;
    return command_protocol::format_ok();
  case Verb::kOverlayOpacity:
    state.overlay_opacity = cmd.number;
    return command_protocol::format_ok();
  case Verb::kHide:
  case Verb::kShow:
    // Silent-running primitive (spec sec 4): idempotent -- both verbs just write the
    // hidden intent; the apply seam in the main loop hides/shows the window, applies
    // effective mute (hidden or the user's requested mute), and no-ops when the state
    // already matches. Hiding blanks the
    // headset too, via the layerless frames the paused/hidden render path submits.
    state.hidden = cmd.verb == Verb::kHide;
    return command_protocol::format_ok();
  case Verb::kLoadPattern: {
    std::ifstream f{cmd.value};
    if (!f) {
      return command_protocol::format_err("load pattern: could not open " + cmd.value);
    }
    std::string source{std::istreambuf_iterator<char>{f}, std::istreambuf_iterator<char>{}};
    auto error = director.force_pattern_from_source(source, cmd.value);
    if (!error.empty()) {
      return command_protocol::format_err("load pattern: " + error);
    }
    return command_protocol::format_ok();
  }
  case Verb::kLoadPatternSource: {
    // Inline v3 source over the wire (#59). The engine API underneath has always been
    // source-text-in -- the file verb above reads a file to a string and calls exactly this
    // -- so a controller that isn't this machine no longer has to materialise a file
    // somewhere trance can see it just to try a pattern.
    //
    // The channel is line-based, and v3 treats newlines as ordinary whitespace, so a
    // single-line source parses as-is. `\n` (two characters) is translated for the one case
    // that genuinely needs a line break: a `#` comment, which otherwise swallows the whole
    // rest of the pattern.
    std::string source;
    source.reserve(cmd.value.size());
    for (std::size_t i = 0; i < cmd.value.size(); ++i) {
      if (cmd.value[i] == '\\' && i + 1 < cmd.value.size() && cmd.value[i + 1] == 'n') {
        source += '\n';
        ++i;
        continue;
      }
      source += cmd.value[i];
    }
    auto error = director.force_pattern_from_source(source, "(inline)");
    if (!error.empty()) {
      return command_protocol::format_err("load pattern source: " + error);
    }
    return command_protocol::format_ok("pinned the inline pattern (`unload pattern` releases it)");
  }
  case Verb::kUnloadPattern:
    // Idempotent, like hide/show: a release with nothing forced is a fine thing for a
    // controller to say when it doesn't know the current state.
    if (!director.visual_forced()) {
      return command_protocol::format_ok("nothing was forced");
    }
    director.clear_forced_visual();
    return command_protocol::format_ok("released; back to the program's visual schedule");
  case Verb::kThemes: {
    // One line, like every other reply (spec sec 3), so a 43-theme session comes back as
    // one long line rather than a stream a client would have to know when to stop reading.
    // Markers: * pinned, + live on a lane right now, ! nothing to draw (unpinnable).
    auto listing = themes.list_themes();
    std::ostringstream out;
    out << "count=" << listing.size() << " pin=";
    const auto& pin = themes.runtime_theme_pin();
    if (pin.empty()) {
      out << "-";
    }
    for (std::size_t i = 0; i < pin.size(); ++i) {
      out << (i ? "," : "") << pin[i];
    }
    out << " themes=";
    for (std::size_t i = 0; i < listing.size(); ++i) {
      const auto& theme = listing[i];
      out << (i ? "," : "") << theme.name << ":" << theme.weight << (theme.pinned ? "*" : "")
          << (theme.live ? "+" : "") << (theme.drawable ? "" : "!");
    }
    return command_protocol::format_ok(out.str());
  }
  case Verb::kThemePin: {
    auto names = split_commas(cmd.value);
    auto error = themes.set_runtime_theme_pin(names);
    if (!error.empty()) {
      return command_protocol::format_err("theme pin: " + error);
    }
    // The swap is not instant and saying so is the point: the bank has to load the theme
    // before it can put it on a lane, so a controller that screenshots immediately would
    // otherwise read the old theme as a failed pin.
    const auto& pinned = themes.runtime_theme_pin();
    if (pinned.size() == 1) {
      return command_protocol::format_ok("pinned " + pinned[0] +
                                         " to both live theme slots (takes a few seconds to load in)");
    }
    if (pinned.size() == 2) {
      return command_protocol::format_ok("pinned " + pinned[0] + " and " + pinned[1] +
                                         " to one live theme slot each (takes a few seconds to load in)");
    }
    return command_protocol::format_ok("pinned " + std::to_string(pinned.size()) +
                                       " themes; the two live slots lottery among them "
                                       "(takes a few seconds to load in)");
  }
  case Verb::kThemeUnpin: {
    const bool was_pinned = !themes.runtime_theme_pin().empty();
    themes.clear_runtime_theme_pin();
    return command_protocol::format_ok(was_pinned ? "back to the program's theme rotation"
                                                  : "no runtime theme pin was set");
  }
  case Verb::kVisuals: {
    // The built-in names existed only in --visual's help text and one error message; the
    // active program's custom patterns were not discoverable at all. Both are valid
    // arguments to `visual`, so both are listed. Marker: * currently playing.
    std::ostringstream out;
    const auto& program = director.program();
    out << "forced=" << (director.visual_forced() ? "yes" : "no") << " builtins=";
    bool first = true;
    for (const auto& visual : builtin_visuals()) {
      uint32_t weight = 0;
      for (const auto& config : program.visual_type()) {
        if (config.type() == visual.type) {
          weight = config.random_weight();
        }
      }
      out << (first ? "" : ",") << visual.name << ":" << weight
          << (director.current_builtin_type() == visual.type ? "*" : "");
      first = false;
    }
    out << " customs=";
    if (program.custom_visual_pattern().empty()) {
      out << "-";
    }
    first = true;
    for (const auto& custom : program.custom_visual_pattern()) {
      out << (first ? "" : ",") << custom.name() << ":"
          << (custom.enabled() ? custom.random_weight() : 0)
          << (director.current_custom_name() == custom.name() ? "*" : "");
      first = false;
    }
    return command_protocol::format_ok(out.str());
  }
  case Verb::kVisual: {
    // Runtime twin of --visual (#59), extended to the active program's custom patterns:
    // both are things `visuals` lists, so both have to be things this accepts, or the
    // listing is half a lie. Same force semantics either way -- released by
    // `unload pattern`.
    for (const auto& visual : builtin_visuals()) {
      if (visual.name == cmd.value) {
        director.force_builtin_visual(visual.type);
        return command_protocol::format_ok("forced built-in " + cmd.value +
                                           " (`unload pattern` releases it)");
      }
    }
    for (const auto& custom : director.program().custom_visual_pattern()) {
      if (custom.name() == cmd.value) {
        auto error = director.force_pattern_from_source(custom.source_text(), custom.name());
        if (!error.empty()) {
          return command_protocol::format_err("visual: pattern '" + cmd.value + "' " + error);
        }
        return command_protocol::format_ok("forced custom pattern " + cmd.value +
                                           " (`unload pattern` releases it)");
      }
    }
    std::string valid;
    for (const auto& visual : builtin_visuals()) {
      valid += (valid.empty() ? "" : ", ");
      valid += visual.name;
    }
    return command_protocol::format_err("visual: no built-in or custom pattern named '" +
                                        cmd.value + "'. Built-ins: " + valid +
                                        " (send `visuals` for this program's customs too)");
  }
  case Verb::kTextPin: {
    auto words = split_commas(cmd.value);
    if (words.empty()) {
      return command_protocol::format_err("text pin: no words given (`text unpin` to release)");
    }
    themes.set_pinned_text(words);
    return command_protocol::format_ok("every text draw now serves from " +
                                       std::to_string(words.size()) +
                                       " pinned word(s); `text unpin` releases");
  }
  case Verb::kTextUnpin: {
    const bool was_pinned = !themes.pinned_text().empty();
    themes.set_pinned_text({});
    return command_protocol::format_ok(was_pinned ? "back to the themes' own text"
                                                  : "no pinned text was set");
  }
  case Verb::kStatus: {
    auto uptime = std::chrono::duration_cast<std::chrono::seconds>(
                      std::chrono::steady_clock::now() - start_time)
                      .count();
    std::ostringstream out;
    out << "visual=" << director.status_visual_name() << " bed="
        << (director.status_bed_active() ? "on" : "off") << " bed_muted="
        << (audio.bed_muted() ? "on" : "off") << " muted="
        << (audio.Muted() ? "on" : "off") << " overlay="
        << (state.overlay_on ? "on" : "off") << " hidden="
        << (state.hidden ? "on" : "off") << " uptime=" << uptime
        // The headset output, as the hot-attach machine currently sees it:
        // off|unattached|attached|attached-idle (see ScreenRenderer::xr_status). This is
        // the only external view of attach/detach, which is why the QA matrix's
        // kill-Link and hot-attach scenarios can be watched from a socket at all.
        << " xr=" << renderer.xr_status();
    // ThemeBank's four queue slots (prev|primary|alternate|next), so an external
    // controller -- and the test harness -- can watch theme rotation happen.
    auto snap = themes.debug_snapshot();
    out << " themes=";
    for (std::size_t i = 0; i < snap.slots.size(); ++i) {
      out << (i ? "|" : "") << (snap.slots[i].valid ? snap.slots[i].name : "(empty)");
    }
    // The two runtime content overrides (#59), so a controller can tell "the session looks
    // like this" from "someone pinned it that way" without asking two more questions.
    out << " themepin=";
    const auto& pin = themes.runtime_theme_pin();
    if (pin.empty()) {
      out << "-";
    }
    for (std::size_t i = 0; i < pin.size(); ++i) {
      out << (i ? "," : "") << pin[i];
    }
    out << " text="
        << (themes.pinned_text().empty() ? std::string{"theme"}
                                         : "pinned:" + std::to_string(themes.pinned_text().size()));
    out << " " << themes.rotation_status();
    return command_protocol::format_ok(out.str());
  }
  case Verb::kUiOn:
  case Verb::kUiOff:
    // The panel exists on every run now that there is no VR mode to lack one; the only
    // way to get here without it is an ImGui backend that failed to initialise, which
    // main.cpp already warned about on stderr.
    if (!app_ui) {
      return command_protocol::format_err("ui: unavailable (the F2 panel failed to "
                                          "initialize this run)");
    }
    if (cmd.verb == Verb::kUiOn) {
      show_control_panel(state, app_ui);
    } else {
      app_ui->set_visible(false);
    }
    return command_protocol::format_ok();
  case Verb::kScreenshot:
    // Consumed by the pre-display hook during the desktop pass, which every frame ends
    // with -- there is no configuration left in which the request is never served.
    state.screenshot_path = cmd.value;
    return command_protocol::format_ok("writing " + cmd.value + " after the next frame");
  case Verb::kMuteOn:
  case Verb::kMuteOff: {
    // Set-to-state over the same toggle the M key / F2 checkbox drive, so the verb
    // is idempotent and the surfaces can never disagree.
    set_requested_mute(state, audio, cmd.verb == Verb::kMuteOn);
    return command_protocol::format_ok();
  }
  case Verb::kBedMuteOn:
  case Verb::kBedMuteOff:
    // Bed only. Does not clear the program and does not mute theme audio.
    audio.set_bed_muted(cmd.verb == Verb::kBedMuteOn);
    return command_protocol::format_ok();
  case Verb::kAdvance:
    themes.request_advance();
    return command_protocol::format_ok("theme advance requested");
  case Verb::kBedOn: {
    auto* program = active_program();
    if (!program) {
      return command_protocol::format_err("bed: no active session program");
    }
    // Same contract as the F2 "Enable bed" button: absent block = no bed, and
    // enabling writes the stock default bed. Idempotent when a bed already exists.
    if (program->entrainment().layer_size() == 0) {
      *program->mutable_entrainment() = default_entrainment_bed();
      apply_program_change();
    }
    return command_protocol::format_ok();
  }
  case Verb::kBedOff: {
    auto* program = active_program();
    if (!program) {
      return command_protocol::format_err("bed: no active session program");
    }
    if (program->has_entrainment()) {
      program->clear_entrainment();
      apply_program_change();
    }
    return command_protocol::format_ok();
  }
  case Verb::kBedMaster: {
    auto* program = active_program();
    if (!program) {
      return command_protocol::format_err("bed: no active session program");
    }
    if (program->entrainment().layer_size() == 0) {
      return command_protocol::format_err("bed master: bed is off (send `bed on` first)");
    }
    program->mutable_entrainment()->set_master_db(cmd.number);
    apply_program_change();
    return command_protocol::format_ok();
  }
  case Verb::kBedLayers: {
    // The read half of the bed layers' CRUD (#60). Without it `bed layer remove` was
    // irreversible (the removed layer's parameters could not be read first, so it could not
    // be rebuilt) and a `level` change unrestorable, and the only way to learn how many
    // layers exist was to call a MUTATING verb and read its layers=N return.
    auto* program = active_program();
    if (!program) {
      return command_protocol::format_err("bed: no active session program");
    }
    const auto& entrainment = program->entrainment();
    std::ostringstream out;
    out << "layers=" << entrainment.layer_size() << " master_db=";
    // 0 in the proto means "unset, use the default" -- reported as the default it resolves
    // to, since a controller restoring a value needs the number that is actually in effect.
    if (entrainment.master_db() != 0.f) {
      out << entrainment.master_db();
    } else {
      out << "-28(default)";
    }
    for (int i = 0; i < entrainment.layer_size(); ++i) {
      const auto& layer = entrainment.layer(i);
      out << " [" << i << "] carrier=" << layer.center_hz() << " binaural=" << layer.binaural_hz()
          << " pulse=" << layer.pulse_hz() << " level=";
      if (layer.amplitude_db() != 0.f) {
        out << layer.amplitude_db();
      } else {
        out << "0(unset)";
      }
    }
    return command_protocol::format_ok(out.str());
  }
  case Verb::kBedLayerAdd: {
    auto* program = active_program();
    if (!program) {
      return command_protocol::format_err("bed: no active session program");
    }
    // Same seed as the F2 "+ add layer" button.
    auto* layer = program->mutable_entrainment()->add_layer();
    layer->set_center_hz(200.f);
    layer->set_binaural_hz(3.f);
    layer->set_amplitude_db(-6.f);
    apply_program_change();
    return command_protocol::format_ok(
        "layers=" + std::to_string(program->entrainment().layer_size()));
  }
  case Verb::kBedLayerRemove: {
    auto* program = active_program();
    if (!program) {
      return command_protocol::format_err("bed: no active session program");
    }
    auto* entrainment = program->mutable_entrainment();
    if (cmd.index >= entrainment->layer_size()) {
      return command_protocol::format_err(
          "bed layer remove: no layer " + std::to_string(cmd.index) + " (bed has " +
          std::to_string(entrainment->layer_size()) + ")");
    }
    entrainment->mutable_layer()->DeleteSubrange(cmd.index, 1);
    apply_program_change();
    return command_protocol::format_ok(
        "layers=" + std::to_string(entrainment->layer_size()));
  }
  case Verb::kBedLayerSet: {
    auto* program = active_program();
    if (!program) {
      return command_protocol::format_err("bed: no active session program");
    }
    auto* entrainment = program->mutable_entrainment();
    if (cmd.index >= entrainment->layer_size()) {
      return command_protocol::format_err(
          "bed layer: no layer " + std::to_string(cmd.index) + " (bed has " +
          std::to_string(entrainment->layer_size()) + ")");
    }
    auto* layer = entrainment->mutable_layer(cmd.index);
    if (cmd.value == "carrier") {
      layer->set_center_hz(cmd.number);
    } else if (cmd.value == "binaural") {
      layer->set_binaural_hz(cmd.number);
    } else if (cmd.value == "pulse") {
      layer->set_pulse_hz(cmd.number);
    } else {
      layer->set_amplitude_db(cmd.number);
    }
    apply_program_change();
    return command_protocol::format_ok();
  }
  case Verb::kBedPresets: {
    std::ostringstream out;
    out << "presets=";
    for (int i = 0; i < bed_preset_count(); ++i) {
      if (i) {
        out << ",";
      }
      out << bed_preset_at(i).name;
    }
    return command_protocol::format_ok(out.str());
  }
  case Verb::kBedPreset: {
    auto* program = active_program();
    if (!program) {
      return command_protocol::format_err("bed: no active session program");
    }
    const BedPreset* preset = find_bed_preset(cmd.value);
    if (!preset) {
      std::ostringstream err;
      err << "bed preset: unknown preset: " << cmd.value << " (";
      for (int i = 0; i < bed_preset_count(); ++i) {
        if (i) {
          err << ", ";
        }
        err << bed_preset_at(i).name;
      }
      err << ")";
      return command_protocol::format_err(err.str());
    }
    // Same overwrite as the F2 combo: layers only. master_db is not written,
    // including the 0-means-default sentinel on a bed that was off.
    apply_bed_preset(*program->mutable_entrainment(), *preset);
    apply_program_change();
    return command_protocol::format_ok("preset=" + std::string(preset->name) +
                                       " layers=" + std::to_string(preset->layer_count));
  }
  case Verb::kUnknown:
    break;
  }
  return command_protocol::format_err("unhandled verb");
}

// Drains every line CommandChannel has received since the last frame, parses + dispatches
// each one, and replies exactly once per command -- spec sec 3 ("always exactly one line
// back per command line in"). Render-thread only (see CommandRuntimeState comment above).
// Returns whether there were any.
bool handle_commands(CommandChannel& channel, Director& director, Audio& audio,
                     ThemeBank& themes, const ScreenRenderer& renderer, AppUi* app_ui,
                     CommandRuntimeState& state,
                     const std::chrono::steady_clock::time_point& start_time,
                     const std::function<trance_pb::Program*()>& active_program,
                     const std::function<void()>& apply_program_change)
{
  const auto commands = channel.drain();
  for (const auto& command : commands) {
    auto parsed = command_protocol::parse_command(command.line);
    auto reply = execute_command(parsed, director, audio, themes, renderer, app_ui,
                                 state, start_time,
                                 active_program, apply_program_change);
    channel.reply(command.conn_id, reply);
  }
  return !commands.empty();
}

// `session` is non-const (and `session_path`/`sidecar` are threaded through) for the F2
// UI: its Program/Themes sections mutate the proto in place and its autosave writes it
// back to `session_path` with the sidecar (pattern files / scan-dir themes round-trip,
// and the loaded file is treated as live state, not an unsaved document). Director/
// ThemeBank keep their const refs -- in-place field mutation keeps map value addresses
// stable, and the UI never reorders/erases map entries. `system` is non-const (and
// `system_path` threaded through) for the same reason: the UI's System section edits
// windowed/eye-spacing in place and persists them back via save_system.
void play_session(const std::string& root_path, trance_pb::Session& session,
                  const std::string& session_path, SessionJsonSidecar& sidecar,
                  trance_pb::System& system, const std::string& system_path,
                  const std::map<std::string, std::string> variables,
                  const std::function<void(Director&)>& visual_override = {},
                  const OverlayConfig& overlay = {}, uint16_t command_port = 0,
                  bool mcp_stdio = false, bool start_hidden = false, bool start_muted = false)
{
  // Command channel: constructed here, before ThemeBank/renderer/window, so the socket
  // is live and testable (netcat/pytest, spec sec 6) even in configurations where window
  // creation would fail headlessly (e.g. no X11/DISPLAY) -- the reader thread has no
  // dependency on SFML or Director. Verb EXECUTION against Director still only happens
  // once the main loop below starts draining it, per the spec's threading invariant.
  std::unique_ptr<CommandChannel> command_channel;
  if (command_port) {
    try {
      command_channel.reset(new CommandChannel(command_port));
      std::cout << "command channel: listening on 127.0.0.1:" << command_port << std::endl;
    } catch (const std::runtime_error& e) {
      std::cerr << "command channel: " << e.what() << std::endl;
    }
  }
  // MCP over stdio (--mcp): same mailbox shape as the socket channel, same drain point,
  // same verb execution -- the only differences are the transport (our own stdin/stdout,
  // owned by the MCP host that launched us) and that stdin EOF is a quit request.
  // main() has already re-pointed std::cout at stderr in this mode, so the prints above
  // and below cannot pollute the JSON-RPC stream.
  std::unique_ptr<McpStdio> mcp;
  if (mcp_stdio) {
    mcp.reset(new McpStdio());
    std::cerr << "mcp: serving on stdio (beta)" << std::endl;
  }
  CommandRuntimeState command_state;
  // Seed the live overlay state from the startup flags so `status` reports --overlay
  // mode correctly and the first runtime toggle diffs against reality (see the apply
  // seam in the main loop below).
  // --mcp / --hidden disengages a startup overlay. The hide seam will not run
  // (hidden already matches hidden_applied), so the intent starts clear and the
  // hints are removed once the window exists.
  command_state.overlay_on = overlay.enabled && !start_hidden;
  command_state.overlay_opacity = overlay.opacity;
  // --hidden and --mcp: seed the hide intent. hidden_applied starts equal to this,
  // so the first seam does not run a second hide and does not treat the startup
  // mute as something `show` should restore. An immediate `show` in the first
  // command drain (hidden false, applied true) takes the show branch and maps
  // the window. --muted is the requested mute and survives that show.
  command_state.hidden = start_hidden;
  command_state.requested_mute = start_muted;
  const auto command_start_time = std::chrono::steady_clock::now();

  PlaylistRunner playlist{session, variables};

  auto program = [&]() -> const trance_pb::Program& {
    static const auto default_session = get_default_session();
    static const auto default_program = default_session.program_map().find("default")->second;
    if (!playlist.current().has_standard()) {
      return default_program;
    }
    auto it = session.program_map().find(playlist.current().standard().program());
    if (it == session.program_map().end()) {
      return default_program;
    }
    return it->second;
  };

  // theme_tiers: how each pool splits into own-vs-inherited content, so selection can
  // honour the rotation weights inside an inherited pool instead of sampling by raw file
  // count. Empty for a session with no inheritance, which is the flat behaviour.
  const auto display = sf::VideoMode::getDesktopMode().size;
  ThemeLoadOptions load_options;
  load_options.initial_images = 2;
  load_options.display_width = std::max(1920u, display.x);
  load_options.display_height = std::max(1080u, display.y);
  auto theme_bank =
      std::make_unique<ThemeBank>(root_path, session, system, program(), sidecar.theme_tiers,
                                  sidecar.text_tiers, sidecar.animation_tiers, sidecar.audio_tiers,
                                  load_options);

  // One renderer, always: the window and its GL context exist on every run
  // (docs/spec-xr-unified.md sec 1). A headset is an OUTPUT attached to that same
  // context, never a replacement for it -- there is no VR mode, no renderer selection and
  // no configuration item (D2).
  std::unique_ptr<ScreenRenderer> renderer{new ScreenRenderer{system, overlay, start_hidden}};
  if (start_hidden && overlay.enabled) {
    clear_overlay_hints(renderer->window().getNativeHandle(), false);
  }
  // NOTHING is attached here, and nothing is decided here either (spec phase 4): the
  // renderer's own update() runs a background probe every 5 s for the whole run, so a
  // headset plugged in, or a Link started, ten minutes from now attaches without a
  // restart -- and the startup banner this replaced ("no headset output this run") would
  // have been a lie in exactly that case. The probe prints its own one-line diagnosis on
  // stderr when it decides something, once per state, and the F2 panel's persistent
  // banner (#41) reads the live answer through the callback handed to AppUi below.

  // Constructed before Director because Director holds it by reference (the grammar's
  // theme-audio verbs relay through it) and must not outlive it. Audio itself has no
  // window/GL dependency, so it is free to come first.
  Audio audio{root_path};
  Director director{session, system, *theme_bank, program(), *renderer, audio};
  if (visual_override) {
    visual_override(director);
  }

  // Overlay mode is click-through, so it can never receive its own in-window input
  // (see overlay_signal_handler above) -- the ways out all live outside the window:
  // SystemControl's tray icon (Quit / Show control panel), the global Shift+F11
  // hide-everything toggle, the command channel, or signals.
  if (overlay.enabled && !start_hidden) {
    g_overlay_stop_requested = false;
    std::signal(SIGINT, overlay_signal_handler);
    std::signal(SIGTERM, overlay_signal_handler);
    std::cout << "overlay mode: tray icon to quit (Windows); Shift+F11 hides "
                 "everything (press again to restore)"
              << std::endl;
  }

  // ImGui in-app UI, F2-toggled. Stood up UNCONDITIONALLY -- including --overlay startup
  // mode, where the engaged click-through window never delivers input (the panel is
  // unreachable and the apply seam below collapses it on engage) but SystemControl's tray
  // (Show control panel) or the command channel can disengage the overlay at runtime and
  // the panel must exist to serve as the control surface afterwards; and including runs
  // with a headset attached, which is the headline capability of the unification: the F2
  // panel lives on the desktop window's own pass and its edits apply live to both outputs
  // while the session plays in the headset.
  // Mutable mirror of the program() lambda above, for the UI's Program/Themes
  // sections AND the command channel's `bed ...` verbs: resolves the ACTIVE program
  // in the session's program_map, or nullptr when the built-in default fallback is
  // playing (the panel disables itself; the verbs reply err).
  std::function<trance_pb::Program*()> active_program = [&]() -> trance_pb::Program* {
    if (!playlist.current().has_standard()) {
      return nullptr;
    }
    auto it = session.mutable_program_map()->find(playlist.current().standard().program());
    if (it == session.mutable_program_map()->end()) {
      return nullptr;
    }
    return &it->second;
  };
  // Live apply after a UI or command-channel program edit: the same ThemeBank/
  // Director/entrainment refresh the playlist-switch path (on_playlist_enter below)
  // does. The bed refresh matters for the F2 Audio section and the `bed` verbs;
  // EntrainmentStream::Configure no-ops on an unchanged config, so program edits
  // that don't touch the bed cost nothing here.
  std::function<void()> on_program_change = [&] {
    theme_bank->set_program(program());
    director.set_program(program());
    audio.SetEntrainment(program().entrainment());
    // Configure starts a stream that was not already playing. A hidden or
    // explicit pause must still be silent after a bed edit; show resumes only
    // when the pause flag is clear.
    if (command_state.hidden || command_state.paused) {
      audio.PauseAll();
    }
  };

  std::unique_ptr<AppUi> app_ui;
  app_ui.reset(new AppUi(session, session_path, root_path, sidecar, system, system_path,
                         command_state, on_program_change, active_program,
                         [&renderer] { return renderer->xr_status_detail(); }));
  if (!app_ui->init(renderer->window())) {
    std::cerr << "warning: ImGui-SFML init failed; F2 UI unavailable this run" << std::endl;
    app_ui.reset();
  }
  // The hook also serves the `screenshot` verb: it runs after the scene (and ImGui) draw
  // but before the buffer swap, so glReadPixels sees the exact composited frame -- works
  // even when the physical display is locked or there's no compositor to grab from. It
  // runs in the desktop pass, which every frame ends with whether or not a headset is
  // attached, so both the panel and the screenshot are unconditional now.
  auto save_pending_screenshot = [&] {
    if (command_state.screenshot_path.empty()) {
      return;
    }
    save_window_screenshot(renderer->window(), command_state.screenshot_path);
    command_state.screenshot_path.clear();
  };
  renderer->set_ui_hook([&] {
    if (app_ui) {
      app_ui->render(renderer->window());
    }
    save_pending_screenshot();
  });
  sf::Clock ui_clock;

  // System tray icon (Windows) + global Shift+F11 hide-everything toggle (Win32/X11):
  // the out-of-window control surface -- the only kind that keeps working while the
  // overlay is click-through.
  SystemControl system_control;

  std::atomic<bool> running = true;
  // The loader thread uploads textures through this context, which shares them with the
  // window's like every SFML context. It is created here because it owns a hidden window,
  // which on Windows needs a thread that handles messages.
  sf::Context upload_context;
  if (!upload_context.setActive(false) || !renderer->window().setActive(true)) {
    std::cerr << "couldn't restore the window's OpenGL context" << std::endl;
  }
  auto async_thread = run_async_thread(running, *theme_bank, upload_context);
  // Mute and pause before the first audible call. SetEntrainment can start a
  // stream that PauseAll had already stopped, so pause again afterwards.
  apply_effective_mute(command_state, audio);
  if (start_hidden) {
    audio.PauseAll();
  }
  audio.TriggerEvents(playlist.current());
  audio.SetEntrainment(program().entrainment());
  if (start_hidden) {
    audio.PauseAll();
  }
  std::cerr << "playlist: " << session.first_playlist_item() << '\n';

  // Live overlay: what's actually applied to the window right now, seeded from the
  // startup flags. The `overlay` verbs and the F2 UI's Overlay section only write
  // command_state; the apply seam in the loop below diffs against these two and pushes
  // any change onto the native window.
  bool overlay_applied = overlay.enabled && !start_hidden;
  float overlay_opacity_applied = overlay.opacity;
  // One-shot "re-run apply_overlay_hints even though nothing changed", consumed by the
  // overlay seam. Seeded from --overlay because ScreenRenderer's constructor applies the
  // hints while the window is still UNMAPPED and Director's constructor then makes it
  // visible: on Win32 that map is exactly when DWM re-evaluates the window and can drop
  // the layered alpha (the window comes up opaque, and the F2 slider then no-ops because
  // the stored opacity already equals the intended one). Re-asserting once on the first
  // loop iteration closes that gap; the hide seam re-arms it for the same reason after a
  // restore (#39).
  bool overlay_reassert_pending = overlay.enabled && !start_hidden;
  // Hide-everything: what's actually applied to the window right now. Mute restore
  // is command_state.requested_mute, not whatever silence the hide forced. Pause
  // needs no stash:
  // hiding leaves command_state.paused untouched as the user's pause INTENT (the frame
  // drain below idles on paused-OR-hidden), so pause/resume commanded while hidden --
  // or batched in the same drain as `show` -- survives the restore.
  bool hidden_applied = start_hidden;
  // Set by the seam's show branch: the restored window's back buffer is stale
  // (nothing rendered while hidden), so force one composited frame this iteration
  // even if playback stays paused -- un-hide must never present a black/stale frame.
  bool show_fresh_frame = false;
  // One content tick when a show makes the window presentable again, including
  // a show that stays paused. Separate from show_fresh_frame, which stays set
  // until a desktop pass actually presents and would otherwise keep advancing
  // a minimized headset session.
  bool activate_playback = false;
  // When a paused window with the panel closed is next repainted unprompted.
  auto next_still_repaint = std::chrono::steady_clock::now();
  // Frame-budget warning. Late is sticky until a content frame fits again, and the
  // stderr line repeats at most once a second.
  bool frame_late = false;
  // When the last playing frame was presented. Unset across a pause, a hide or an
  // iteration that drew nothing, so the time spent there is not a late frame.
  std::optional<std::chrono::steady_clock::time_point> presented_at;
  auto frame_late_log = std::chrono::steady_clock::now();

  try {
    FramePacer pacer;
    // Playback seconds elapsed since the last presented frame -- the render-mutation
    // epoch's input (trap 1). Reset every time a frame is rendered.
    double pending_render_seconds = 0.;
    // One clock: real time, from a clock nobody can set. Whole milliseconds are enough for
    // the playlist and theme rotation but not for pacing, where a frame is 16.7 of them.
    using PlaybackClock = std::chrono::steady_clock;
    auto to_ms = [](PlaybackClock::time_point time) {
      return std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch())
          .count();
    };
    auto clock_time = [&] { return to_ms(PlaybackClock::now()); };
    auto last_time = PlaybackClock::now();
    playlist.start(clock_time());
    // Side effects per newly-entered playlist item: audio events, the program push
    // into ThemeBank/Director, entrainment refresh. The runner owns only the
    // stack/transition logic.
    auto on_playlist_enter = [&](const std::string& name, const trance_pb::PlaylistItem& item) {
      audio.TriggerEvents(item);
      std::cerr << "playlist: " << name << '\n';
      on_program_change();
    };

    while (running && !g_overlay_stop_requested) {
      // (The overlay stop path exits via g_overlay_stop_requested with `running`
      // still true; it is flipped after the loop so the async ThemeBank thread's
      // `while (running)` loop terminates and the join at the bottom of
      // play_session is bounded.)
      // The wall-clock delta below belongs to the state that was already in
      // effect, not to commands drained in this iteration. A show/resume must
      // not be credited the hidden/paused time before it, and a hide/pause must
      // not discard the active time before it.
      const bool was_playing = !command_state.paused && !command_state.hidden;
      // Anything that could have changed a still picture; see `repaint` below.
      bool activity = handle_events(running, renderer->window(), director, audio,
                                    app_ui.get(), command_state);
      // Command channel: parse + dispatch every line received since last frame, right
      // after handle_events (spec sec 3: "Parse + dispatch happens in the drain loop --
      // main.cpp's per-frame loop, right after handle_events").
      if (command_channel) {
        activity |= handle_commands(*command_channel, director, audio, *theme_bank, *renderer,
                                    app_ui.get(), command_state, command_start_time,
                                    active_program, on_program_change);
      }
      // MCP tool calls: identical parse + dispatch, reply routed back as the JSON-RPC
      // tool result. Drained at the same point for the same reason (spec sec 3).
      if (mcp) {
        for (const auto& command : mcp->drain()) {
          activity = true;
          auto parsed = command_protocol::parse_command(command.line);
          auto reply = execute_command(parsed, director, audio, *theme_bank, *renderer,
                                       app_ui.get(), command_state,
                                       command_start_time, active_program,
                                       on_program_change);
          mcp->reply(command.key, reply);
        }
        // Host closed stdin: the MCP convention for "server should exit" -- treat it as
        // an orderly quit, exactly like the window close button.
        if (mcp->eof()) {
          running = false;
        }
      }
      // SystemControl requests (tray menu / global Shift+F11): drained on the render
      // thread like the command mailbox above; both funnel into the same
      // CommandRuntimeState, and the apply seam below reconciles the window once.
      for (auto request : system_control.drain()) {
        activity = true;
        switch (request) {
        case ControlRequest::kSafety:
          // Global hide-everything toggle (Shift+F11): only flips the intent; the
          // hidden apply seam below does the actual hide/restore work. Never
          // quits -- that's kQuit's job -- EXCEPT on hotkey-only configurations
          // (no tray Quit item and no F2 panel: Linux fullscreen after a failed
          // ImGui init), where nothing else can ever push kQuit;
          // there a press while already hidden quits instead of restoring,
          // preserving the hotkey's old second-press-quits escape hatch as the
          // one orderly exit.
          if (command_state.hidden && !SystemControl::kHasTrayQuit && !app_ui) {
            running = false;
            break;
          }
          command_state.hidden = !command_state.hidden;
          break;
        case ControlRequest::kHide:
        case ControlRequest::kShow:
          // Tray Hide/Show item: explicit target state (see ControlRequest::kHide)
          // so a menu whose label went stale while it sat open can never invert
          // the user's intent; a request matching the current state is a no-op at
          // the seam, like the idempotent `hide`/`show` verbs.
          command_state.hidden = request == ControlRequest::kHide;
          break;
        case ControlRequest::kOverlayToggle:
          command_state.overlay_on = !command_state.overlay_on;
          // Requests are applied in arrival order, so the field already holds the
          // batch's NET intent -- but a batch that nets to zero (a fast on/off/on
          // burst landing in one frame) would leave the seam with nothing to diff
          // while the user watched two transitions go by. Arm the re-assert so the
          // window is resynchronized to that net intent exactly once, whatever the
          // batch did on the way there (#39).
          overlay_reassert_pending = true;
          break;
        case ControlRequest::kOverlayOpacityUp:
        case ControlRequest::kOverlayOpacityDown:
        case ControlRequest::kOverlayOpacityUpLarge:
        case ControlRequest::kOverlayOpacityDownLarge: {
          // Tray opacity nudge. + / - are one step, ++ / -- are two. The menu
          // shows the same landing percent this clamp produces.
          float step = kTrayOpacityStep;
          if (request == ControlRequest::kOverlayOpacityDown ||
              request == ControlRequest::kOverlayOpacityDownLarge) {
            step = -step;
          }
          if (request == ControlRequest::kOverlayOpacityUpLarge ||
              request == ControlRequest::kOverlayOpacityDownLarge) {
            step *= 2.f;
          }
          command_state.overlay_opacity =
              command_protocol::clamp01(command_state.overlay_opacity + step);
          break;
        }
        case ControlRequest::kPlayPauseToggle:
          set_paused(command_state, audio, !command_state.paused);
          break;
        case ControlRequest::kBedMute:
        case ControlRequest::kBedUnmute:
          audio.set_bed_muted(request == ControlRequest::kBedMute);
          break;
        case ControlRequest::kShowUi:
          show_control_panel(command_state, app_ui.get());
          break;
        case ControlRequest::kQuit:
          running = false;
          break;
        }
      }
      // Hide-everything apply seam: the single reconcile point for the `hide`/`show`
      // verbs, Shift+F11, and the tray's Hide-Show item (each only writes
      // command_state.hidden). Hiding forces the overlay off, and its click-through
      // hints are cleared HERE, while the window is still mapped -- no stuck
      // click-through state can survive a hide/restore cycle.
      if (command_state.hidden != hidden_applied) {
        if (command_state.hidden) {
          command_state.overlay_on = false;
          // Clear the click-through hints BEFORE setVisible(false): on X11 the
          // _NET_WM_STATE remove ClientMessage is only honoured for MAPPED windows
          // (overlay_hints.cpp), so leaving this to the overlay seam below -- which
          // runs after the window is unmapped -- would rely on the WM happening to
          // drop the state on withdrawal.
          // activate=false: the window is about to be hidden, so taking the
          // foreground here would briefly steal it from whatever the user is doing.
          if (overlay_applied) {
            clear_overlay_hints(renderer->window().getNativeHandle(), false);
            overlay_applied = false;
          }
          // The seam owns the audio pause while hidden (not set_paused, which only
          // records intent while hidden): hidden means idle regardless of the
          // paused flag.
          audio.PauseAll();
          apply_effective_mute(command_state, audio);
          // Same rationale as the overlay-engage collapse below: never leave the
          // panel logically open on a window that can't deliver it input.
          if (app_ui) {
            app_ui->set_visible(false);
          }
          // The window is the visible surface on every run now -- there is no hidden
          // GL-context helper to spare. Content leaves the HEADSET separately, via the
          // blank frames the paused/hidden render path submits below.
          renderer->window().setVisible(false);
        } else {
          renderer->window().setVisible(true);
          apply_effective_mute(command_state, audio);
          // Resume iff the CURRENT pause intent says play: that's the pre-hide
          // state unless the user explicitly paused/resumed while hidden (or in
          // this very drain batch alongside `show`), in which case their last
          // explicit command wins.
          if (!command_state.paused) {
            audio.ResumeAll();
          }
          show_fresh_frame = true;
          activate_playback = true;
          // The window was just re-mapped: same DWM re-evaluation risk as the startup
          // path, so make the overlay seam re-assert its hints rather than trust
          // overlay_applied. Only when the overlay is actually engaged -- re-clearing
          // an already-clear window would send the WM a pointless state-remove.
          overlay_reassert_pending = command_state.overlay_on;
          // A window that was invisible cannot have had focus; restoring it must hand
          // input back, or the panel comes up unclickable.
          command_state.focus_requested = true;
        }
        hidden_applied = command_state.hidden;
      }
      // Mute verbs apply against hidden as it changes mid-batch. show / mute off /
      // hide can finish hidden without taking the seam (it already matched), and
      // the unmute from the middle of the batch would otherwise stick.
      apply_effective_mute(command_state, audio);
      // Same class of batch: hide, bed on, show pauses inside the bed callback
      // while hidden is briefly true, then the seam no-ops because hidden ends
      // where it started. Pause and resume follow the flags that survived.
      if (command_state.hidden || command_state.paused) {
        audio.PauseAll();
      } else {
        audio.ResumeAll();
      }
      // Live overlay apply seam: the single reconcile point for the
      // `overlay on|off|opacity` verbs, the F2 UI's Overlay section, and the
      // SystemControl requests above (each only writes command_state).
      //
      // The trigger is a transition, an opacity change, or an explicit re-assert
      // request -- NOT overlay_applied alone. overlay_applied is a belief about the
      // window, never read back from it, so any hint write the OS ignored (all of them
      // are cerr-logged, not checked) desyncs it permanently and a "no diff" seam then
      // silently declines to fix the window (#39). Re-assert covers the two known
      // desync sources: hints applied to a not-yet-mapped window at startup, and a
      // window that has just come back from hidden. Steady state still costs zero
      // native calls -- the flag is one-shot.
      if (command_state.overlay_on != overlay_applied || overlay_reassert_pending ||
          (command_state.overlay_on &&
           command_state.overlay_opacity != overlay_opacity_applied)) {
        if (command_state.overlay_on) {
          // Unconditional on every engage/re-assert: apply_overlay_hints rewrites the
          // ex-styles AND SetLayeredWindowAttributes, so a stuck-opaque or
          // stuck-click-through window gets corrected rather than reasoned about.
          apply_overlay_hints(renderer->window().getNativeHandle(),
                              command_state.overlay_opacity);
          // Engaging makes the window click-through: collapse the F2 panel on the
          // way in. Leaving it up strands it on-screen -- drawn but unclickable
          // (and on Windows, once a click falls through and focus moves away, the
          // window can never be re-focused by clicking, so not even F2-the-key can
          // close it).
          if (app_ui && !overlay_applied) {
            app_ui->set_visible(false);
          }
          // An engaged overlay can't be focused (and must not be): drop any pending
          // focus request rather than leave it to fire against a click-through window.
          command_state.focus_requested = false;
        } else {
          // activate=false: the deferred focus seam below is the single activation site
          // for this path -- it does the same Win32 activation AND the requestFocus()
          // half, so activating here too would activate the window twice per toggle.
          clear_overlay_hints(renderer->window().getNativeHandle(), false);
          // Disengaging hands the window back to the user: it must also be focusable
          // again. The Win32 clear restores styles with SWP_NOACTIVATE, so without
          // this the window stays unactivated and imgui-SFML swallows every click.
          command_state.focus_requested = true;
        }
        overlay_applied = command_state.overlay_on;
        overlay_opacity_applied = command_state.overlay_opacity;
        overlay_reassert_pending = false;
      }
      // Focus grab: deferred to here so it lands AFTER both apply seams -- the window
      // must be visible and out of click-through before activation means anything.
      // One-shot; requestFocus() is the cross-platform half and focus_window() adds the
      // Win32 activation requestFocus() won't do while another process (the tray helper
      // window) holds the foreground.
      //
      // The hidden/overlay_on guards are TRANSIENT -- the request legitimately stays
      // pending across them and fires once the window becomes interactive (#39). One-shot:
      // the flag never survives a frame in which it was actionable. (There is no longer a
      // whole-run inapplicable case to drop the request for: every run has a real visible
      // window to focus, headset attached or not.)
      if (command_state.focus_requested && !command_state.hidden &&
          !command_state.overlay_on) {
        renderer->window().requestFocus();
        focus_window(renderer->window().getNativeHandle());
        command_state.focus_requested = false;
      }
      // Mirror live state back to the tray AFTER the apply seams, so the menu's
      // checkmarks/label never reflect a half-applied frame (the hide seam mutates
      // overlay_on above; mirroring before it would briefly report pre-seam values).
      system_control.set_status(command_state.overlay_on, command_state.paused,
                                command_state.hidden, command_state.overlay_opacity,
                                audio.bed_muted());
      // The F2 panel's "Quit trance" button (set during last frame's app_ui->update):
      // same clean exit as the window close button and the tray's Quit item.
      if (app_ui && app_ui->quit_requested()) {
        running = false;
      }

      const auto t = PlaybackClock::now();
      const auto elapsed_ms = to_ms(t) - to_ms(last_time);
      const double elapsed_seconds = std::chrono::duration<double>(t - last_time).count();
      last_time = t;
      uint32_t frames_this_loop =
          was_playing ? pacer.advance(elapsed_seconds, program().global_fps()) : 0;
      // (No inline theme_bank->async_update() pumping here: run_async_thread above owns
      // loading/unloading on its own thread. The export path used to drive it from this
      // loop instead, because it had no async thread of its own.)

      // Paused OR hidden: freeze the playlist clock too. time_since_switch is
      // wall-clock, so without this a paused session's items keep timing out and
      // firing audio events / program switches underneath the frozen visuals.
      // Hidden counts as paused for every playback purpose (silent running: nothing
      // may advance under the invisible window) WITHOUT touching the user's explicit
      // paused intent, which the hide seam's show branch consults on restore.
      // was_playing is that state for THIS delta. playback_paused is the state
      // after the drain: the frame we present, and the idle sleep, follow it.
      const bool playback_paused = command_state.paused || command_state.hidden;
      if (!was_playing) {
        playlist.freeze(elapsed_ms);
      }
      // The same freeze, for the render-time accumulating state (spiral phase, warp time
      // base): the render-mutation epoch advances by PLAYBACK elapsed time
      // (docs/spec-xr-unified.md trap 1), so bank this iteration's wall-clock delta --
      // nothing at all while that delta was paused or hidden -- and hand the whole bank
      // to the next frame that actually renders. Banked rather than taken straight from
      // elapsed_ms because iterations that render nothing still consume time: dropping
      // theirs would slow the spiral down in exactly the configurations that repaint
      // least often.
      if (was_playing) {
        pending_render_seconds += FramePacer::clamp_step(elapsed_seconds);
        // Active-playback seconds, not content ticks. Hidden and paused freeze it,
        // and global_fps does not stretch it. Director::update consumes "due".
        theme_bank->advance_rotation_ms(static_cast<uint64_t>(std::max<int64_t>(0, elapsed_ms)));
      }

      playlist.advance(clock_time(), on_playlist_enter);
      // A pin reconciliation attempted this iteration suppresses the scheduled
      // rotation even when the swap itself is still waiting on the cache.
      bool allow_theme_rotation = true;
      if (theme_bank->swaps_to_match_theme()) {
        allow_theme_rotation = false;
        theme_bank->change_themes();
      }

      bool update = false;
      const uint32_t content_frames = frames_this_loop;
      const auto update_began = std::chrono::steady_clock::now();
      // `pause`/`stop`: freeze the current frame -- program state retained (spec sec 4)
      // -- by simply not draining frames_this_loop while paused. The window still repaints
      // the last frame every iteration below (event-driven), so a paused process stays
      // visibly alive, it just stops advancing.
      if (was_playing) {
        while (frames_this_loop > 0) {
          update = true;
          --frames_this_loop;
          director.update(allow_theme_rotation);
          allow_theme_rotation = false;
          theme_bank->advance_frames();
        }
      } else if (!playback_paused || activate_playback) {
        // The time above belonged to the pause or the hide, so it bought no
        // ticks. One update still has to run: a pattern forced
        // while hidden starts inactive, and the fresh frame below would
        // otherwise present that empty visual. The flag is one iteration, so
        // a show that stays paused does not keep advancing.
        update = true;
        activate_playback = false;
        director.update(allow_theme_rotation);
        allow_theme_rotation = false;
        theme_bank->advance_frames();
      }
      const double update_ms =
          was_playing && content_frames > 0
              ? std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                          update_began)
                    .count()
              : 0;
      // The renderer's event pump must keep running even when no visual frame is
      // due (paused, or between frames): OpenXR's READY/STOPPING handshake is
      // spec-mandatory, so stalling it while paused leaves the runtime waiting
      // forever on doff / Link close. director.update() already pumps it once
      // per frame drained above, so only pump here when it didn't run.
      // (Nothing the pump finds can end the run: since phase 4 every XR failure
      // detaches the headset and the desktop plays straight on -- D7.)
      if (!update) {
        renderer->update();
      }
      // With a live UI the window redraws every loop iteration (the panels must stay
      // responsive even when no visual frame elapsed / playback is paused, and spiral and
      // warp move in real time, so they are smooth above global_fps); otherwise
      // keep the only-on-update behaviour. ImGui's frame starts here and the
      // renderer's pre-display hook draws it inside director.render(), between the
      // scene draw and the buffer swap -- exactly one display() per iteration (a
      // second display() makes the UI strobe at half rate and the scene ping-pong
      // one frame back every other swap).
      // A pending screenshot forces a render even when nothing else would repaint
      // (paused with no UI, e.g. overlay mode) -- the verb already ack'd, so the
      // hook must get a frame to consume it.
      // While hidden the live-UI term is dropped: silent running must be genuinely
      // idle (no per-frame scene render + swap on the invisible window -- an
      // unmapped window's swap typically isn't vsync-throttled, so it would peg a
      // core/GPU precisely while pretending to be gone). The panel was collapsed by
      // the hide seam anyway; the idle branch below takes over. show_fresh_frame
      // guarantees the first post-restore iteration repaints even when playback
      // stays paused, so the un-hidden window is never stale/black.
      //
      // desktop_pass: whether director.render() below will run its desktop pass at all,
      // decided ONCE here (the renderer latches it) because two things downstream need
      // the same answer. It goes false only when the window is minimized while a headset
      // paces the loop -- the headset keeps running at native rate behind a minimized
      // window (D6), and the pass that nothing can see is the part that gets dropped.
      // Both users:
      //   - the ImGui frame must not START if the pre-display hook that renders it will
      //     never run: ImGui::SFML::Update calls NewFrame, and a second NewFrame with no
      //     Render in between is an ImGui error-recovery case, not a skipped panel.
      //   - show_fresh_frame is only DISCHARGED by a desktop pass, since it exists to
      //     guarantee the visible window isn't stale.
      // A pending screenshot forces the pass back on: the verb has been acknowledged and
      // only the hook inside that pass can consume it (trap 15).
      const bool desktop_pass =
          renderer->desktop_pass_due(!command_state.screenshot_path.empty());
      //
      // Paused with the panel closed, every repaint would be the same picture, so input,
      // commands and state changes repaint at once and otherwise a slow timer does. The
      // timer covers what nothing announces: a window uncovered without a compositor, or
      // an image that finishes loading for the frozen frame.
      const bool still = playback_paused && !was_playing && app_ui && !app_ui->visible();
      const bool repaint = app_ui != nullptr && !command_state.hidden &&
          (!still || activity || t >= next_still_repaint);
      const bool do_render = update || repaint || show_fresh_frame ||
          !command_state.screenshot_path.empty();
      if (app_ui && do_render && desktop_pass) {
        app_ui->update(renderer->window(), ui_clock.restart(), director, audio, *theme_bank);
      } else if (app_ui && !desktop_pass) {
        // Frozen panel: drop the skipped iterations' time on the floor instead of banking
        // it into the delta the first post-restore frame gets. Everything the panel times
        // off dt (row tweens, the export/system status TTLs, the autosave retry backoff)
        // would otherwise expire in a single frame after a long minimize.
        ui_clock.restart();
      }
      if (!do_render) {
        presented_at.reset();
      }
      if (do_render) {
        // playback_paused is the `blank` flag: with the F2 panel existing on every run,
        // a paused iteration still takes the full render path (do_render stays true so
        // the panel keeps repainting), and without this it would keep submitting CONTENT
        // to the headset while paused. The layer decision keys off paused-or-hidden, not
        // off whether a render happened (trap 9).
        director.render(pending_render_seconds, playback_paused);
        pending_render_seconds = 0.;
        next_still_repaint = t + std::chrono::milliseconds(100);
        const auto now = std::chrono::steady_clock::now();
        // Time since the previous frame reached the screen. The only measure that sees a
        // stall outside the tick and the draw, or on a driver without GPU timers.
        const double gap_ms = presented_at
            ? std::chrono::duration<double, std::milli>(now - *presented_at).count()
            : 0;
        presented_at.reset();
        if (was_playing && !playback_paused) {
          presented_at = now;
        }
        if (was_playing && content_frames > 0 && app_ui) {
          // Two pipelines, each held to half a frame, so the frame still fits when the
          // GPU cannot start until the CPU is done. Presentation waits are in neither,
          // so a missed refresh is caught by the gap instead.
          const double draw_ms = renderer->last_draw_ms();
          const double cpu_ms = update_ms + draw_ms;
          const double gpu_ms = renderer->last_gpu_ms();
          const uint32_t fps = program().global_fps();
          if (fps) {
            const auto over = [&](double period_ms) {
              return std::max(cpu_ms, gpu_ms) > period_ms * 0.5 || gap_ms > period_ms * 1.5;
            };
            double budget_ms = 1000.0 / double(fps);
            bool late = over(budget_ms);
            if (late) {
              // global_fps can exceed what the output shows (120 is the authoring rate).
              // A frame only has to be ready for the next refresh.
              budget_ms = std::max(budget_ms, renderer->present_period_ms());
              late = over(budget_ms);
            }
            app_ui->note_frame_late(late, cpu_ms, gpu_ms, gap_ms, budget_ms);
            if (!late) {
              frame_late = false;
            } else {
              if (!frame_late || now - frame_late_log >= std::chrono::seconds(1)) {
                std::cerr << "frame: late tick_ms=" << std::llround(update_ms)
                          << " draw_ms=" << std::llround(draw_ms)
                          << " gpu_ms=" << std::llround(gpu_ms)
                          << " gap_ms=" << std::llround(gap_ms)
                          << " budget_ms=" << std::llround(budget_ms) << std::endl;
                frame_late_log = now;
              }
              frame_late = true;
            }
          }
        }
        if (desktop_pass) {
          // Only a desktop pass repaints the window, so only a desktop pass settles the
          // debt. A minimized frame rendered the eyes and nothing else; whenever the
          // window comes back it is still owed its fresh frame.
          show_fresh_frame = false;
        }
      } else if (!renderer->render_idle(playback_paused)) {
        // Nothing was drawn this iteration -- hidden, paused, or a run whose ImGui init failed
        // and whose visual frame isn't due yet. render_idle() runs on EVERY such
        // iteration, not just the paused ones: the VR frame loop is a handshake with the
        // runtime, and it must not be coupled to the visual tick rate. do_render only
        // goes true when a visual frame is due at global_fps (or the panel forces a
        // repaint), so gating the runtime handshake on it starves the compositor
        // outright at a low global_fps -- exactly the case the OpenXR spec's "applications
        // SHOULD keep the frame loop running to maintain synchronisation, even if that
        // means xrEndFrame with no layers" is about. It also matters before the session
        // reaches READY: nothing else in this iteration blocks, so without an idle call
        // the loop hot-spins a core waiting for a state change (each backend's pre-READY
        // anti-spin sleep lives inside its own idle path).
        //
        // playback_paused is passed through as the `blank` flag so pause/hide semantics
        // survive the change unaltered: paused or hidden still submits blank frames (which
        // is what actually removes the content from the headset), while a merely
        // between-visual-frames iteration re-presents the existing content. Without that
        // distinction, decoupling the loop would blank the view on every gap between
        // visual frames and strobe the headset.
        //
        // The sleep stays paused-only, exactly as before. render_idle() returning true
        // means the XR output did its own frame pacing (xrWaitFrame blocks to the
        // runtime's cadence), so adding a sleep on top would fight it. Where it returns
        // false -- no headset attached, or attached with the session not running -- only
        // the paused/hidden case sleeps; 10ms granularity would jitter playback.
        if (playback_paused) {
          std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
      }
      audio.Update();
    }
  } catch (std::bad_alloc&) {
    std::cerr << bad_alloc << std::endl;
    throw;
  }

  // The overlay signal path exits the loop via g_overlay_stop_requested with `running`
  // still true; flip it so the async ThemeBank thread (gated on `running`) terminates
  // and the join below cannot hang.
  running = false;
  async_thread.join();
  // No explicit window().close() here: the XR teardown must run while the window's GL
  // context is still alive -- the runtime holds the hDC/hGLRC handed over in the graphics
  // binding, and the FBO / xrDestroySwapchain / session teardown needs that context
  // current. ~ScreenRenderer (at scope exit just below, before ~ThemeBank) detaches the
  // headset output first and closes the window after.
}

std::map<std::string, std::string> parse_variables(const std::string& variables)
{
  std::map<std::string, std::string> result;
  std::vector<std::string> current;
  current.emplace_back();
  bool escaped = false;
  for (char c : variables) {
    if (c == '\\' && !escaped) {
      escaped = true;
      continue;
    }
    if (escaped) {
      if (c == '\\') {
        current.back() += '\\';
      } else if (c == ';') {
        current.back() += ';';
      } else if (c == '=') {
        current.back() += '=';
      } else {
        std::cerr << "couldn't parse variables: " << variables << std::endl;
        return {};
      }
      escaped = false;
      continue;
    }
    if (c == '=' && current.size() == 1 && !current.back().empty()) {
      current.emplace_back();
      continue;
    }
    if (c == ';' && current.size() == 2 && !current.back().empty()) {
      result[current.front()] = current.back();
      current.clear();
      current.emplace_back();
      continue;
    }
    if (c != '=' && c != ';') {
      current.back() += c;
      continue;
    }
    std::cerr << "couldn't parse variables: " << variables << std::endl;
    return {};
  }
  if (current.size() == 2 && !current.back().empty()) {
    result[current.front()] = current.back();
    current.clear();
    current.emplace_back();
  }
  if (current.size() == 1 && current.back().empty()) {
    return result;
  }
  std::cerr << "couldn't parse variables: " << variables << std::endl;
  return {};
}

// SessionArchive: bundles the session JSON and every file it references into a
// plain zip (src/common/session_archive.{h,cpp}). `session`/`root_path` (the already-
// loaded/validated in-memory session and its media root) aren't reused here -- the
// archive needs the pattern-file sidecar too (source_text alone can't recover a pattern's
// original `file` path), so export_session_archive reloads `session_path` itself with a
// sidecar rather than duplicating that load here.
int export_archive(const std::string& session_path, const std::string& archive_path) {
  std::string error;
  if (!export_session_archive(session_path, archive_path, error)) {
    std::cerr << "export_archive failed: " << error << std::endl;
    return 1;
  }
  std::cout << "wrote archive: " << archive_path << std::endl;
  return 0;
}

DEFINE_string(export_archive, "", "export archive to this path");
DEFINE_string(variables, "", "semicolon-separated list of key=value variable assignments");
DEFINE_string(visual, "",
              "force every visual selection to this one built-in (by name: accelerate, "
              "slow_flash, sub_text, flash_text, parallel, super_parallel, animation, super_fast).");
DEFINE_string(pattern, "",
              "play this pattern file for every visual selection "
              "(parsed the same way as a program's custom_visual_pattern). Themes still come from "
              "the session/program as normal -- only the visual schedule is overridden. Mutually "
              "exclusive with --visual.");
DEFINE_bool(overlay, false,
           "Click-through overlay: borderless fullscreen always-on-top "
           "window, translucent, with input passing through to the desktop beneath. "
           "Whole-window opacity only (see --overlay_opacity). The window can't receive "
           "its own input. Quit from the tray icon (Windows). Shift+F11 hides "
           "everything (press again to restore).");
DEFINE_double(overlay_opacity, 0.35,
             "overlay window opacity, 0 (fully transparent) to 1 (fully opaque). Only "
             "meaningful with --overlay.");
DEFINE_bool(lint, false,
            "parse + lower + compile every built-in pattern (and, given a session "
            "argument, its custom patterns against that program's entrainment beat), "
            "evaluate the lowered render exprs, print per-pattern results and exit "
            "nonzero on any failure. No window, no GL, no audio. Loading a legacy "
            ".session here auto-migrates it to JSON exactly as playback would.");
DEFINE_uint32(preview_frames, 0,
              "run the --pattern file for this many frames (up to 100000), print every "
              "effect and draw as text, and exit. Uses the real parser, clocks and render "
              "evaluation with placeholder media. No window, no GL, no audio.");
DEFINE_uint32(preview_seed, 0, "random seed for --preview_frames; equal seeds repeat exactly");
DEFINE_int32(command_port, 0,
            "command channel (docs/spec-mcp-ambient-daemon.md): TCP port to bind on "
            "127.0.0.1 for the localhost line-protocol control socket (pause/resume, "
            "overlay on|off|opacity, hide/show, load pattern, status, ui on|off, "
            "screenshot). 0 (default) disables the channel entirely -- no "
            "socket is opened. "
            "Loopback-only, no auth: binding to 127.0.0.1 is the whole trust boundary "
            "(spec sec 2/9), so only enable this on a machine you trust everyone on.");
DEFINE_bool(mcp, false,
            "BETA: serve MCP (Model Context Protocol) on this process's own "
            "stdin/stdout, for launch BY an MCP host (Claude Desktop / Claude Code -- "
            "see docs/mcp-install.md). Tools map 1:1 onto the command-channel verbs. "
            "stdout becomes the JSON-RPC transport (all logging moves to stderr), and "
            "trance exits when the host closes stdin. No socket, no sidecar process. "
            "Implies --hidden: paused, muted, window never mapped, regardless of other "
            "flags. `show` releases that startup mute. There is no system.json switch.");
DEFINE_bool(hidden, false,
            "start in silent running: window never mapped, playback paused, audio muted, "
            "process alive -- the startup form of the `hide` verb, released by `show`. "
            "Also implied by --mcp. Useful on its own with --command_port.");
DEFINE_bool(muted, false,
            "start with the global mute engaged (the M key / `mute on` state). Distinct "
            "from --hidden's mute, which `show` releases: this one survives a show, so "
            "`show` brings up a visible-but-silent player. Both flags together is the "
            "fully unattended start.");

namespace
{
  // Fatal, startup-time error for a bad --visual name: lists every valid name so the
  // failure is immediately actionable instead of a runtime surprise later.
  [[noreturn]] void fatal_bad_visual_name(const std::string& name)
  {
    std::cerr << "error: --visual '" << name << "' is not a known built-in visual. Valid names: ";
    bool first = true;
    for (const auto& visual : builtin_visuals()) {
      if (!first) {
        std::cerr << ", ";
      }
      std::cerr << visual.name;
      first = false;
    }
    std::cerr << std::endl;
    std::exit(1);
  }

  std::string read_file(const std::string& path)
  {
    std::ifstream f{path};
    if (!f) {
      std::cerr << "error: --pattern '" << path << "' could not be opened" << std::endl;
      std::exit(1);
    }
    return std::string{std::istreambuf_iterator<char>{f}, std::istreambuf_iterator<char>{}};
  }

  // --lint: a grammar smoke check inside the product binary. Parse + lower +
  // compile each pattern, then evaluate every lowered render [expr] against live cycler
  // state at frames {0, mid, end-1} -- parse-time name resolution can't catch a
  // malformed expr the LOWERING itself emits (it silently evaluates to 0.0 or worse),
  // so the tripwire is finite-and-sane, not exact values. Nothing here touches a
  // window, GL, or audio, which is what lets CI run it on a bare runner.
  int lint_expr_failures(const pattern::RenderStmt& st, const pattern::Registers& regs,
                         const pattern::NodeMap& nodes, const Cycler* root)
  {
    int fails = 0;
    auto num = [&](const std::string& expr, double dflt) {
      double v = pattern::eval_expr(expr, dflt, regs, nodes, root);
      if (!std::isfinite(v) || std::fabs(v) > 16.0) {
        ++fails;
      }
    };
    num(st.alpha, 1.0);
    num(st.origin, 0.0);
    num(st.zoom, 0.0);
    num(st.shadow_origin, 0.0);
    num(st.shadow_zoom, 0.0);
    num(st.speed, 0.0);
    // Boolean guards: evaluated for crash/parse coverage only -- they are conditions,
    // not bounded numerics.
    (void)pattern::eval_cond_expr(st.when, regs, nodes, root);
    (void)pattern::eval_cond_expr(st.anim_gate, regs, nodes, root);
    return fails;
  }

  bool lint_pattern(const std::string& label, const std::string& source, uint32_t locked)
  {
    auto pr = pattern::parse_source(source, locked);
    if (!pr.ok) {
      std::cout << "FAIL  " << label << ": " << pr.error << std::endl;
      return false;
    }
    for (const auto& warning : pr.warnings) {
      std::cout << "warn  " << label << ": " << warning << std::endl;
    }
    uint32_t length = 0;
    {
      Cycler* probe = pattern::compile(pr.root);
      length = probe ? probe->length() : 0;
      delete probe;
    }
    if (!length) {
      std::cout << "FAIL  " << label << ": compiles to an empty tree" << std::endl;
      return false;
    }
    int fails = 0;
    for (uint32_t target : {0u, length / 2, length - 1}) {
      pattern::NodeMap node_map;
      Cycler* compiled = pattern::compile(pr.root, pattern::MakeAction{}, node_map);
      if (!compiled) {
        ++fails;
        continue;
      }
      pattern::Registers regs;
      // advance() N+1 times => frame() == N, matching Director::update()'s
      // one-advance-per-frame loop.
      for (uint32_t i = 0; i <= target; ++i) {
        compiled->advance();
      }
      for (const auto& st : pr.render_block) {
        fails += lint_expr_failures(st, regs, node_map, compiled);
      }
      delete compiled;
    }
    if (fails) {
      std::cout << "FAIL  " << label << ": " << fails
                << " render expr evaluations non-finite or out of sane bounds" << std::endl;
      return false;
    }
    std::cout << "  ok  " << label << " (" << length << "f)" << std::endl;
    return true;
  }

  int run_lint(int argc, char** argv)
  {
    bool ok = true;
    for (const auto& visual : builtin_visuals()) {
      if (!lint_pattern(std::string{"builtin "} + visual.name,
                        builtin::pattern_source_v4(visual.type), 0)) {
        ok = false;
      }
    }
    if (!FLAGS_pattern.empty()) {
      if (!lint_pattern("--pattern " + FLAGS_pattern, read_file(FLAGS_pattern), 0)) {
        ok = false;
      }
    }
    if (argc >= 2) {
      SessionJsonSidecar sidecar;
      trance_pb::Session session;
      try {
        session = load_session(argv[1], sidecar);
      } catch (const std::runtime_error& e) {
        std::cout << "FAIL  " << argv[1] << ": " << e.what() << std::endl;
        std::cout << "LINT FAILED" << std::endl;
        return 1;
      }
      for (const auto& pair : session.program_map()) {
        // The same beat period director.cpp threads into the live parse, so `beats N` /
        // `locked` lengths lint against the program's real clock.
        const uint32_t locked = locked_period_frames(pair.second);
        for (const auto& custom : pair.second.custom_visual_pattern()) {
          if (!lint_pattern("program '" + pair.first + "' pattern '" + custom.name() + "'",
                            custom.source_text(), locked)) {
            ok = false;
          }
        }
      }
    }
    std::cout << (ok ? "LINT OK" : "LINT FAILED") << std::endl;
    return ok ? 0 : 1;
  }
}

int main(int argc, char** argv)
{
  gflags::SetVersionString(TRANCE_VERSION);
  gflags::ParseCommandLineFlags(&argc, &argv, true);
  // --mcp: stdout IS the JSON-RPC transport, so it must be claimed before the first
  // log line anywhere in the program. Re-pointing std::cout at stderr's buffer moves
  // every existing `std::cout <<` in the codebase to stderr in one stroke; McpStdio
  // writes its frames through the C `stdout` stream, which this redirect does not
  // touch. Deliberately first, ahead of every validation print below.
  if (FLAGS_mcp) {
    std::cout.rdbuf(std::cerr.rdbuf());
  }
  if (argc > 3) {
    std::cerr << "usage: " << argv[0] << " [session.json [system.json]]" << std::endl;
    return 1;
  }
  if (!FLAGS_visual.empty() && !FLAGS_pattern.empty()) {
    std::cerr << "error: --visual and --pattern are mutually exclusive" << std::endl;
    return 1;
  }
  // --overlay_opacity: validated eagerly here (a typo/out-of-range value should never
  // surface as a runtime surprise), same spirit as --visual below.
  if (FLAGS_overlay_opacity < 0. || FLAGS_overlay_opacity > 1.) {
    std::cerr << "error: --overlay_opacity must be between 0 and 1" << std::endl;
    return 1;
  }
  // --command_port: validated eagerly here for the same reason -- a negative or
  // out-of-uint16_t-range value should never surface as a runtime surprise (e.g. silently
  // truncating). 0 means disabled, per the flag's own default/help text.
  if (FLAGS_command_port < 0 || FLAGS_command_port > 65535) {
    std::cerr << "error: --command_port must be between 0 and 65535" << std::endl;
    return 1;
  }
  if (FLAGS_lint) {
    return run_lint(argc, argv);
  }
  if (FLAGS_preview_frames) {
    if (FLAGS_pattern.empty() || FLAGS_preview_frames > 100000) {
      std::cerr << "error: --preview_frames needs --pattern and at most 100000 frames"
                << std::endl;
      return 1;
    }
    return pattern::preview(read_file(FLAGS_pattern), FLAGS_preview_frames, FLAGS_preview_seed);
  }
  OverlayConfig overlay;
  overlay.enabled = FLAGS_overlay;
  overlay.opacity = static_cast<float>(FLAGS_overlay_opacity);
  // --visual: resolved (and fatal-errors on an unknown name) here at startup, not at
  // first selection -- a typo should never surface as a runtime surprise.
  uint32_t forced_visual_type = 0;
  if (!FLAGS_visual.empty()) {
    for (const auto& visual : builtin_visuals()) {
      if (visual.name == FLAGS_visual) {
        forced_visual_type = visual.type;
        break;
      }
    }
    if (!forced_visual_type) {
      fatal_bad_visual_name(FLAGS_visual);
    }
  }
  // --pattern: the file is read eagerly (a missing file is also a startup-time fatal
  // error); the actual v3 parse happens once the Director exists, since it needs the
  // program's locked entrainment period the same way a custom_visual_pattern does.
  std::string forced_pattern_source;
  if (!FLAGS_pattern.empty()) {
    forced_pattern_source = read_file(FLAGS_pattern);
  }

  auto variables = parse_variables(FLAGS_variables);
  for (const auto& pair : variables) {
    std::cout << "variable " << pair.first << " = " << pair.second << std::endl;
  }

  std::string session_path{argc >= 2 ? argv[1] : "./" + DEFAULT_SESSION_PATH};
  trance_pb::Session session;
  // Loaded WITH the sidecar (pattern file paths / theme scan dirs) so the F2 UI's
  // Save writes those back as references instead of freezing them inline.
  SessionJsonSidecar sidecar;
  try {
    session = load_session(session_path, sidecar);
  } catch (std::runtime_error& e) {
    // An EXPLICITLY named session that fails to load (corrupt legacy .session,
    // JSON typo, missing file) must be a fatal error -- silently playing
    // default content instead of what was asked for is worse than exiting.
    // Same for an EXISTING ./default.json that fails to parse: overwriting a
    // hand-edited-but-broken file with a generated one would destroy the user's edits.
    if (argc >= 2 || std::filesystem::exists(DEFAULT_SESSION_PATH)) {
      std::cerr << "error: " << e.what() << std::endl;
      return 1;
    }
    // No-arg cold start with no ./default.json: bootstrap one, the same role
    // ./default.session played in the original trance.exe. Note a legacy
    // ./default.session sibling never reaches here -- load_session migrates it
    // transparently (convert_legacy_session) and SUCCEEDS, so this catch only runs
    // when there is nothing loadable at all: generate the built-in default over
    // whatever media the directory holds.
    sidecar = SessionJsonSidecar{};
    std::cerr << e.what() << std::endl;
    session = get_default_session();
    // #36: keep the folder-ness. search_resources reports which themes are pure
    // subdirectory references; seeding the sidecar with them makes the saver write
    // {"scan": <subdir>} per theme instead of freezing a media list that goes stale
    // the moment the user drops another image in.
    search_resources(session, ".", sidecar.theme_scan);
    // Record the tree the themes came FROM, not just each theme's own folder, so a
    // directory added later becomes a theme on the next load instead of staying
    // invisible until someone regenerates this file by hand.
    sidecar.theme_scan_root = ".";
    sidecar.theme_scan_root_auto = true;
    try {
      save_session(session, "./" + DEFAULT_SESSION_PATH, sidecar);
      std::cout << "wrote ./" << DEFAULT_SESSION_PATH << std::endl;
      // Play what was WRITTEN, not the in-memory proto the generator produced: the
      // JSON saver normalizes media paths (backslashes -> forward slashes, spec sec 1)
      // and expands the theme_scan sidecar, so this first run plays exactly what every
      // later run will. Reset the sidecar first -- the reload rebuilds it from the
      // file just written.
      sidecar = SessionJsonSidecar{};
      session = load_session("./" + DEFAULT_SESSION_PATH, sidecar);
    } catch (const std::runtime_error& save_error) {
      // Read-only directory: still playable this run, just not persisted.
      std::cerr << "couldn't write ./" << DEFAULT_SESSION_PATH << ": " << save_error.what()
                << std::endl;
    }
  }

  std::string system_path{argc >= 3 ? argv[2] : "./" + SYSTEM_CONFIG_PATH};
  // Someone passing the old system.cfg directly gets it migrated, not clobbered: the
  // JSON always lands at a .json sibling, never over the .cfg input.
  if (ext_is(system_path, "cfg")) {
    system_path =
        (std::filesystem::path{system_path}.parent_path() / SYSTEM_CONFIG_PATH).string();
  }
  trance_pb::System system;
  try {
    system = load_system(system_path);
  } catch (std::runtime_error& e) {
    // No loadable system.json: a sibling legacy system.cfg is migrated in place -- the
    // same courtesy load_session extends to a legacy .session -- before falling back to
    // the generated default. This is the only remaining system.cfg reader.
    auto legacy_cfg = std::filesystem::path{system_path}.parent_path() / "system.cfg";
    try {
      system = load_legacy_system(legacy_cfg.string());
      validate_system(system);
      std::cout << "migrated legacy " << legacy_cfg.string() << " -> " << system_path
                << std::endl;
    } catch (const std::runtime_error&) {
      std::cerr << e.what() << std::endl;
      system = get_default_system();
    }
    save_system(system, system_path);
  }

  auto root_path = std::filesystem::path{session_path}.parent_path().string();
  if (!FLAGS_export_archive.empty()) {
    return export_archive(session_path, FLAGS_export_archive);
  }

  std::function<void(Director&)> visual_override;
  if (forced_visual_type) {
    std::cout << "-> forcing every visual to built-in '" << FLAGS_visual << "'" << std::endl;
    visual_override = [forced_visual_type](Director& director) {
      director.force_builtin_visual(forced_visual_type);
    };
  } else if (!FLAGS_pattern.empty()) {
    std::cout << "-> forcing every visual to --pattern '" << FLAGS_pattern << "'" << std::endl;
    visual_override = [&forced_pattern_source](Director& director) {
      auto error = director.force_pattern_from_source(forced_pattern_source, FLAGS_pattern);
      if (!error.empty()) {
        std::cerr << "error: --pattern '" << FLAGS_pattern << "' " << error << std::endl;
        std::exit(1);
      }
    };
  }
  // --mcp is the silent background start. --hidden remains for a socket-only host.
  // --muted is the separate mute that `show` does not release.
  const bool start_hidden = FLAGS_hidden || FLAGS_mcp;
  play_session(root_path, session, session_path, sidecar, system, system_path, variables,
              visual_override, overlay, uint16_t(FLAGS_command_port), FLAGS_mcp, start_hidden,
              FLAGS_muted);
  return 0;
}
