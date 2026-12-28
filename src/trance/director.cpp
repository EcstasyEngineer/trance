#include <trance/director.h>
#include <trance/visual/builtin_visuals.h>
#include <common/session.h>
#include <common/util.h>
#include <trance/media/audio.h>
#include <trance/media/font.h>
#include <trance/theme_bank.h>
#include <trance/visual/api.h>
#include <trance/visual/builtin_patterns.h>
#include <trance/visual/compiled_visual.h>
#include <trance/visual/pattern_parser.h>
#include <trance/visual/cyclers.h>
#include <trance/visual/visual.h>
#include <algorithm>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

#pragma warning(push, 0)
extern "C" {
#include <GL/glew.h>
}
#include <common/trance.pb.h>
#include <SFML/OpenGL.hpp>
#pragma warning(pop)

namespace
{
  const uint32_t spiral_type_max = 7;

  // Reference presentation rate for render-time accumulation. A pattern's per-frame
  // rates (spiral speed, the warp time base) were authored against a 60Hz present, so
  // playback-elapsed time is converted back into 60Hz frames rather than the numbers
  // being rescaled: at 60Hz nothing changes, and every other rate -- 90Hz headset,
  // 144Hz monitor, a stuttering frame -- now advances by the time it actually took.
  const double kRenderMutationFps = 60.0;
}

// Declared in director.h; also used by main.cpp's --lint.
uint32_t locked_period_frames(const trance_pb::Program& program)
{
  float best_db = -1e30f;
  float hz = 0.f;
  for (const auto& l : program.entrainment().layer()) {
    if (l.pulse_hz() > 0.f && l.amplitude_db() >= best_db) {
      best_db = l.amplitude_db();
      hz = l.pulse_hz();
    }
  }
  return hz > 0.f ? uint32_t(double(program.global_fps()) / double(hz) + 0.5) : 0;
}
#include "shaders.h"

Director::Director(const trance_pb::Session& session, const trance_pb::System& system,
                   ThemeBank& themes, const trance_pb::Program& program, ScreenRenderer& renderer,
                   Audio& audio)
: _session{session}
, _system{system}
, _themes{themes}
, _program{&program}
, _new_program{0}
, _spiral_program{0}
, _quad_buffer{0}
, _position_buffer{0}
, _texture_buffer{0}
, _render_state{ScreenRenderer::State::NONE}
, _mutation_seconds{0.}
, _pass_index{0}
, _renderer{renderer}
, _last_visual_selection{0}
, _last_custom_index{-1}
, _debug_overlay{false}
, _debug_font_loaded{false}
, _debug_font_ok{false}
, _audio{audio}
{
  static const std::size_t gl_preload = 1000;
  for (std::size_t i = 0; i < gl_preload; ++i) {
    themes.get_image(false);
    themes.get_image(true);
  }

  _new_program = compile(new_vertex, new_fragment);
  _spiral_program = compile(spiral_vertex, spiral_fragment);

  static const float quad_data[] = {-1.f, -1.f, 1.f, -1.f, -1.f, 1.f,
                                    1.f,  -1.f, 1.f, 1.f,  -1.f, 1.f};
  // Resolved once. Asking the driver by name on every draw makes a threaded driver finish
  // everything queued ahead of the question, including a wait on the previous swap.
  const auto uniform = [](GLuint program, const char* name) {
    return glGetUniformLocation(program, name);
  };
  _image_locations.texture = uniform(_new_program, "texture");
  _image_locations.near_plane = uniform(_new_program, "near_plane");
  _image_locations.far_plane = uniform(_new_program, "far_plane");
  _image_locations.eye_offset = uniform(_new_program, "eye_offset");
  _image_locations.colour = uniform(_new_program, "colour");
  _image_locations.warp_amp = uniform(_new_program, "warp_amp");
  _image_locations.warp_wavelength = uniform(_new_program, "warp_wavelength");
  _image_locations.warp_speed = uniform(_new_program, "warp_speed");
  _image_locations.warp_time = uniform(_new_program, "warp_time");
  _image_locations.virtual_position = glGetAttribLocation(_new_program, "virtual_position");
  _image_locations.texture_coord = glGetAttribLocation(_new_program, "texture_coord");
  _spiral_locations.near_plane = uniform(_spiral_program, "near_plane");
  _spiral_locations.far_plane = uniform(_spiral_program, "far_plane");
  _spiral_locations.eye_offset = uniform(_spiral_program, "eye_offset");
  _spiral_locations.aspect_ratio = uniform(_spiral_program, "aspect_ratio");
  _spiral_locations.width = uniform(_spiral_program, "width");
  _spiral_locations.spiral_type = uniform(_spiral_program, "spiral_type");
  _spiral_locations.time = uniform(_spiral_program, "time");
  _spiral_locations.acolour = uniform(_spiral_program, "acolour");
  _spiral_locations.bcolour = uniform(_spiral_program, "bcolour");
  _spiral_locations.device_position = glGetAttribLocation(_spiral_program, "device_position");

  glGenBuffers(1, &_position_buffer);
  glGenBuffers(1, &_texture_buffer);
  glGenBuffers(1, &_quad_buffer);
  glBindBuffer(GL_ARRAY_BUFFER, _quad_buffer);
  glBufferData(GL_ARRAY_BUFFER, sizeof(float) * 12, quad_data, GL_STATIC_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, 0);

  // max_height(), not height(): the font atlas is rasterized ONCE here, at a fixed pixel
  // size, and no pass is running yet -- so height() can only report the window and would
  // hand a headset an atlas sized for the desktop (trap 2's first site; see
  // ScreenRenderer::max_height for the full rationale and the phase 4 caveat).
  _visual_api.reset(new VisualApiImpl{*this, _themes, session, system, _renderer.max_height()});
  build_builtin_patterns();
  rebuild_custom_patterns();
  _compile_stamp = compile_stamp(*_program);
  change_visual(0);
  _renderer.init();
}

Director::~Director()
{
  glDeleteBuffers(1, &_quad_buffer);
  glDeleteBuffers(1, &_position_buffer);
  glDeleteBuffers(1, &_texture_buffer);
}

std::string Director::compile_stamp(const trance_pb::Program& program) const
{
  std::string stamp = std::to_string(program.global_fps());
  stamp.push_back('\n');
  stamp += program.entrainment().SerializeAsString();
  stamp.push_back('\n');
  // Builtin weights are read live, but pin membership and pin weights are copied
  // into _pinned_visuals. Custom weights are copied into _custom_patterns.
  for (const auto& type : program.visual_type()) {
    stamp += std::to_string(static_cast<int>(type.type()));
    stamp.push_back(' ');
    stamp += std::to_string(type.random_weight());
    stamp.push_back(type.pinned() ? 'p' : '-');
    stamp.push_back('\n');
  }
  for (const auto& src : program.custom_visual_pattern()) {
    stamp += src.name();
    stamp.push_back('\n');
    stamp += src.source_text();
    stamp.push_back('\n');
    stamp += std::to_string(src.random_weight());
    stamp.push_back(src.enabled() ? 'e' : '-');
    stamp.push_back(src.pinned() ? 'p' : '-');
    stamp.push_back('\n');
  }
  return stamp;
}

