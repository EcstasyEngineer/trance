#include <common/session.h>
#include <common/session_json.h>
#include <common/session_legacy.h>
#include <common/util.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

#pragma warning(push, 0)
#include <common/trance.pb.h>
#pragma warning(pop)

namespace
{
  trance_pb::Colour make_colour(float r, float g, float b, float a)
  {
    trance_pb::Colour colour;
    colour.set_r(r / 255);
    colour.set_g(g / 255);
    colour.set_b(b / 255);
    colour.set_a(a / 255);
    return colour;
  }

  std::string split_text_line(const std::string& text)
  {
    // Split strings into two lines at the space closest to the middle. This is
    // sort of ad-hoc. There should probably be a better way that can judge length
    // and split over more than two lines.
    auto l = text.length() / 2;
    auto r = l;
    while (true) {
      if (text[r] == ' ') {
        return text.substr(0, r) + '\n' + text.substr(r + 1);
      }

      if (text[l] == ' ') {
        return text.substr(0, l) + '\n' + text.substr(l + 1);
      }

      if (l == 0 || r == text.length() - 1) {
        break;
      }
      --l;
      ++r;
    }
    return text;
  }

  void set_default_visual_types(trance_pb::Program& program)
  {
    program.clear_visual_type();
    auto add = [&](trance_pb::Program::VisualType type_enum) {
      auto type = program.add_visual_type();
      type->set_type(type_enum);
      type->set_random_weight(1);
    };

    add(trance_pb::Program_VisualType_ACCELERATE);
    add(trance_pb::Program_VisualType_SLOW_FLASH);
    add(trance_pb::Program_VisualType_SUB_TEXT);
    add(trance_pb::Program_VisualType_FLASH_TEXT);
    add(trance_pb::Program_VisualType_PARALLEL);
    add(trance_pb::Program_VisualType_SUPER_PARALLEL);
    add(trance_pb::Program_VisualType_ANIMATION);
    add(trance_pb::Program_VisualType_SUPER_FAST);
  }

  void set_default_program(trance_pb::Session& session, const std::string& name)
  {
    auto& program = (*session.mutable_program_map())[name];
    set_default_visual_types(program);
    program.set_global_fps(kAuthoringFps);
    program.set_theme_rotation_mode(trance_pb::Program_ThemeRotationMode_TIMED);
    program.set_theme_rotation_seconds(kDefaultThemeRotationSeconds);
    program.set_theme_rotation_chance(kDefaultThemeRotationChance);
    program.set_zoom_intensity(.5f);
    *program.mutable_spiral_colour_a() = make_colour(255, 150, 200, 50);
    *program.mutable_spiral_colour_b() = make_colour(0, 0, 0, 50);
    program.set_reverse_spiral_direction(false);

    *program.mutable_main_text_colour() = make_colour(255, 150, 200, 224);
    *program.mutable_shadow_text_colour() = make_colour(0, 0, 0, 192);

    // Default entrainment bed: a binaural + isochronic drone (carrier / beat /
    // pulse / level). Stored in full so the session is self-contained; delete
    // these layers from the .session to disable the bed.
    *program.mutable_entrainment() = default_entrainment_bed();
  }

  void set_default_playlist(trance_pb::Session& session, const std::string& program)
  {
    (*session.mutable_playlist())["default"].mutable_standard()->set_program(program);
  }

  void validate_colour(trance_pb::Colour& colour)
  {
    colour.set_r(std::max(0.f, std::min(1.f, colour.r())));
    colour.set_g(std::max(0.f, std::min(1.f, colour.g())));
    colour.set_b(std::max(0.f, std::min(1.f, colour.b())));
    colour.set_a(std::max(0.f, std::min(1.f, colour.a())));
  }