void Director::set_program(const trance_pb::Program& program)
{
  _program = &program;
  const std::string stamp = compile_stamp(program);
  if (stamp == _compile_stamp) {
    return;
  }
  _compile_stamp = stamp;
  rebuild_custom_patterns();
}

void Director::build_builtin_patterns()
{
  _builtin_compiled.clear();
  // Entrainment beat period in frames for `every locked` (Extension #2): the period of the
  // program's highest-amplitude pulsed layer. 0 when there is no pulsed bed (`locked` then
  // hard-errors). A compile-time snapshot of the program's bed; it does not track a live
  // reconfigure, which is fine -- the bed is static per program.
  uint32_t locked_frames = locked_period_frames(*_program);
  for (uint32_t t = 1; t <= 8; ++t) {
    // Builtins compile native V4 ASTs; custom sources retain V3 compatibility.
    std::string v3_source = builtin::pattern_source_v4(t);
    if (v3_source.empty()) {
      continue;
    }
    auto v3 = pattern::parse_source(v3_source, locked_frames);
    if (!v3.ok) {
      // Built-in sources are compile-time constants, so a parse failure is a build bug --
      // fail fast and loud rather than risk a null visual at selection time.
      throw std::runtime_error("built-in V4 pattern " + std::to_string(t) +
                               " failed to parse: " + v3.error);
    }
    for (const auto& w : v3.warnings) {
      std::cerr << "V4 built-in " << t << " warning: " << w << std::endl;
    }
    pattern::Parsed parsed;
    parsed.name = std::move(v3.name);
    parsed.weight = 1;
    parsed.root = std::move(v3.root);
    parsed.render_block = std::move(v3.render_block);
    _builtin_compiled.emplace(t, std::move(parsed));
  }
}

void Director::rebuild_custom_patterns()
{
  _custom_patterns.clear();
  _last_custom_index = -1;
  _pinned_visuals.clear();
  for (const auto& type : _program->visual_type()) {
    if (type.pinned() && type.type() != trance_pb::Program_VisualType_NONE) {
      PinnedVisual pin;
      pin.is_custom = false;
      pin.builtin_type = static_cast<uint32_t>(type.type());
      pin.weight = type.random_weight() ? type.random_weight() : 1;
      _pinned_visuals.push_back(pin);
    }
  }
  const uint32_t locked_frames = locked_period_frames(*_program);
  for (const auto& src : _program->custom_visual_pattern()) {
    if (!src.enabled()) {
      continue;
    }

    auto v3 = pattern::parse_source(src.source_text(), locked_frames);
    if (!v3.ok) {
      // A custom pattern that fails to parse is surfaced and skipped -- not a crash, and
      // not a silent black screen: the rest of the program's visuals still play.
      std::cerr << "skipping custom pattern '" << src.name() << "': " << v3.error << std::endl;
      continue;
    }
    for (const auto& w : v3.warnings) {
      std::cerr << "custom pattern '" << src.name() << "' warning: " << w << std::endl;
    }
    pattern::Parsed parsed;
    // Carry the proto's name/weight (authoritative) over the in-source ones.
    parsed.name = src.name();
    parsed.weight = src.random_weight();
    parsed.root = std::move(v3.root);
    parsed.render_block = std::move(v3.render_block);
    // Recorded here, not from the proto index: a pattern that is disabled or fails
    // to parse never lands in _custom_patterns, so the pin has to follow the entry
    // that actually made it in. A pinned-but-unparseable pattern leaves the pin
    // unset and the program falls back to its normal shuffle.
    if (src.pinned()) {
      PinnedVisual pin;
      pin.is_custom = true;
      pin.custom_index = int(_custom_patterns.size());
      pin.weight = src.random_weight() ? src.random_weight() : 1;
      _pinned_visuals.push_back(pin);
    }
    _custom_patterns.push_back(std::move(parsed));
  }
}

void Director::update(bool allow_theme_rotation)
{
  // Keep the final executed frame drawable. Selecting/resetting here on the next
  // content tick avoids presenting a fresh, inactive visual at every boundary.
  if (_visual->cycler()->complete()) {
    change_visual(_visual->cycler()->elapsed_length());
    // The next traversal is the next section, which is the only kind most built-ins
    // have. Reported before the attempt below, so a hit lands on the boundary.
    _themes.rotation_section_changed();
  }
  // Theme rotation is the engine's policy (a playback clock, or a chance per section
  // change), not a grammar effect. One attempt on the first content tick of the iteration. The
  // caller passes false when a pin swap was already attempted, and false again
  // for every later tick in the same catch-up drain.
  // The F2 "next" button is the same attempt as a due clock, including the
  // cache wait. A miss stays requested. An empty pool is cleared so the button
  // can be pressed again.
  const bool manual_advance = _themes.advance_requested();
  if (allow_theme_rotation && (_themes.rotation_due() || manual_advance)) {
    if (!_themes.rotation_has_candidate()) {
      _themes.note_rotation_empty();
      _themes.clear_advance_request();
    } else if (_visual_api->change_themes()) {
      _themes.acknowledge_rotation();
      _themes.clear_advance_request();
      _visual_api->reroll_font_and_spiral();
    } else {
      _themes.note_rotation_waiting();
    }
  }
  _visual->cycler()->advance();
  // A section change inside the pattern is known only once it has been advanced
  // into, so a chance hit here swaps on the next content tick.
  const uint64_t section_changes = _visual->cycler()->section_changes();
  if (section_changes != _section_changes_seen) {
    _section_changes_seen = section_changes;
    _themes.rotation_section_changed();
  }
  log_playback_state();
  _renderer.update();
}

void Director::render(double elapsed_seconds, bool blank) const
{
  Image::delete_textures();
  _visual_api->debug_begin_frame();
  // The render-mutation epoch (trap 1), established ONCE here, before any pass: how much
  // playback time this frame covers, and a pass counter so every accumulating render op
  // fires on the first pass only. Never per pass -- the two eyes have to draw identical
  // content, and the desktop pass after them has to show the same frame again.
  _mutation_seconds = elapsed_seconds;
  _pass_index = 0;
  _renderer.render(
      [&](ScreenRenderer::State state) {
        _render_state = state;
        // Per-PASS epoch, the counterpart of the per-frame one above: rewinds the replay
        // of anything the first pass resolved for the whole frame (the animation-lane
        // pulls). Must run before the render block is evaluated, not after.
        _visual_api->begin_pass();
        _visual->render(*_visual_api);
        // Only draw the HUD on the flat screen pass (not per-eye VR targets).
        if (_debug_overlay && state == ScreenRenderer::State::NONE) {
          draw_debug_overlay();
        }
        ++_pass_index;
      },
      blank);
}

bool Director::render_mutations_enabled() const
{
  // See the declaration: the frame's first pass owns every accumulating render-time
  // mutation, whether the frame is one pass (desktop only) or three (both eyes, then the
  // desktop).
  return _pass_index == 0;
}

double Director::render_mutation_frames() const
{
  return _pass_index == 0 ? _mutation_seconds * kRenderMutationFps : 0.;
}

void Director::toggle_debug_overlay()
{
  _debug_overlay = !_debug_overlay;
}

void Director::play_theme_audio(const std::string& path, bool loop)
{
  _audio.play_theme_audio(path, loop);
}

void Director::stop_theme_audio()
{
  _audio.stop_theme_audio();
}

void Director::set_theme_audio_volume(float volume)
{
  _audio.set_theme_audio_volume(volume);
}

const trance_pb::Program& Director::program() const
{
  return *_program;
}

bool Director::vr_enabled() const
{
  return _renderer.vr_enabled();
}

bool Director::vr_pass() const
{
  return _render_state != ScreenRenderer::State::NONE;
}

void Director::force_builtin_visual(uint32_t visual_type)
{
  _forced_builtin_type = visual_type;
  _forced_pattern.reset();
  change_visual(0);
}

std::string Director::force_pattern_from_source(const std::string& source, const std::string& name)
{
  // Same parse path + locked-beat-period source as rebuild_custom_patterns(): themes and
  // entrainment still come from the session/program, only the visual schedule is forced.
  const uint32_t locked_frames = locked_period_frames(*_program);
  auto v3 = pattern::parse_source(source, locked_frames);
  if (!v3.ok) {
    return v3.error;
  }
  for (const auto& w : v3.warnings) {
    std::cerr << "pattern '" << name << "' warning: " << w << std::endl;
  }
  pattern::Parsed parsed;
  parsed.name = name;
  parsed.weight = 1;
  parsed.root = std::move(v3.root);
  parsed.render_block = std::move(v3.render_block);
  _forced_pattern.reset(new pattern::Parsed{std::move(parsed)});
  _forced_builtin_type = 0;
  // A new source must rebuild even when the previous force was also custom
  // index zero; that index describes selection, not the source's identity.
  _last_custom_index = -1;
  change_visual(0);
  return {};
}

void Director::clear_forced_visual()
{
  if (!_forced_pattern && !_forced_builtin_type) {
    return;
  }
  _forced_pattern.reset();
  _forced_builtin_type = 0;
  // A forced pattern occupied _last_custom_index 0 and a forced built-in left
  // _last_visual_selection set, both of which change_visual() reads as "this is already
  // playing, just reset() it" -- so clear them first or the release would restart the
  // forced visual instead of leaving it.
  _last_custom_index = -1;
  _last_visual_selection = trance_pb::Program_VisualType_NONE;
  _custom_visual_name.clear();
  change_visual(0);
}

bool Director::visual_forced() const
{
  return _forced_pattern != nullptr || _forced_builtin_type != 0;
}

void Director::set_warp(float amp, float wavelength, float speed)
{
  // v3 wave warp. Called once per frame from the render block (before the image draws); the
  // time base advances per call so the wave animates. amp 0 => the shader leaves coords untouched.
  _warp_amp = amp;
  _warp_wavelength = wavelength;
  _warp_speed = speed;
  // The time base is the accumulating part: it advances once per FRAME (eval_render
  // suppresses this call on every pass after the first -- VisualRender::
  // render_mutations_enabled), and by the PLAYBACK time that frame covers rather than a
  // hardcoded 1/60th. Same wave speed at 60Hz as it always had, and now the same speed
  // whatever rate the frame was actually presented at -- including the moment a 90Hz
  // headset attaches (trap 1). Frozen while paused, where the elapsed time is 0.
  _warp_time += float(render_mutation_frames() / kRenderMutationFps);
}