  void validate_program(trance_pb::Program& program, const trance_pb::Session& session)
  {
    for (const auto& deprecated_theme : program.enabled_theme_name()) {
      auto t = program.add_enabled_theme();
      t->set_theme_name(deprecated_theme);
      t->set_random_weight(1);
    }
    program.clear_enabled_theme_name();

    uint32_t count = 0;
    bool any_theme_pinned = false;
    for (auto& theme : *program.mutable_enabled_theme()) {
      if (session.theme_map().find(theme.theme_name()) != session.theme_map().end()) {
        count += theme.random_weight();
        if (theme.pinned()) {
          any_theme_pinned = true;
        }
      } else {
        theme.set_random_weight(0);
        theme.set_pinned(false);
      }
    }
    // All-zero and nothing pinned: the pool has no playable row, so restore every
    // known theme at weight 1. A pinned row at weight 0 is still playable (solo),
    // so it suppresses the rescue -- including when several themes are pinned.
    if (!count && !any_theme_pinned) {
      program.clear_enabled_theme();
      for (const auto& pair : session.theme_map()) {
        auto t = program.add_enabled_theme();
        t->set_theme_name(pair.first);
        t->set_random_weight(1);
      }
    }
    // Visual solo set: any number of pins, one lottery among them. Still drop a pin
    // on NONE (enum zero, Director uses 0 to mean "no built-in") and on a disabled
    // custom (rebuild_custom_patterns skips it, so the pin would force nothing).
    bool builtin_pinned = false;
    bool custom_pinned = false;
    for (auto& type : *program.mutable_visual_type()) {
      if (type.pinned()) {
        if (type.type() == trance_pb::Program_VisualType_NONE) {
          type.set_pinned(false);
        } else {
          builtin_pinned = true;
        }
      }
    }
    for (auto& pattern : *program.mutable_custom_visual_pattern()) {
      if (pattern.pinned() && !pattern.enabled()) {
        pattern.set_pinned(false);
      } else if (pattern.pinned() && pattern.enabled()) {
        custom_pinned = true;
      }
    }

    // Rescue keys off built-in *weight* plus any live solo. Custom *weight* still
    // must not suppress it: an unparseable custom drops out of Director and is not
    // evidence the pool can play. A pinned enabled custom is a solo the author
    // chose, so inventing the eight default builtins would wipe their muted rows.
    count = 0;
    for (const auto& type : program.visual_type()) {
      count += type.random_weight();
    }
    if (!count && !builtin_pinned && !custom_pinned) {
      set_default_visual_types(program);
    }
    program.set_global_fps(std::max(1u, std::min(240u, program.global_fps())));
    // Absence and the old "0 seconds is off" are resolved by the JSON loader before
    // this runs. Off is a mode, so here 0 seconds is only out of range.
    program.set_theme_rotation_seconds(
        std::max(kMinThemeRotationSeconds,
                 std::min(kMaxThemeRotationSeconds, program.theme_rotation_seconds())));
    program.set_theme_rotation_chance(
        std::min(kMaxThemeRotationChance, program.theme_rotation_chance()));
    program.set_zoom_intensity(std::max(0.f, std::min(1.f, program.zoom_intensity())));
    validate_colour(*program.mutable_spiral_colour_a());
    validate_colour(*program.mutable_spiral_colour_b());
    validate_colour(*program.mutable_main_text_colour());
    validate_colour(*program.mutable_shadow_text_colour());
  }

  void validate_playlist_item(trance_pb::PlaylistItem& playlist_item, trance_pb::Session& session)
  {
    if (!playlist_item.program().empty() || playlist_item.play_time_seconds()) {
      playlist_item.mutable_standard()->set_program(playlist_item.program());
      playlist_item.mutable_standard()->set_play_time_seconds(playlist_item.play_time_seconds());
      playlist_item.clear_program();
      playlist_item.clear_play_time_seconds();
    }
    if (playlist_item.has_standard()) {
      auto it = session.program_map().find(playlist_item.standard().program());
      if (it == session.program_map().end()) {
        set_default_program(session, playlist_item.standard().program());
      }
    }
    if (playlist_item.has_subroutine()) {
      auto& subroutine = *playlist_item.mutable_subroutine();
      for (auto it = subroutine.mutable_playlist_item_name()->begin();
           it != subroutine.mutable_playlist_item_name()->end();) {
        auto jt = session.playlist().find(*it);
        if (jt == session.playlist().end()) {
          it = subroutine.mutable_playlist_item_name()->erase(it);
        } else {
          ++it;
        }
      }
    }

    for (auto it = playlist_item.mutable_next_item()->begin();
         it != playlist_item.mutable_next_item()->end();) {
      if (it->random_weight() == 0 ||
          session.playlist().find(it->playlist_item_name()) == session.playlist().end()) {
        it = playlist_item.mutable_next_item()->erase(it);
      } else {
        ++it;
      }
    }

    for (auto& next_item : *playlist_item.mutable_next_item()) {
      auto variable_it = session.variable_map().find(next_item.condition_variable_name());
      if (variable_it == session.variable_map().end()) {
        next_item.clear_condition_variable_name();
        next_item.clear_condition_variable_value();
      } else {
        auto& data = variable_it->second.value();
        if (std::find(data.begin(), data.end(), next_item.condition_variable_value()) ==
            data.end()) {
          next_item.clear_condition_variable_name();
          next_item.clear_condition_variable_value();
        }
      }
    }
  }

  void validate_variable(trance_pb::Variable& variable)
  {
    if (!variable.value_size()) {
      variable.add_value("Default");
    }
    bool found_default = false;
    for (const auto& value : variable.value()) {
      if (value == variable.default_value()) {
        found_default = true;
      }
    }
    if (!found_default) {
      variable.set_default_value(variable.value(0));
    }
  }

  // JSON is the only on-disk format the player reads (docs/session-json-format.md sec
  // 8): "*.session.json" for sessions, "system.json" for system config. A legacy
  // ".session" textproto path passed to load_session is auto-converted (see
  // convert_legacy_session below); anything else non-JSON is rejected rather than
  // silently misread as JSON.
  bool has_json_extension(const std::string& path)
  {
    return ext_is(path, "json");
  }

  bool has_legacy_session_extension(const std::string& path)
  {
    return ext_is(path, "session");
  }

  std::string sibling_with_extension(const std::string& path, const std::string& extension)
  {
    return std::filesystem::path{path}.replace_extension(extension).string();
  }

  [[noreturn]] void fatal_non_json_path(const std::string& path)
  {
    throw std::runtime_error(path +
                             ": unrecognized extension -- the player only reads the JSON "
                             "formats described in docs/session-json-format.md (legacy "
                             ".session files are auto-converted when loaded)");
  }

  // Transparent legacy auto-convert: reads the legacy textproto `.session`, writes the
  // same-stem `.json` next to it (the original is left untouched), then reloads from
  // the written JSON. This mirrors main.cpp's cold-start migration for the same
  // reasons: playback must come from what was WRITTEN, not the in-memory legacy proto
  // (the JSON saver normalizes Windows backslash media paths to forward slashes, spec
  // sec 1), and the sidecar is reset before the reload because save_session fills it
  // with fresh pattern-file paths.
  trance_pb::Session convert_legacy_session(const std::string& legacy_path,
                                            const std::string& json_path,
                                            SessionJsonSidecar& sidecar)
  {
    trance_pb::Session session;
    try {
      session = load_legacy_session(legacy_path);
    } catch (const std::runtime_error& e) {
      throw std::runtime_error("auto-convert of legacy " + legacy_path + " -> " + json_path +
                               " failed: " + e.what());
    }
    validate_session(session);
    try {
      save_session(session, json_path, sidecar);
    } catch (const std::runtime_error& save_error) {
      // Failed write (read-only directory, disk full -- save_session_json checks its
      // output stream and throws): still playable this run, just not persisted (the
      // same tolerance as main.cpp's cold-start migration). This early return is
      // load-bearing: falling through to the reload below with no .json on disk
      // would send load_session straight back to the same legacy sibling and recurse
      // here forever. The in-memory session is already validated; reset the sidecar
      // in case save_session partially filled it.
      std::cerr << "couldn't write " << json_path << ": " << save_error.what() << std::endl;
      sidecar = SessionJsonSidecar{};
      return session;
    }
    std::cout << "auto-converted " << legacy_path << " -> " << json_path << std::endl;
    sidecar = SessionJsonSidecar{};
    return load_session(json_path, sidecar);
  }

} // anonymous namespace

namespace
{
  // The extension predicates behind classify_scanned_file, which is their only caller.
  // There is deliberately no is_image(): "image" is the classifier's FALLTHROUGH, not a
  // predicate -- see classify_scanned_file for why the list below is a dispatch and not a
  // media allowlist.
  bool is_animation(const std::string& path)
  {
    // Should really check is_gif_animated(), but it takes far too long.
    return ext_is(path, "webm") || ext_is(path, "gif");
  }