void Director::render_spiral(float spiral, uint32_t spiral_width, uint32_t spiral_type) const
{
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_TEXTURE_2D);
  glDisable(GL_CULL_FACE);

  auto aspect_ratio = float(_renderer.view_width()) / float(_renderer.height());

  glUseProgram(_spiral_program);
  glUniform1f(_spiral_locations.near_plane, 1.f);
  glUniform1f(_spiral_locations.far_plane, 1.f + far_plane_distance());
  glUniform1f(_spiral_locations.eye_offset, eye_offset());
  glUniform1f(_spiral_locations.aspect_ratio, aspect_ratio);
  glUniform1f(_spiral_locations.width, float(spiral_width));
  glUniform1f(_spiral_locations.spiral_type, float(spiral_type));
  glUniform1f(_spiral_locations.time, spiral);
  glUniform4f(_spiral_locations.acolour, _program->spiral_colour_a().r(),
              _program->spiral_colour_a().g(), _program->spiral_colour_a().b(),
              _program->spiral_colour_a().a());
  glUniform4f(_spiral_locations.bcolour, _program->spiral_colour_b().r(),
              _program->spiral_colour_b().g(), _program->spiral_colour_b().b(),
              _program->spiral_colour_b().a());

  const auto position_location = GLuint(_spiral_locations.device_position);
  glEnableVertexAttribArray(position_location);
  glBindBuffer(GL_ARRAY_BUFFER, _quad_buffer);
  glVertexAttribPointer(position_location, 2, GL_FLOAT, false, 0, 0);
  glDrawArrays(GL_TRIANGLES, 0, 6);
  glDisableVertexAttribArray(position_location);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void Director::render_image(const Image& image, float alpha, float zoom_origin, float zoom) const
{
  if (alpha <= 0.f) {
    // Fully transparent layers leave every pixel as it was, but still cost a full-screen
    // blend each.
    return;
  }
  if (!image) {
    // An empty image (failed load / theme with nothing drawable) must not
    // draw: zero dimensions make the scale maths NaN and texture 0 renders a
    // black quad over the frame.
    return;
  }
  std::vector<float> position_data;

  std::vector<float> texture_data;

  auto x_scale = float(image.width()) / _renderer.width();
  auto y_scale = float(image.height()) / _renderer.height();
  auto x_size = std::min(1.f, x_scale / y_scale);
  auto y_size = std::min(1.f, y_scale / x_scale);
  // Per PASS, not per run (trap 2): the headset's quad subtends a much wider field than
  // the desktop window does, so the image is drawn smaller in the eye passes and at full
  // size in the desktop pass of the very same frame.
  if (vr_pass()) {
    x_size /= 2.5;
    y_size /= 2.5;
  }

  GLsizei vertex_count = 0;
  auto add_quad = [&](int x, int y, bool x_flip, bool y_flip) {
    auto x_offset = 2 * x * x_size;
    auto y_offset = 2 * y * y_size;
    vertex_count += 6;

    position_data.insert(position_data.end(),
                         {x_offset - x_size, y_offset - y_size, zoom, zoom_origin,
                          x_offset + x_size, y_offset - y_size, zoom, zoom_origin,
                          x_offset - x_size, y_offset + y_size, zoom, zoom_origin,
                          x_offset + x_size, y_offset - y_size, zoom, zoom_origin,
                          x_offset + x_size, y_offset + y_size, zoom, zoom_origin,
                          x_offset - x_size, y_offset + y_size, zoom, zoom_origin});

    texture_data.insert(
        texture_data.end(),
        {x_flip ? 1.f : 0.f, y_flip ? 0.f : 1.f, x_flip ? 0.f : 1.f, y_flip ? 0.f : 1.f,
         x_flip ? 1.f : 0.f, y_flip ? 1.f : 0.f, x_flip ? 0.f : 1.f, y_flip ? 0.f : 1.f,
         x_flip ? 0.f : 1.f, y_flip ? 1.f : 0.f, x_flip ? 1.f : 0.f, y_flip ? 1.f : 0.f});
  };

  // The vertex shader projects each quad scaled by
  // k = ((1 - origin) * far + origin) / (far - zoom * (far - 1)) (near = 1):
  // k == 1 exactly when zoom == origin, and k < 1 whenever origin > zoom, which
  // contracts the whole grid toward screen centre. The coverage loops below must
  // measure with the projected size or the uncovered edge clears to black bars.
  // Floored at 1/16: tile count grows as 1/k, and past that point the shrink is
  // an authoring error rather than a coverage bug worth thousands of quads.
  const auto far_p = 1.f + far_plane_distance();
  auto cover = ((1.f - zoom_origin) * far_p + zoom_origin) / (far_p - zoom * (far_p - 1.f));
  cover = std::max(1.f / 16.f, std::min(1.f, cover));

  for (int x = 0;
       cover * x_size * (2 * x - 1) < 1 + std::abs(_system.eye_spacing().eye_spacing()); ++x) {
    for (int y = 0; cover * y_size * (2 * y - 1) < 1; ++y) {
      add_quad(x, y, x % 2, y % 2);
      if (x) {
        add_quad(-x, y, x % 2, y % 2);
      }
      if (y) {
        add_quad(x, -y, x % 2, y % 2);
      }
      if (x && y) {
        add_quad(-x, -y, x % 2, y % 2);
      }
    }
  }
  // Avoids the very edge of images.
  static const auto epsilon = 1.f / 256;
  for (auto& uv : texture_data) {
    uv = uv * (1 - epsilon) + epsilon / 2;
  }

  glBindBuffer(GL_ARRAY_BUFFER, _position_buffer);
  glBufferData(GL_ARRAY_BUFFER, sizeof(float) * position_data.size(), position_data.data(),
               GL_STREAM_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, 0);

  glBindBuffer(GL_ARRAY_BUFFER, _texture_buffer);
  glBufferData(GL_ARRAY_BUFFER, sizeof(float) * texture_data.size(), texture_data.data(),
               GL_STREAM_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, 0);

  glEnable(GL_BLEND);
  glDisable(GL_TEXTURE_2D);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glUseProgram(_new_program);

  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, image.texture());
  glUniform1i(_image_locations.texture, 0);
  glUniform1f(_image_locations.near_plane, 1.f);
  glUniform1f(_image_locations.far_plane, 1.f + far_plane_distance());
  glUniform1f(_image_locations.eye_offset, eye_offset());
  glUniform4f(_image_locations.colour, 1.f, 1.f, 1.f, alpha);
  glUniform1f(_image_locations.warp_amp, _warp_amp);
  glUniform1f(_image_locations.warp_wavelength, _warp_wavelength);
  glUniform1f(_image_locations.warp_speed, _warp_speed);
  glUniform1f(_image_locations.warp_time, _warp_time);

  const auto position_location = GLuint(_image_locations.virtual_position);
  glEnableVertexAttribArray(position_location);
  glBindBuffer(GL_ARRAY_BUFFER, _position_buffer);
  glVertexAttribPointer(position_location, 4, GL_FLOAT, false, 0, 0);

  const auto texture_location = GLuint(_image_locations.texture_coord);
  glEnableVertexAttribArray(texture_location);
  glBindBuffer(GL_ARRAY_BUFFER, _texture_buffer);
  glVertexAttribPointer(texture_location, 2, GL_FLOAT, false, 0, 0);

  glDrawArrays(GL_TRIANGLES, 0, vertex_count);

  glDisableVertexAttribArray(position_location);
  glDisableVertexAttribArray(texture_location);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
}

sf::Vector2f Director::text_size(const Font& font, const std::string& text, bool large) const
{
  return text_size(font.get_size(text, large));
}

sf::Vector2f Director::text_size(const sf::Vector2f& size) const
{
  return {size.x / _renderer.view_width(), size.y / _renderer.height()};
}