  bool is_font(const std::string& path)
  {
    return ext_is(path, "ttf");
  }

  bool is_text_file(const std::string& path)
  {
    return ext_is(path, "txt");
  }

  bool is_audio_file(const std::string& path)
  {
    return ext_is(path, "wav") || ext_is(path, "ogg") || ext_is(path, "flac") ||
        ext_is(path, "aiff") || ext_is(path, "mp3");
  }

  bool is_scan_ignored(const std::filesystem::path& relative_path)
  {
    // "If it's in the folder, that's the content" (#36) -- classification below has no
    // allowlist, so the only files a scan drops are the ones that are obviously session
    // machinery rather than media. Without this, a session.json sitting next to its media
    // becomes an "image" that fails to decode once and is then dead weight in the theme.
    auto rel_str = relative_path.string();
    if (ext_is(rel_str, "json") || ext_is(rel_str, "session") || ext_is(rel_str, "pattern") ||
        ext_is(rel_str, "cfg") || ext_is(rel_str, "trance")) {
      return true;
    }
    // These are known non-images, not unknown still-image extensions. Only GIF and
    // VP8/VP9 WebM video are supported; sending MP4/MOV to the still decoder makes
    // video-only folders look drawable and admits them to the visual theme rotation.
    if (ext_is(rel_str, "mp4") || ext_is(rel_str, "mov") || ext_is(rel_str, "m4v") ||
        ext_is(rel_str, "mkv") || ext_is(rel_str, "avi") || ext_is(rel_str, "wmv") ||
        ext_is(rel_str, "mpg") || ext_is(rel_str, "mpeg") || ext_is(rel_str, "md") ||
        ext_is(rel_str, "markdown")) {
      return true;
    }
    // Hidden files and anything under a dotted directory (.git, .DS_Store): never content.
    for (const auto& component : relative_path) {
      const auto& s = component.string();
      if (s.length() > 1 && s[0] == '.') {
        return true;
      }
    }

    // A junk DENYLIST, not a media allowlist -- the philosophy above is unchanged. Anything
    // with a plausible real extension still falls through to image_path even if nothing here
    // recognizes it (a .xyz stays content), and the decode-failure marking remains the safety
    // net for those. What's listed below is only the stuff that RECURS in real media folders
    // and is never content, because letting it through doesn't just cost one dead entry: junk
    // sitting at the scan ROOT lands in the /wildcards/ pseudo-theme, which then merges the
    // phantom into EVERY theme and disables scan persistence for folder themes at bootstrap.
    const auto filename = relative_path.filename().string();
    std::string lower = filename;
    for (char& c : lower) {
      c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    }
    // OS/shell droppings, by exact (case-insensitive) name.
    if (lower == "thumbs.db") {
      return true;
    }
    // Config and log files. `.ini` generalizes the old exact-match on desktop.ini, and
    // it matters for one case in particular: imgui.ini is written by TRANCE ITSELF (the
    // F2 panel's window state) into the working directory, so a folder the user has ever
    // played lands a phantom in its own scan. `.log` is never content either.
    if (ext_is(lower, "ini") || ext_is(lower, "log")) {
      return true;
    }
    // Editor backups and partial downloads. These usually SHADOW a real media file
    // (foo.png.bak, foo.webm.crdownload), so admitting them double-counts the content.
    if (!lower.empty() && lower.back() == '~') {
      return true;
    }
    if (ext_is(lower, "bak") || ext_is(lower, "tmp") || ext_is(lower, "swp") ||
        ext_is(lower, "part") || ext_is(lower, "crdownload")) {
      return true;
    }
    // Extensionless files (READMEs, LICENSE, Makefile, lock files): the classifier's
    // fallthrough would call every one of them an image. Nothing trance can play is
    // extensionless, so this costs no real media.
    if (lower.find('.') == std::string::npos) {
      return true;
    }
    return false;
  }

  // Classifies a scanned file into the theme list it belongs in. The extension checks are
  // a dispatch, NOT a filter: anything that isn't a known animation/font/text/audio file
  // is treated as an image, because the decode layer already tolerates junk (a file that
  // won't decode is marked failed once and never retried -- theme_bank.cpp do_load).
  enum class ScanKind { image, animation, font, text, audio };

  ScanKind classify_scanned_file(const std::string& rel_str)
  {
    if (is_animation(rel_str)) {
      return ScanKind::animation;
    }
    if (is_font(rel_str)) {
      return ScanKind::font;
    }
    if (is_text_file(rel_str)) {
      return ScanKind::text;
    }
    if (is_audio_file(rel_str)) {
      return ScanKind::audio;
    }
    return ScanKind::image;
  }

  // Reads a scanned .txt into a theme's text lines, applying the same uppercasing and
  // mid-split treatment the session-level walker has always used.
  void add_text_lines_from_file(trance_pb::Theme& theme, const std::filesystem::path& path)
  {
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
      if (!line.length()) {
        continue;
      }
      for (auto& c : line) {
        c = char(toupper(static_cast<unsigned char>(c)));
      }
      theme.add_text_line(split_text_line(line));
    }
  }

  // The theme a scanned file belongs to: its IMMEDIATE parent directory, root-relative.
  // See the contract on search_resources (session.h) for why this is the rule.
  // generic_string(), not string(): theme names are keys in the session JSON and must
  // not change shape with the host's path separator.
  std::string theme_name_for(const std::filesystem::path& relative_path)
  {
    auto parent = relative_path.parent_path();
    if (parent.empty()) {
      return kRootThemeName;
    }
    return parent.generic_string();
  }
} // anonymous namespace

const char* const kRootThemeName = "/root/";

trance_pb::Entrainment default_entrainment_bed()
{
  trance_pb::Entrainment entrainment;
  auto add_layer = [&](float center, float binaural, float pulse, float amplitude_db) {
    auto* layer = entrainment.add_layer();
    layer->set_center_hz(center);
    layer->set_binaural_hz(binaural);
    layer->set_pulse_hz(pulse);
    layer->set_amplitude_db(amplitude_db);
  };
  add_layer(312.f, 3.f, 5.f, 0.f);
  add_layer(60.f, 3.f, 3.25f, -6.f);
  // Explicit master rather than relying on the 0-means-default sentinel, so anything
  // this bed is written into round-trips through JSON/the F2 sliders unambiguously.
  entrainment.set_master_db(-28.f);
  return entrainment;
}

namespace
{
  // Preset order is stable for the F2 selector and command listing.
  // Roles label matching layers in the UI; only numeric values are persisted.
  template <int N>
  BedPreset bed_preset(const char* name, const BedPresetLayer (&layers)[N])
  {
    return BedPreset{name, layers, N};
  }

  const BedPresetLayer kBimboDrone[] = {
      {"high", 312.f, 5.f, 0.f, 3.f},
      {"low", 60.f, 3.25f, -6.f, 3.f},
  };
  const BedPresetLayer kReactor[] = {
      {"high", 300.f, 7.f, 0.f, 4.f},
      {"mid_high", 225.f, 4.6f, -4.f, 3.5f},
      {"mid_low", 165.f, 3.3f, -8.f, 3.f},
      {"low", 90.f, 2.55f, -14.f, 2.5f},
  };
  const BedPresetLayer kDescent[] = {
      {"theta", 200.f, 5.f, 0.f, 4.f},
      {"deep_theta", 120.f, 3.25f, -3.f, 3.f},
      {"delta", 55.f, 2.55f, -6.f, 2.f},
  };
  const BedPresetLayer kDreamy[] = {
      {"root", 200.f, 6.f, -2.f, 4.f},
      {"third", 250.f, 4.5f, -4.f, 3.5f},
      {"fifth", 300.f, 3.4f, -2.f, 3.f},
      {"maj7", 375.f, 2.6f, -8.f, 2.5f},
  };
  const BedPresetLayer kCelestial[] = {
      {"root", 200.f, 6.f, 0.f, 4.f},
      {"third", 250.f, 4.5f, -4.f, 3.5f},
      {"sharp4", 281.25f, 3.4f, -9.f, 3.f},
      {"octave", 400.f, 2.6f, -9.f, 2.5f},
  };
  const BedPresetLayer kWarm[] = {
      {"root", 200.f, 6.f, -2.f, 4.f},
      {"third", 250.f, 4.5f, -4.f, 3.5f},
      {"fifth", 300.f, 3.4f, -2.f, 3.f},
      {"h7", 350.f, 2.6f, -7.f, 2.5f},
  };
  const BedPresetLayer kFloating[] = {
      {"a", 200.f, 6.f, -2.f, 4.f},
      {"b", 250.f, 4.5f, -4.f, 3.5f},
      {"c", 312.5f, 3.4f, -4.f, 3.f},
      {"d", 390.625f, 2.6f, -9.f, 2.5f},
  };
  const BedPresetLayer kSacred[] = {
      {"root", 180.f, 6.f, 0.f, 4.f},
      {"fifth", 270.f, 4.5f, -4.f, 3.5f},
      {"octave", 360.f, 3.4f, -6.f, 3.f},
      {"twelfth", 450.f, 2.6f, -10.f, 2.5f},
  };