void Director::render_text(const Font& font, const std::string& text, bool large,
                           const sf::Color& colour, float scale, const sf::Vector2f& offset,
                           float zoom_origin, float zoom) const
{
  if (!colour.a) {
    return;
  }
  const auto& vertices = font.get_vertices(text, large);

  std::vector<float> position_data;

  std::vector<float> texture_data;

  for (const auto& vertex : vertices) {
    position_data.insert(position_data.end(),
                         {offset.x + 2 * scale * vertex.x / _renderer.view_width(),
                          offset.y - 2 * scale * vertex.y / _renderer.height(), zoom, zoom_origin});
    texture_data.insert(texture_data.end(), {vertex.u, vertex.v});
  }

  glBindBuffer(GL_ARRAY_BUFFER, _position_buffer);
  glBufferData(GL_ARRAY_BUFFER, sizeof(float) * position_data.size(), position_data.data(),
               GL_STREAM_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, 0);

  glBindBuffer(GL_ARRAY_BUFFER, _texture_buffer);
  glBufferData(GL_ARRAY_BUFFER, sizeof(float) * texture_data.size(), texture_data.data(),
               GL_STREAM_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, 0);

  glEnable(GL_BLEND);
  glDisable(GL_TEXTURE_2D);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glUseProgram(_new_program);

  glActiveTexture(GL_TEXTURE0);
  font.bind_texture(large);
  glUniform1i(_image_locations.texture, 0);
  glUniform1f(_image_locations.near_plane, 1.f);
  glUniform1f(_image_locations.far_plane, 1.f + far_plane_distance());
  glUniform1f(_image_locations.eye_offset, eye_offset());
  glUniform4f(_image_locations.colour, colour.r / 255.f, colour.g / 255.f,
              colour.b / 255.f, colour.a / 255.f);
  glUniform1f(_image_locations.warp_amp, 0.f);  // text never warps

  const auto position_location = GLuint(_image_locations.virtual_position);
  glEnableVertexAttribArray(position_location);
  glBindBuffer(GL_ARRAY_BUFFER, _position_buffer);
  glVertexAttribPointer(position_location, 4, GL_FLOAT, false, 0, 0);

  const auto texture_location = GLuint(_image_locations.texture_coord);
  glEnableVertexAttribArray(texture_location);
  glBindBuffer(GL_ARRAY_BUFFER, _texture_buffer);
  glVertexAttribPointer(texture_location, 2, GL_FLOAT, false, 0, 0);

  glDrawArrays(GL_QUADS, 0, GLsizei(vertices.size()));

  // Font texture must be unbound.
  glActiveTexture(GL_TEXTURE0);
  sf::Texture::bind(nullptr);

  glDisableVertexAttribArray(position_location);
  glDisableVertexAttribArray(texture_location);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void Director::change_visual(uint32_t length)
{
  const Visual* previous = _visual.get();
  select_visual(length);
  if (_visual.get() == previous && _visual && _visual->cycler()->position() &&
      !_visual->cycler()->complete()) {
    return;  // Reaffirming an existing force did not start another traversal.
  }
  if (_visual.get() != previous) {
    _progress_nodes.clear();
    if (_visual) cache_progress_nodes(_visual->cycler(), {});
    _progress_name = _progress_nodes.empty() ? "(unnamed)" : _progress_nodes.front().path;
  } else {
    for (auto& node : _progress_nodes) {
      node.active = false;
      node.position = 0;
    }
  }
  _progress_new_traversal = true;
  _section_changes_seen = _visual ? _visual->cycler()->section_changes() : 0;
}

void Director::cache_progress_nodes(const Cycler* clock, const std::string& parent)
{
  if (!clock) return;
  std::string path = parent;
  if (!clock->phase().empty()) {
    if (!path.empty()) path += '/';
    path += clock->phase();
    _progress_nodes.push_back({clock, path});
  }
  for (const auto* child : clock->children()) cache_progress_nodes(child, path);
}

void Director::log_playback_state()
{
  // Theme snapshots copy names and cache statistics, so take one only when a
  // live lane changes, rather than on every frame or every visual selection.
  const uint32_t primary = _themes.lane_generation(false);
  const uint32_t secondary = _themes.lane_generation(true);
  if (!_progress_themes_seen || primary != _progress_theme_generations[0] ||
      secondary != _progress_theme_generations[1]) {
    const auto snapshot = _themes.debug_snapshot();
    std::ostringstream out;
    out << "themes: primary=" << std::quoted(snapshot.slots[1].name)
        << " secondary=" << std::quoted(snapshot.slots[2].name) << '\n';
    std::cerr << out.str();
    _progress_themes_seen = true;
    _progress_theme_generations[0] = primary;
    _progress_theme_generations[1] = secondary;
  }

  if (_progress_new_traversal) {
    ++_progress_traversal;
    ++_progress_pending_traversals;
    _progress_new_traversal = false;
  }
  bool changed = false;
  for (auto& node : _progress_nodes) {
    const bool active = node.clock->active();
    const uint32_t position = node.clock->position();
    changed = changed || active != node.active ||
        (active && node.active && position < node.position);
    node.active = active;
    node.position = position;
  }
  if (changed) ++_progress_pending_transitions;
  if (!_progress_pending_transitions && !_progress_pending_traversals) return;

  // Rapid sections are summarized, not dumped once per content tick. Traversal
  // counts remain exact even for an unusually short pattern. Ordinary pattern
  // starts and nested section changes each get their own newline.
  const auto now = std::chrono::steady_clock::now();
  if (now < _next_progress_log) return;
  _next_progress_log = now + std::chrono::milliseconds(250);
  std::ostringstream out;
  out << (_progress_pending_traversals ? "pattern " : "  phase ") << _progress_name
      << " #" << _progress_traversal;
  if (_progress_pending_traversals > 1) {
    out << " (+" << _progress_pending_traversals << " traversals)";
  }
  if (_progress_pending_transitions > 1) {
    out << " (" << _progress_pending_transitions << " transitions)";
  }
  out << ": ";
  std::size_t active_count = 0;
  for (const auto& node : _progress_nodes) {
    if (!node.active) continue;
    if (active_count++ >= 8) continue;
    if (active_count > 1) out << " | ";
    out << node.path << ' ' << node.position << '/' << node.clock->length() << 'f';
  }
  if (!active_count) out << "complete";
  if (active_count > 8) out << " | +" << active_count - 8 << " active sections";
  out << '\n';
  std::cerr << out.str();
  _progress_pending_traversals = 0;
  _progress_pending_transitions = 0;
}

void Director::select_visual(uint32_t length)
{
  // --visual / --pattern override (main.cpp): every selection returns the forced
  // built-in or custom pattern, bypassing the weighted shuffle below entirely. Still
  // goes through reset()-vs-rebuild the same way an unforced repeat pick would, so the
  // cycler restarts cleanly each time the forced visual "completes".
  if (_forced_pattern) {
    if (_visual && _last_custom_index == 0) {
      _visual->reset();
      return;
    }
    _visual.reset(
        new CompiledVisual{*_visual_api, _forced_pattern->root, _forced_pattern->render_block});
    _last_custom_index = 0;
    _custom_visual_name = _forced_pattern->name;
    _last_visual_selection = trance_pb::Program_VisualType_NONE;
    return;
  }
  if (_forced_builtin_type) {
    auto compiled = _builtin_compiled.find(_forced_builtin_type);
    if (compiled == _builtin_compiled.end()) {
      // Caller (main.cpp) validates the name against the same table before calling
      // force_builtin_visual(), so this should be unreachable; no-op rather than crash.
      return;
    }
    if (_visual && _last_custom_index < 0 && _last_visual_selection == _forced_builtin_type) {
      _visual->reset();
      return;
    }
    _last_custom_index = -1;
    _custom_visual_name.clear();
    _visual.reset(
        new CompiledVisual{*_visual_api, compiled->second.root, compiled->second.render_block});
    _last_visual_selection = _forced_builtin_type;
    return;
  }

  // Program-level solo set (F2 / VisualTypeConfig / VisualPatternSource.pinned).
  // CLI force still wins. One solo is exclusive (same as the old single pin). Two
  // or more lottery among the set. A solo whose compiled source is missing is
  // skipped rather than freezing the screen.
  if (!_pinned_visuals.empty()) {
    auto apply_pin = [this](const PinnedVisual& pin) {
      if (pin.is_custom) {
        if (pin.custom_index < 0 || pin.custom_index >= int(_custom_patterns.size())) {
          return false;
        }
        if (_visual && _last_custom_index == pin.custom_index) {
          _visual->reset();
          return true;
        }
        const auto& p = _custom_patterns[pin.custom_index];
        _visual.reset(new CompiledVisual{*_visual_api, p.root, p.render_block});
        _last_custom_index = pin.custom_index;
        _custom_visual_name = p.name;
        _last_visual_selection = trance_pb::Program_VisualType_NONE;
        return true;
      }
      auto compiled = _builtin_compiled.find(pin.builtin_type);
      if (compiled == _builtin_compiled.end()) {
        return false;
      }
      if (_visual && _last_custom_index < 0 && _last_visual_selection == pin.builtin_type) {
        _visual->reset();
        return true;
      }
      _last_custom_index = -1;
      _custom_visual_name.clear();
      _visual.reset(
          new CompiledVisual{*_visual_api, compiled->second.root, compiled->second.render_block});
      _last_visual_selection = pin.builtin_type;
      return true;
    };

    auto current_is = [this](const PinnedVisual& pin) {
      if (pin.is_custom) {
        return _visual && _last_custom_index == pin.custom_index;
      }
      return _visual && _last_custom_index < 0 && _last_visual_selection == pin.builtin_type;
    };

    if (_pinned_visuals.size() == 1) {
      if (apply_pin(_pinned_visuals.front())) {
        return;
      }
    } else {
      bool included = false;
      uint64_t solo_total = 0;
      for (const auto& pin : _pinned_visuals) {
        solo_total += pin.weight;
        if (current_is(pin)) {
          included = true;
        }
      }
      const uint32_t fps = std::max(1u, program().global_fps());
      const uint64_t authored = uint64_t(length) * kAuthoringFps / fps;
      if (included && authored > 1024 && random(uint32_t(authored)) >= 1024) {
        return;
      }
      if (solo_total) {
        uint64_t r = random(solo_total);
        uint64_t acc = 0;
        bool applied = false;
        for (const auto& pin : _pinned_visuals) {
          acc += pin.weight;
          if (r < acc) {
            applied = apply_pin(pin);
            break;
          }
        }
        if (!applied) {
          applied = apply_pin(_pinned_visuals.back());
        }
        if (applied) {
          return;
        }
      }
    }
  }

  // 64-bit totals so a program with many large weights can't overflow the sum.
  uint64_t builtin_total = 0;
  for (const auto& type : _program->visual_type()) {
    builtin_total += type.random_weight();
  }
  uint64_t custom_total = 0;
  for (const auto& p : _custom_patterns) {
    custom_total += p.weight;
  }
  uint64_t total = builtin_total + custom_total;
  if (!total) {
    return;  // nothing selectable
  }

  // Always change if current visual isn't in the program (built-in or custom).
  bool included = false;
  if (_last_custom_index >= 0) {
    included = _visual && _last_custom_index < int(_custom_patterns.size());
  } else {
    for (const auto& type : _program->visual_type()) {
      if (_visual && type.random_weight() && type.type() == _last_visual_selection) {
        included = true;
      }
    }
  }
  // Stickiness: having just finished a cycle of the visual we are already on, roughly
  // 1/2 the time keep it for another one at the reference cycle length of 2048 authoring
  // frames, tapering to never below 1024.
  //
  // Measured in AUTHORING frames, not raw ticks. `length` is a tick count at the
  // program's global_fps, and the old form (`random((2 * fps * length) / 2048) >= 120`)
  // compared it against a bare 120 that carried no meaning except that it happened to
  // equal the default global_fps -- so the heuristic only held at exactly 120 fps. At 60
  // the largest value the draw could produce was itself 120, the comparison could never
  // be true, and stickiness silently vanished: the visual changed on EVERY cycle. Scaling
  // the length back onto the authoring clock makes the odds depend on the cycle's
  // wall-clock duration alone, which is what "roughly half the time" was always about.
  //
  // Same odds as the old form at 120 fps: there stick = 2*120*length/2048 = 15*length/128
  // and P(keep) = 1 - 120/stick = 1 - 1024/length, which is what this computes directly.
  // (The old integer division made that exact only for lengths that are multiples of 128
  // -- which every shipped built-in is, so at the default nothing moves at all.)
  const uint32_t fps = std::max(1u, program().global_fps());
  const uint64_t authored = uint64_t(length) * kAuthoringFps / fps;
  if (included && authored > 1024 && random(uint32_t(authored)) >= 1024) {
    return;
  }

  // Weighted pick over the built-in visual types first, then the custom patterns.
  uint64_t r = random(total);
  uint64_t acc = 0;
  trance_pb::Program_VisualType t = trance_pb::Program_VisualType_NONE;
  int custom_index = -1;
  bool picked_builtin = false;
  for (const auto& type : _program->visual_type()) {
    acc += type.random_weight();
    if (r < acc) {
      t = type.type();
      picked_builtin = true;
      break;
    }
  }
  if (!picked_builtin) {
    for (std::size_t i = 0; i < _custom_patterns.size(); ++i) {
      acc += _custom_patterns[i].weight;
      if (r < acc) {
        custom_index = int(i);
        break;
      }
    }
  }

  // A custom pattern was selected: compile it (or just reset if unchanged).
  if (custom_index >= 0) {
    if (_visual && custom_index == _last_custom_index) {
      _visual->reset();
      return;
    }
    const auto& p = _custom_patterns[custom_index];
    _visual.reset(new CompiledVisual{*_visual_api, p.root, p.render_block});
    _last_custom_index = custom_index;
    _custom_visual_name = p.name;
    _last_visual_selection = trance_pb::Program_VisualType_NONE;
    return;
  }

  if (_visual && _last_custom_index < 0 && t == _last_visual_selection) {
    _visual->reset();
    return;
  }
  _last_custom_index = -1;
  _custom_visual_name.clear();
  // Every built-in VisualType is now a compiled V4 pattern; the enum
  // value still identifies it for the overlay. A type with no compiled source (e.g. NONE)
  // leaves the current visual in place.
  auto compiled = _builtin_compiled.find(t);
  if (compiled != _builtin_compiled.end()) {
    _visual.reset(
        new CompiledVisual{*_visual_api, compiled->second.root, compiled->second.render_block});
  }
  _last_visual_selection = t;
}

float Director::far_plane_distance() const
{
  return _system.draw_depth().draw_depth() * 256.f;
}

float Director::eye_offset() const
{
  auto offset = _renderer.eye_spacing_multiplier() * _system.eye_spacing().eye_spacing();
  return _render_state == ScreenRenderer::State::VR_LEFT
      ? -offset
      : _render_state == ScreenRenderer::State::VR_RIGHT ? offset : 0;
}

namespace
{
  // Label a built-in by its v3 name + blurb (the shared catalog) -- the same name
  // --visual accepts and the F2 Visuals section shows.
  std::string visual_type_name(uint32_t t)
  {
    for (const auto& visual : builtin_visuals()) {
      if (visual.type == t) {
        return std::string{visual.name} + " [" + visual.blurb + "]";
      }
    }
    return "(none)";
  }

  std::string bar(float frac, int width)
  {
    frac = frac < 0.f ? 0.f : frac > 1.f ? 1.f : frac;
    int fill = int(frac * width + 0.5f);
    std::string s = "[";
    for (int i = 0; i < width; ++i) {
      s += (i < fill ? '#' : '-');
    }
    s += "]";
    return s;
  }

  // The innermost active cycler carrying a phase label on the active path, i.e.
  // the "section" the viewer would name (e.g. SLOW / FAST / INTERLEAVE). We tag at
  // most one label per active path, so this is unambiguous; if two labelled
  // branches were ever active at once it would report the last one visited.
  // Returns null when no active node is labelled (e.g. SUPER_FAST, whose phases
  // live in its own logic, not the tree).
  const Cycler* active_phase(const Cycler* c)
  {
    if (!c || !c->active()) {
      return nullptr;
    }
    const Cycler* best = c->phase().empty() ? nullptr : c;
    for (const Cycler* kid : c->children()) {
      if (const Cycler* deeper = active_phase(kid)) {
        best = deeper;
      }
    }
    return best;
  }

  // Short tag for an image-bearing node's theme slot.
  const char* slot_str(ImageSlotHint hint)
  {
    switch (hint) {
    case ImageSlotHint::Primary:
      return "slot[1]";
    case ImageSlotHint::Alternate:
      return "slot[2]";
    case ImageSlotHint::Runtime:
      return "slot[~]";
    default:
      return "";
    }
  }

  int debug_theme_index(VisualRender::ThemeSlot slot)
  {
    switch (slot) {
    case VisualRender::ThemeSlot::Primary:
      return 1;
    case VisualRender::ThemeSlot::Alternate:
      return 2;
    default:
      return -1;
    }
  }

  const char* debug_theme_slot_name(int slot)
  {
    switch (slot) {
    case 0:
      return "unloaded ";
    case 1:
      return "primary  ";
    case 2:
      return "secondary";
    case 3:
      return "loading  ";
    default:
      return "unknown  ";
    }
  }

  const char* layer_slot_str(VisualRender::ThemeSlot slot)
  {
    switch (slot) {
    case VisualRender::ThemeSlot::Primary:
      return "pri";
    case VisualRender::ThemeSlot::Alternate:
      return "sec";
    default:
      return "--";
    }
  }

  // Image slots present anywhere in a subtree (regardless of active state).
  void collect_subtree_slots(const Cycler* c, bool& primary, bool& alternate, bool& runtime)
  {
    if (!c) {
      return;
    }
    switch (c->image_slot()) {
    case ImageSlotHint::Primary:
      primary = true;
      break;
    case ImageSlotHint::Alternate:
      alternate = true;
      break;
    case ImageSlotHint::Runtime:
      runtime = true;
      break;
    default:
      break;
    }
    for (const Cycler* kid : c->children()) {
      collect_subtree_slots(kid, primary, alternate, runtime);
    }
  }

  // For a collapsed labelled subtree (e.g. an inactive <FAST>) whose own node is not
  // an image lane, summarise which image slots live below it, so the collapsed line
  // still says "this section shows the alternate theme". Empty if no image lanes.
  std::string descendant_slot_summary(const Cycler* c)
  {
    bool primary = false;
    bool alternate = false;
    bool runtime = false;
    collect_subtree_slots(c, primary, alternate, runtime);
    if (!primary && !alternate && !runtime) {
      return "";
    }
    std::string s = " [img";
    if (primary) {
      s += " slot[1]";
    }
    if (alternate) {
      s += " slot[2]";
    }
    if (runtime) {
      s += " slot[~]";
    }
    s += "]";
    return s;
  }

  // "pos/len" with pos right-padded to len's digit width, so a node's column stays
  // put as its position grows (e.g. 999 -> 1000 won't shove the rest of the line).
  std::string frames(uint32_t pos, uint32_t len)
  {
    std::string ls = std::to_string(len);
    std::string ps = std::to_string(pos);
    std::string pad(ls.size() > ps.size() ? ls.size() - ps.size() : 0, ' ');
    return pad + ps + "/" + ls;
  }

  // Print one cycler's own line (type, frames, progress, section + image tags). When
  // `collapsed`, its subtree is omitted and it is marked as such; otherwise an active
  // node gets a trailing '*'.
  void append_node_line(std::ostringstream& out, const Cycler* c, int depth, bool collapsed,
                        const std::string& extra = "")
  {
    for (int i = 0; i < depth; ++i) {
      out << "  ";
    }
    // Bar from position/length, not progress(): progress() maps position 0 to the
    // last frame (frame() wraps), so a not-yet-started node would read nearly full.
    float frac = c->length() ? float(c->position()) / float(c->length()) : 0.f;
    out << (depth ? "+-" : "") << c->type_name() << " " << frames(c->position(), c->length())
        << " " << bar(frac, 8);
    if (!c->phase().empty()) {
      out << " <" << c->phase() << ">";
    }
    if (c->image_slot() != ImageSlotHint::None) {
      out << " [" << c->image_label() << " " << slot_str(c->image_slot()) << "]";
    }
    if (!extra.empty()) {
      out << extra;
    }
    if (collapsed) {
      out << " (collapsed)";
    } else if (c->active()) {
      out << " *";
    }
    out << "\n";
  }

  // Render the cycler tree, minimised: recurse only ACTIVE children (the live path),
  // and collapse inactive ones. Labelled / image-bearing inactive children get a
  // one-line summary so the skeleton stays visible; the rest are tallied. This keeps
  // a busy visual (e.g. ACCELERATE's 45 segments) down to the active segment plus a
  // count, instead of a wall of dead nodes.
  void append_cycler(std::ostringstream& out, const Cycler* c, int depth, int max_depth)
  {
    if (!c) {
      return;
    }
    append_node_line(out, c, depth, false);

    auto kids = c->children();
    if (depth >= max_depth) {
      if (!kids.empty()) {
        for (int i = 0; i <= depth; ++i) {
          out << "  ";
        }
        out << "+-(" << kids.size() << " subcycle(s)...)\n";
      }
      return;
    }

    std::size_t inactive_unlabelled = 0;
    std::size_t active_leaf_actions = 0;
    for (const Cycler* kid : kids) {
      bool annotated = !kid->phase().empty() || kid->image_slot() != ImageSlotHint::None;
      if (kid->active()) {
        // Collapse active, unannotated leaf actions (spiral/text/font/timers)
        // into a count: they are the "what is this?" noise, and the image/section
        // nodes carry the meaning. Recurse into everything else.
        if (kid->children().empty() && !annotated) {
          ++active_leaf_actions;
        } else {
          append_cycler(out, kid, depth + 1, max_depth);
        }
      } else if (annotated) {
        // Inactive but meaningful: one collapsed line. If it is a labelled section
        // (not itself an image lane), summarise the image slots it contains.
        std::string extra = kid->image_slot() == ImageSlotHint::None
            ? descendant_slot_summary(kid)
            : std::string{};
        append_node_line(out, kid, depth + 1, true, extra);
      } else {
        ++inactive_unlabelled;
      }
    }
    if (active_leaf_actions) {
      for (int i = 0; i <= depth; ++i) {
        out << "  ";
      }
      out << "+-(" << active_leaf_actions << " effect action(s))\n";
    }
    if (inactive_unlabelled) {
      for (int i = 0; i <= depth; ++i) {
        out << "  ";
      }
      out << "+-(" << inactive_unlabelled << " inactive)\n";
    }
  }
}

std::string Director::status_visual_name() const
{
  // Same logic as draw_debug_overlay()'s "visual :" line -- the status verb reuses what
  // the F1 overlay already knows.
  return _last_custom_index >= 0 ? _custom_visual_name : visual_type_name(_last_visual_selection);
}

bool Director::status_bed_active() const
{
  return !_program->entrainment().layer().empty();
}

uint32_t Director::current_builtin_type() const
{
  return _last_custom_index >= 0 ? 0 : _last_visual_selection;
}

const std::string& Director::current_custom_name() const
{
  static const std::string none;
  return _last_custom_index >= 0 ? _custom_visual_name : none;
}

void Director::draw_debug_overlay() const
{
  // Lazily load a monospace system font so the theme glyph rows line up. These
  // paths are Windows-specific, which matches the rest of the build.
  if (!_debug_font_loaded) {
    _debug_font_loaded = true;
    _debug_font_ok = _debug_font.openFromFile("C:/Windows/Fonts/consola.ttf") ||
        _debug_font.openFromFile("C:/Windows/Fonts/cour.ttf") ||
        _debug_font.openFromFile("C:/Windows/Fonts/arial.ttf");
  }
  if (!_debug_font_ok) {
    return;
  }

  std::ostringstream out;
  char buf[32];

  out << "== TRANCE DEBUG (F1 hide  M mute) ==\n";
  out << "visual : "
      << (_last_custom_index >= 0 ? _custom_visual_name + " [custom]"
                                  : visual_type_name(_last_visual_selection))
      << "\n";

  // NOW: the current section (deepest active labelled cycler) and its progress.
  // Visuals with no labelled section (e.g. SUPER_FAST) show "--".
  const Visual* visual = _visual.get();
  const Cycler* section = visual ? active_phase(visual->cycler()) : nullptr;
  out << "now    : section ";
  if (section) {
    float frac = section->length() ? float(section->position()) / float(section->length()) : 0.f;
    out << section->phase() << "  " << frames(section->position(), section->length()) << " "
        << bar(frac, 8);
  } else {
    out << "--";
  }
  out << "\n";

  auto snap = _themes.debug_snapshot();

  // Image layers composited this frame -- this is the on-screen overlay depth.
  const auto& layers = _visual_api->debug_layers();
  bool theme_on_screen[4] = {false, false, false, false};
  for (const auto& layer : layers) {
    const int slot = debug_theme_index(layer.slot);
    if (slot >= 0 && slot < 4 && layer.alpha > 0.001f) {
      theme_on_screen[slot] = true;
    }
  }

  // ThemeBank's four queue slots, vertically. '*' means at least one image layer from
  // that concrete slot was drawn this frame (alpha > 0), not merely that a cycler lane
  // could source it.
  // Images and animations are counted separately and BOTH are shown: stills are cached
  // (hence loaded/total), gifs are streamed on demand and have no such ratio. A theme
  // that is all gifs reads "0/0 img" and is fine -- printing only the image ratio made
  // that look like a theme with nothing in it.
  out << "-- THEMES (*=image drawn this frame) --\n";
  for (int i = 0; i < 4; ++i) {
    const auto& slot = snap.slots[std::size_t(i)];
    out << "  " << (theme_on_screen[i] ? "*" : " ") << debug_theme_slot_name(i) << " : '"
        << (slot.valid ? slot.name : "(empty)") << "'  " << slot.loaded << "/" << slot.total
        << " img  " << slot.failed << " failed  " << slot.animations << " anim"
        << (slot.valid && !slot.total && slot.animations ? "  (all-animation theme)" : "")
        << "\n";
  }

  out << "layers : " << layers.size() << " image(s) drawn  alpha=";
  for (const auto& layer : layers) {
    std::snprintf(buf, sizeof(buf), "%.2f", layer.alpha);
    out << buf << "[" << layer_slot_str(layer.slot) << "] ";
  }
  out << "\n";

  std::snprintf(buf, sizeof(buf), "%.3f", _visual_api->debug_spiral());
  out << "spiral : type " << _visual_api->debug_spiral_type() << "  width "
      << _visual_api->debug_spiral_width() << "  phase " << buf << "\n";

  // Entrainment bed: the binaural/isochronic layers synthesised under the
  // visuals. Sourced from the active program; mute state from the live Audio.
  const auto& entrainment = _program->entrainment();
  out << "-- ENTRAINMENT (binaural/isochronic bed) --\n";
  if (entrainment.layer().empty()) {
    out << "bed    : (none)\n";
  } else {
    float master_db = entrainment.master_db() != 0.f ? entrainment.master_db() : -28.f;
    std::snprintf(buf, sizeof(buf), "%.1f", master_db);
    out << "bed    : " << entrainment.layer().size() << " layer(s)   master " << buf << " dB"
        << (_audio.Muted() ? "   [MUTED]" : "") << "\n";
    int idx = 0;
    for (const auto& l : entrainment.layer()) {
      out << "  L" << idx++ << " : carrier ";
      std::snprintf(buf, sizeof(buf), "%.1f", l.center_hz());
      out << buf << " Hz";
      if (l.binaural_hz() != 0.f) {
        std::snprintf(buf, sizeof(buf), "%.2f", l.binaural_hz());
        out << "  binaural " << buf << " Hz";
      }
      if (l.pulse_hz() != 0.f) {
        std::snprintf(buf, sizeof(buf), "%.2f", l.pulse_hz());
        out << "  pulse " << buf << " Hz";
      } else {
        out << "  pulse cont.";
      }
      std::snprintf(buf, sizeof(buf), "%.1f", l.amplitude_db());
      out << "  " << buf << " dB\n";
    }
  }

  // Cycler tree LAST and its legend ABOVE it: the tree's height varies frame to
  // frame, so anything printed after it would jiggle vertically. Keeping the static
  // legend above and the tree at the very bottom holds every fixed row still.
  out << "-- CYCLER (pos/len=frames; Action=beat OneShot=once Parallel=LCM Sequence=sum\n";
  out << "   Repeat=loop Offset=delay; <..>=section [img slot N]=image lane 1/2/~=pri/alt/runtime;\n";
  out << "   *=active; effect/inactive nodes collapsed) --\n";
  append_cycler(out, visual ? visual->cycler() : nullptr, 0, 20);

  // Draw the HUD as flat 2D over the rendered frame. pushGLStates/popGLStates
  // isolate SFML's 2D drawing from the visual's raw OpenGL state.
  auto& window = _renderer.window();
  window.pushGLStates();

  sf::Text text{_debug_font};
  text.setCharacterSize(14);
  text.setFillColor(sf::Color(std::uint8_t(120), std::uint8_t(255), std::uint8_t(160)));
  text.setString(out.str());
  text.setPosition({14.f, 12.f});

  auto bounds = text.getLocalBounds();
  sf::RectangleShape backing(sf::Vector2f(bounds.position.x + bounds.size.x + 28.f,
                                          bounds.position.y + bounds.size.y + 24.f));
  backing.setPosition({6.f, 6.f});
  backing.setFillColor(
      sf::Color(std::uint8_t(0), std::uint8_t(0), std::uint8_t(0), std::uint8_t(175)));
  window.draw(backing);
  window.draw(text);

  window.popGLStates();
}