  const BedPreset kPresets[] = {
      bed_preset("bimbo-drone", kBimboDrone),
      bed_preset("reactor", kReactor),
      bed_preset("descent", kDescent),
      bed_preset("dreamy", kDreamy),
      bed_preset("celestial", kCelestial),
      bed_preset("warm", kWarm),
      bed_preset("floating", kFloating),
      bed_preset("sacred", kSacred),
  };
  static_assert(sizeof(kPresets) / sizeof(kPresets[0]) == 8, "eight conditioner presets");
}

int bed_preset_count()
{
  return static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0]));
}

const BedPreset& bed_preset_at(int index)
{
  return kPresets[index];
}

const BedPreset* find_bed_preset(const std::string& name)
{
  for (const auto& preset : kPresets) {
    if (name == preset.name) {
      return &preset;
    }
  }
  return nullptr;
}

const BedPreset* match_bed_preset(const trance_pb::Entrainment& entrainment)
{
  if (entrainment.layer_size() == 0) {
    return nullptr;
  }
  for (const auto& preset : kPresets) {
    if (preset.layer_count != entrainment.layer_size()) {
      continue;
    }
    bool same = true;
    for (int i = 0; i < preset.layer_count; ++i) {
      const auto& layer = entrainment.layer(i);
      const auto& want = preset.layers[i];
      if (layer.center_hz() != want.center_hz || layer.pulse_hz() != want.pulse_hz ||
          layer.amplitude_db() != want.amplitude_db || layer.binaural_hz() != want.binaural_hz) {
        same = false;
        break;
      }
    }
    if (same) {
      return &preset;
    }
  }
  return nullptr;
}

void apply_bed_preset(trance_pb::Entrainment& entrainment, const BedPreset& preset)
{
  entrainment.clear_layer();
  for (int i = 0; i < preset.layer_count; ++i) {
    const auto& src = preset.layers[i];
    auto* layer = entrainment.add_layer();
    layer->set_center_hz(src.center_hz);
    layer->set_pulse_hz(src.pulse_hz);
    layer->set_amplitude_db(src.amplitude_db);
    layer->set_binaural_hz(src.binaural_hz);
  }
}

bool is_enabled(const trance_pb::PlaylistItem_NextItem& next,
                const std::map<std::string, std::string>& variables)
{
  if (next.condition_variable_name().empty()) {
    return true;
  }
  std::string value;
  auto it = variables.find(next.condition_variable_name());
  if (it != variables.end()) {
    value = it->second;
  }
  return value == next.condition_variable_value();
};

void search_resources(trance_pb::Session& session, const std::string& root,
                      std::map<std::string, std::string>& theme_scan)
{
  auto& themes = *session.mutable_theme_map();

  std::filesystem::path root_path(root);
  for (auto it = std::filesystem::recursive_directory_iterator(root_path);
       it != std::filesystem::recursive_directory_iterator(); ++it) {
    if (it->is_regular_file()) {
      // Lexical, not std::filesystem::relative: that resolves every component of both
      // paths on disk, for every file, and was most of a large library's startup time.
      // The iterator's paths always begin with root_path. It also keeps a symlinked file
      // in the folder that lists it rather than wherever its target lives.
      auto relative_path = it->path().lexically_relative(root_path);
      if (relative_path.begin() == relative_path.end()) {
        continue;
      }
      if (is_scan_ignored(relative_path)) {
        continue;
      }
      auto theme_name = theme_name_for(relative_path);

      auto rel_str = relative_path.string();
      auto& theme = themes[theme_name];
      switch (classify_scanned_file(rel_str)) {
      case ScanKind::animation:
        theme.add_animation_path(rel_str);
        break;
      case ScanKind::font:
        theme.add_font_path(rel_str);
        break;
      case ScanKind::text:
        add_text_lines_from_file(theme, it->path());
        break;
      case ScanKind::audio:
        theme.add_audio_path(rel_str);
        break;
      case ScanKind::image:
        theme.add_image_path(rel_str);
        break;
      }
    }
  }

  // NO cross-theme merge. The retired /wildcards/ pseudo-theme used to fold every loose
  // root file into every other theme, which had two bad consequences: a folder with junk
  // (or, as in any real media library, a few hundred unsorted files) at its root diluted
  // every theme with the same content, and -- because no single directory then reproduced
  // a theme -- it DISABLED `scan` persistence for the whole folder, freezing every theme
  // as an explicit list that goes stale the moment a file is added. Loose root files are
  // now simply kRootThemeName, a first-class theme with its own rotation weight.
  //
  // Consequence worth stating: every theme here is exactly one directory's own files, so
  // every one of them is faithfully reproducible from its folder and gets a scan entry
  // unconditionally -- no wildcards_empty gate.
  themes.erase("default");
  set_default_playlist(session, "default");
  auto& program = (*session.mutable_program_map())["default"];
  // Write REAL enabled_theme entries rather than the deprecated enabled_theme_name list.
  // The saver only serializes enabled_theme, so seeding the old field left the written
  // file claiming a single theme called "default" -- one that no longer exists -- and
  // relying on validate_program's all-zero rescue to silently re-enable everything at
  // the next load. That happened to work, but the file on disk did not describe the
  // session it produced. Both are cleared first: get_default_session()'s placeholder
  // "default" entry would otherwise survive as a dangling name.
  program.clear_enabled_theme_name();
  program.clear_enabled_theme();
  for (auto& pair : themes) {
    // Every discovered theme starts enabled at weight 1 -- a folder that exists is
    // content the user has, so it is in until they say otherwise.
    auto* enabled = program.add_enabled_theme();
    enabled->set_theme_name(pair.first);
    enabled->set_random_weight(1);
    // kRootThemeName's directory is the scan root itself; every other theme's name IS
    // its root-relative directory path.
    theme_scan[pair.first] = pair.first == kRootThemeName ? "." : pair.first;
  }
  session.set_first_playlist_item("default");
}

void search_resources(trance_pb::Theme& theme, const std::string& root)
{
  std::filesystem::path root_path(root);
  // ONE directory's own files. Not recursive: a subdirectory is a theme in its own
  // right, so recursing would make a parent silently swallow its children's content.
  for (const auto& entry : std::filesystem::directory_iterator(root_path)) {
    if (!entry.is_regular_file()) {
      continue;
    }
    auto relative_path = entry.path().lexically_relative(root_path);
    if (relative_path.begin() == relative_path.end()) {
      continue;
    }
    if (is_scan_ignored(relative_path)) {
      continue;
    }
    auto rel_str = relative_path.string();
    switch (classify_scanned_file(rel_str)) {
    case ScanKind::animation:
      theme.add_animation_path(rel_str);
      break;
    case ScanKind::font:
      theme.add_font_path(rel_str);
      break;
    case ScanKind::text:
      add_text_lines_from_file(theme, entry.path());
      break;
    case ScanKind::audio:
      theme.add_audio_path(rel_str);
      break;
    case ScanKind::image:
      theme.add_image_path(rel_str);
      break;
    }
  }
}

trance_pb::System load_system(const std::string& path)
{
  if (!has_json_extension(path)) {
    fatal_non_json_path(path);
  }
  auto system = load_system_json(path);
  validate_system(system);
  return system;
}

void save_system(const trance_pb::System& system, const std::string& path)
{
  save_system_json(system, path);
}

trance_pb::System get_default_system()
{
  trance_pb::System system;
  system.set_enable_vsync(true);
  system.mutable_draw_depth()->set_draw_depth(.5f);
  system.mutable_eye_spacing()->set_eye_spacing(1.f / 16);
  system.set_image_cache_size(64);
  system.set_animation_buffer_size(32);
  system.set_font_cache_size(8);

  // Dead schema, deliberately still written: the video-export path is gone, but the
  // system.json loader's allow-list still accepts this key precisely so existing
  // configs keep loading (see check_unknown_keys in session_json.cpp). Keeping the
  // writer and the reader in step costs nothing and avoids a one-way format skew.
  auto& export_settings = *system.mutable_last_export_settings();
  export_settings.set_width(1280);
  export_settings.set_height(720);
  export_settings.set_fps(30);
  export_settings.set_length(60);
  export_settings.set_quality(2);
  export_settings.set_threads(4);

  return system;
}

void validate_system(trance_pb::System& system)
{
  if (!system.has_draw_depth()) {
    system.mutable_draw_depth()->set_draw_depth(.5f);
  }
  system.mutable_draw_depth()->set_draw_depth(
      std::max(0.f, std::min(1.f, system.draw_depth().draw_depth())));
  if (!system.has_eye_spacing()) {
    system.mutable_eye_spacing()->set_eye_spacing(1.f / 16);
  }
  system.mutable_eye_spacing()->set_eye_spacing(
      std::max(-1.f, std::min(1.f, system.eye_spacing().eye_spacing())));
  system.set_image_cache_size(std::max(16u, system.image_cache_size()));
  system.set_animation_buffer_size(std::max(8u, system.animation_buffer_size()));
  system.set_font_cache_size(std::max(2u, system.font_cache_size()));
}

trance_pb::Session load_session(const std::string& path, SessionJsonSidecar& sidecar)
{
  if (has_legacy_session_extension(path)) {
    auto json_path = sibling_with_extension(path, ".json");
    if (std::filesystem::exists(json_path)) {
      // A previous conversion (or hand-authored JSON) already sits next to the legacy
      // file -- prefer it; a conversion never overwrites an existing .json.
      std::cout << "using existing " << json_path << " for " << path << std::endl;
      return load_session(json_path, sidecar);
    }
    return convert_legacy_session(path, json_path, sidecar);
  }
  if (!has_json_extension(path)) {
    fatal_non_json_path(path);
  }
  if (!std::filesystem::exists(path)) {
    // A missing .json with a same-stem legacy .session sibling gets the same
    // auto-convert ("foo.json" -> "foo.session", "foo.session.json" -> "foo.session");
    // a missing .json with no sibling falls through to the ordinary missing-file error
    // from load_session_json.
    auto legacy_path = sibling_with_extension(path, "");
    if (!has_legacy_session_extension(legacy_path)) {
      legacy_path += ".session";
    }
    if (std::filesystem::exists(legacy_path)) {
      return convert_legacy_session(legacy_path, path, sidecar);
    }
  }
  auto root = std::filesystem::path{path}.parent_path().string();
  auto session = load_session_json(path, root, sidecar);
  validate_session(session);
  return session;
}

trance_pb::Session load_session(const std::string& path)
{
  SessionJsonSidecar sidecar;
  return load_session(path, sidecar);
}

void save_session(const trance_pb::Session& session, const std::string& path,
                   SessionJsonSidecar& sidecar)
{
  auto root = std::filesystem::path{path}.parent_path().string();
  save_session_json(session, path, root, sidecar);
}

trance_pb::Session get_default_session()
{
  trance_pb::Session session;
  set_default_playlist(session, "default");
  set_default_program(session, "default");
  validate_session(session);
  return session;
}

void validate_session(trance_pb::Session& session)
{
  if (session.theme_map().empty()) {
    (*session.mutable_theme_map())["default"];
  }
  if (session.playlist().empty() && session.program_map().empty()) {
    set_default_playlist(session, "default");
    set_default_program(session, "default");
  }
  if (session.playlist().empty()) {
    set_default_playlist(session, session.program_map().begin()->first);
  }
  if (session.program_map().empty()) {
    set_default_program(session, "default");
  }
  for (auto& pair : *session.mutable_variable_map()) {
    validate_variable(pair.second);
  }
  for (auto& pair : *session.mutable_playlist()) {
    validate_playlist_item(pair.second, session);
  }
  for (auto& pair : *session.mutable_program_map()) {
    validate_program(pair.second, session);
  }
  auto it = session.playlist().find(session.first_playlist_item());
  if (it == session.playlist().end()) {
    session.set_first_playlist_item(session.playlist().begin()->first);
  }
}
