#include <trance/theme_bank.h>
#include <common/session.h>
#include <common/util.h>
#include <algorithm>
#include <filesystem>
#include <iostream>

#pragma warning(push, 0)
#include <common/trance.pb.h>
#include <SFML/Graphics.hpp>
#include <SFML/OpenGL.hpp>
#pragma warning(pop)

namespace
{
  // Finds a usable system font so that text can still render when a theme
  // defines none. Checked once (function-local static) and then reused
  // lock-free; returns an absolute path, or empty if nothing was found.
  const std::string& find_system_font()
  {
    static const std::string result = [] {
#ifdef _WIN32
      static const char* names[] = {"arial.ttf", "segoeui.ttf", "calibri.ttf"};
      static const char* dirs[] = {"C:/Windows/Fonts"};
#else
      static const char* names[] = {"DejaVuSans.ttf", "LiberationSans-Regular.ttf", "Ubuntu-R.ttf",
                                    "FreeSans.ttf"};
      static const char* dirs[] = {"/usr/share/fonts", "/usr/share/fonts/truetype/dejavu",
                                   "/usr/share/fonts/truetype/liberation",
                                   "/usr/share/fonts/truetype/ubuntu",
                                   "/usr/share/fonts/truetype/freefont",
                                   "/usr/local/share/fonts"};
#endif
      for (const char* dir : dirs) {
        if (!std::filesystem::is_directory(dir)) {
          continue;
        }
        for (const char* name : names) {
          std::filesystem::path candidate = std::filesystem::path(dir) / name;
          if (std::filesystem::exists(candidate)) {
            std::cerr << "no font in theme; falling back to system font: " << candidate.string()
                      << std::endl;
            return candidate.string();
          }
        }
        // Also search one level of subdirectories (e.g. /usr/share/fonts/truetype/*).
        std::error_code ec;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(
                 dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
          if (!entry.is_regular_file()) {
            continue;
          }
          for (const char* name : names) {
            if (entry.path().filename() == name) {
              std::cerr << "no font in theme; falling back to system font: "
                        << entry.path().string() << std::endl;
              return entry.path().string();
            }
          }
        }
      }
      std::cerr << "no font in theme and no system font found; text will not render"
                << std::endl;
      return std::string{};
    }();
    return result;
  }

  // Weighted pick over `weights`, skipping any entry `eligible` marks false (an EMPTY
  // `eligible` means every entry is). Returns size_t(-1) when nothing is selectable.
  //
  // Shared by the draw path and the load path deliberately: the tier scheme only works if
  // residency is built with the same distribution selection samples with, and two
  // hand-rolled copies of this loop are exactly how the two drifted apart in the first
  // place.
  std::size_t weighted_tier(const std::vector<uint32_t>& weights,
                            const std::vector<char>& eligible)
  {
    uint64_t total = 0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
      if (eligible.empty() || eligible[i]) {
        total += weights[i];
      }
    }
    if (!total) {
      return static_cast<std::size_t>(-1);
    }
    auto r = static_cast<uint64_t>(random(static_cast<std::size_t>(total)));
    uint64_t running = 0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
      if (!eligible.empty() && !eligible[i]) {
        continue;
      }
      running += weights[i];
      if (r < running) {
        return i;
      }
    }
    return static_cast<std::size_t>(-1);
  }

  // Picks a source by weight, then a member of it evenly. Sources with nothing `eligible`
  // are skipped. A member of `avoid` (the text shown last) is only repeated when its
  // source has nothing else.
  template <typename Tiers, typename Eligible>
  std::size_t pick_media_tier(const Tiers& tiers, const Eligible& eligible,
                              const std::vector<std::size_t>* avoid = nullptr)
  {
    std::vector<uint32_t> weights;
    std::vector<char> usable;
    for (const auto& tier : tiers) {
      weights.push_back(tier.weight);
      usable.push_back(std::any_of(tier.members.begin(), tier.members.end(), eligible));
    }
    const auto chosen = weighted_tier(weights, usable);
    if (chosen == static_cast<std::size_t>(-1)) {
      return chosen;
    }
    std::vector<std::size_t> pool;
    std::vector<std::size_t> fresh;
    for (auto member : tiers[chosen].members) {
      if (!eligible(member)) {
        continue;
      }
      pool.push_back(member);
      if (avoid && std::find(avoid->begin(), avoid->end(), member) == avoid->end()) {
        fresh.push_back(member);
      }
    }
    const auto& from = fresh.empty() ? pool : fresh;
    return from[random(from.size())];
  }
}

ThemeBank::ThemeBank(const std::string& root_path, const trance_pb::Session& session,
                     const trance_pb::System& system, const trance_pb::Program& program,
                     const std::map<std::string, std::vector<std::pair<std::string, uint32_t>>>&
                         theme_tiers,
                     const std::map<std::string, std::vector<std::pair<std::string, uint32_t>>>&
                         text_tiers,
                     const std::map<std::string, std::vector<std::pair<std::string, uint32_t>>>&
                         animation_tiers,
                     const std::map<std::string, std::vector<std::pair<std::string, uint32_t>>>&
                         audio_tiers,
                     const ThemeLoadOptions& options)
: _root_path{root_path}
, _image_cache_size{system.image_cache_size()}
, _swaps_to_match_theme{0}
, _updates{0}
, _cooldown{switch_cooldown}
{
  // Decide how large a still can be drawn. The perspective zoom magnifies an image by less
  // than 1 / (1 - zoom * intensity), and authored zooms run from 0 to 1, so twice the
  // display at the default intensity and no limit at full intensity. Taken over every
  // program since the cache outlives a program change.
  float intensity = program.zoom_intensity();
  for (const auto& pair : session.program_map()) {
    intensity = std::max(intensity, pair.second.zoom_intensity());
  }
  if (intensity < 1.f) {
    const float zoom = 1.f / (1.f - std::max(0.f, intensity));
    _image_size_limit = {zoom * options.display_width, zoom * options.display_height};
  }

  // Find all images in all themes and set up data for each.
  std::unordered_set<std::string> all_image_paths;
  std::unordered_set<std::string> all_animation_paths;
  for (const auto& pair : session.theme_map()) {
    const auto& theme = pair.second;
    all_image_paths.insert(theme.image_path().begin(), theme.image_path().end());
    all_animation_paths.insert(theme.animation_path().begin(), theme.animation_path().end());
  }
  for (const auto& path : all_image_paths) {
    _all_images.push_back({path, 0, {}});
  }
  // path -> index, built once. The tier construction below needs this lookup per image
  // OCCURRENCE across every theme's resolved pool; doing it by linear scan of _all_images
  // is quadratic and lands in the hundreds of millions of string compares on a real
  // corpus (18k images, themes whose pools repeat their ancestors' paths).
  std::unordered_map<std::string, std::size_t> image_index;
  image_index.reserve(_all_images.size());
  for (std::size_t i = 0; i < _all_images.size(); ++i) {
    image_index[_all_images[i].path] = i;
  }
  _all_animations.insert(_all_animations.begin(), all_animation_paths.begin(),
                         all_animation_paths.end());
  _animation_dead.assign(_all_animations.size(), false);
  std::unordered_map<std::string, std::size_t> animation_index;
  for (std::size_t i = 0; i < _all_animations.size(); ++i) {
    animation_index[_all_animations[i]] = i;
  }

  // Set up data for each theme.
  for (const auto& pair : session.theme_map()) {
    // Index lookup.
    _theme_map[pair.first] = _themes.size();
    const auto& theme = pair.second;

    std::unordered_set<std::string> images{theme.image_path().begin(), theme.image_path().end()};
    std::unordered_set<std::string> animations{theme.animation_path().begin(),
                                               theme.animation_path().end()};
    _themes.emplace_back(new ThemeInfo{images.size(),
                                       false,
                                       {},
                                       0,
                                       {},
                                       {_all_images.size()},
                                       {_all_images.size()},
                                       {_all_animations.size()},
                                       {theme.font_path().begin(), theme.font_path().end()},
                                       {theme.audio_path().begin(), theme.audio_path().end()},
                                       {theme.text_line().begin(), theme.text_line().end()},
                                       {},
                                       {static_cast<std::size_t>(theme.text_line().size())}});
    ThemeInfo& theme_info = *_themes.back();
    theme_info.name = pair.first;
    theme_info.available_size = images.size();
    // Fonts and audio alone put nothing on screen, so they don't count. See set_program:
    // a theme that can't draw is kept out of the rotation entirely.
    theme_info.drawable =
        !images.empty() || !animations.empty() || !theme_info.text_lines.empty();
    // Disable images not in this theme in both shufflers so that they can
    // never be chosen.
    for (std::size_t i = 0; i < _all_images.size(); ++i) {
      if (images.count(_all_images[i].path)) {
        _themes.back()->load_shuffler.modify(i, last_image_count);
        _themes.back()->image_shuffler.modify(i, last_image_count);
        theme_info.image_members.insert(i);
      }
    }

    // Split the pool into tier shufflers. The tier spans describe image_path POSITIONS,
    // which is why this walks the repeated field rather than the deduped `images` set --
    // the set has neither order nor multiplicity. Only built when a theme actually has
    // more than one tier; a single-tier theme is exactly image_shuffler and gets nothing.
    auto tiers_it = theme_tiers.find(pair.first);
    if (tiers_it != theme_tiers.end() && tiers_it->second.size() > 1) {
      // Path -> index in _all_images, so each tier's members can be enabled by index.
      std::size_t offset = 0;
      for (const auto& tier : tiers_it->second) {
        Shuffler tier_shuffler{_all_images.size()};
        // Same membership, second copy: one shuffler tracks what is RESIDENT (the draw
        // side), the other what is still worth LOADING. They move in opposite directions
        // on the same event, so they cannot be one structure.
        Shuffler tier_load_shuffler{_all_images.size()};
        std::unordered_set<std::size_t> members;
        for (uint32_t n = 0; n < tier.second && offset < static_cast<std::size_t>(
                                                     theme.image_path_size());
             ++n, ++offset) {
          auto index_it = image_index.find(theme.image_path(static_cast<int>(offset)));
          if (index_it == image_index.end()) {
            continue;
          }
          // insert(), not unconditional modify(): the same path listed twice inside one
          // tier would otherwise be bumped to a higher priority than its peers and, since
          // next() draws from the top level only, monopolize that tier until recency
          // pulled it back down.
          if (members.insert(index_it->second).second) {
            tier_shuffler.modify(index_it->second, last_image_count);
            tier_load_shuffler.modify(index_it->second, last_image_count);
          }
        }
        // An empty tier (a parent folder with no images of its own) would otherwise be
        // selectable and hand back nothing.
        if (!members.empty()) {
          theme_info.tier_shufflers.push_back(std::move(tier_shuffler));
          theme_info.tier_load_shufflers.push_back(std::move(tier_load_shuffler));
          theme_info.tier_sources.push_back(tier.first);
          theme_info.tier_weights.push_back(1);
          theme_info.tier_loaded_count.push_back(0);
          theme_info.tier_failed_count.push_back(0);
          theme_info.tier_members.push_back(std::move(members));
        }
      }
      // One surviving tier is not a hierarchy -- drop back to the flat shuffle.
      if (theme_info.tier_shufflers.size() < 2) {
        theme_info.tier_shufflers.clear();
        theme_info.tier_load_shufflers.clear();
        theme_info.tier_sources.clear();
        theme_info.tier_weights.clear();
        theme_info.tier_loaded_count.clear();
        theme_info.tier_failed_count.clear();
        theme_info.tier_members.clear();
      }
    }
    for (std::size_t i = 0; i < _all_animations.size(); ++i) {
      if (animations.count(_all_animations[i])) {
        _themes.back()->animation_shuffler.modify(i, 1);
        theme_info.animation_members.insert(i);
      }
    }
    auto build_media_tiers = [&](const auto& definitions, const auto& pool, auto& output,
                                 const auto& index_of) {
      const auto found = definitions.find(pair.first);
      if (found == definitions.end()) {
        return;
      }
      int offset = 0;
      for (const auto& definition : found->second) {
        ThemeInfo::MediaTier tier{definition.first, 1, {}};
        std::unordered_set<std::string> seen;
        for (uint32_t n = 0; n < definition.second && offset < pool.size(); ++n, ++offset) {
          if (seen.insert(pool.Get(offset)).second) {
            tier.members.push_back(index_of(offset));
          }
        }
        if (!tier.members.empty()) {
          output.push_back(std::move(tier));
        }
      }
      if (output.size() < 2) {
        output.clear();
      }
    };
    auto same_index = [](int offset) { return static_cast<std::size_t>(offset); };
    build_media_tiers(text_tiers, theme.text_line(), theme_info.text_tiers, same_index);
    build_media_tiers(audio_tiers, theme.audio_path(), theme_info.audio_tiers, same_index);
    build_media_tiers(animation_tiers, theme.animation_path(), theme_info.animation_tiers,
                      [&](int offset) { return animation_index.at(theme.animation_path(offset)); });
    for (std::size_t i = 0; i < _themes.back()->text_lines.size(); ++i) {
      _themes.back()->text_lookup[_themes.back()->text_lines[i]].push_back(i);
    }
  }

  // Set the initially-enabled themes.
  for (std::size_t i = 0; i < _active_themes.size(); ++i) {
    _active_themes[i] = nullptr;
  }
  set_program(program);
  // Choose the initial active themes and load them up. set_program runs before
  // any slot is filled, so it must not schedule corrective swaps against nulls.
  // The second apply, after the fill, is the one that may.
  for (std::size_t i = 0; i < _active_themes.size(); ++i) {
    if (!rotation_has_candidate()) {
      install_empty_fallback();
      break;
    }
    advance_theme();
    // The last theme is only being preloaded, so a limited start leaves it to the loader.
    if (i && (i + 1 < _active_themes.size() || !options.initial_images)) {
      auto& theme = *_active_themes.back().load();
      while (!all_loaded() &&
             (!options.initial_images || theme.loaded_size < options.initial_images)) {
        do_reconcile(theme);
      }
    }
  }
  apply_theme_selection();

  _streamer.reset(new AsyncStreamer{[this] { return do_load_animation(false); },
                                    system.animation_buffer_size()});
  _alt_streamer.reset(new AsyncStreamer{[this] { return do_load_animation(true); },
                                        system.animation_buffer_size()});
}

const std::string& ThemeBank::get_root_path() const
{
  return _root_path;
}

ThemeBank::DebugSnapshot ThemeBank::debug_snapshot() const
{
  // Thread-safety: the per-slot reads below are safe against the async loader
  // thread (active-theme pointers and loaded_size are atomic; name/size are
  // immutable after construction). The enabled-weights/pinned fields are NOT
  // atomic and are only safe because they are mutated solely on the main/render
  // thread (set_program/change_themes) -- the same thread that calls this. Do
  // not call debug_snapshot() from another thread without guarding those.
  DebugSnapshot snapshot;
  for (std::size_t i = 0; i < _active_themes.size(); ++i) {
    const auto* theme = _active_themes[i].load();
    auto& slot = snapshot.slots[i];
    slot.valid = theme != nullptr;
    if (theme) {
      slot.name = theme->name;
      slot.loaded = uint32_t(theme->loaded_size.load());
      slot.total = uint32_t(theme->size);
      slot.animations = uint32_t(theme->animation_members.size());
      slot.failed = uint32_t(theme->size - theme->available_size.load());
    } else {
      slot.loaded = 0;
      slot.total = 0;
      slot.animations = 0;
      slot.failed = 0;
    }
  }
  for (const auto& pair : _enabled_theme_weights) {
    snapshot.enabled_weights.emplace_back(pair.first, pair.second);
  }
  for (std::size_t i = 0; i < _pinned_themes.size(); ++i) {
    if (i) {
      snapshot.pinned += ",";
    }
    snapshot.pinned += _pinned_themes[i];
  }
  snapshot.image_cache_size = _image_cache_size;
  snapshot.swaps_to_match = _swaps_to_match_theme;
  return snapshot;
}

void ThemeBank::set_program(const trance_pb::Program& program)
{
  _program = &program;
  _global_fps = program.global_fps();
  const auto mode = program.theme_rotation_mode();
  set_rotation(mode == trance_pb::Program_ThemeRotationMode_OFF ? ThemeRotationClock::Mode::Off
                   : mode == trance_pb::Program_ThemeRotationMode_CHANCE
                   ? ThemeRotationClock::Mode::Chance
                   : ThemeRotationClock::Mode::Timed,
               program.theme_rotation_seconds(), program.theme_rotation_chance());
  apply_theme_selection();
}

void ThemeBank::set_rotation(ThemeRotationClock::Mode mode, uint32_t seconds, uint32_t percent)
{
  _rotation.configure(mode, seconds, percent);
}

void ThemeBank::rotation_section_changed()
{
  if (_rotation.mode == ThemeRotationClock::Mode::Chance) {
    _rotation.section_changed(random(kMaxThemeRotationChance));
  }
}

void ThemeBank::advance_rotation_ms(uint64_t ms)
{
  _rotation.advance_ms(ms);
}

bool ThemeBank::rotation_due() const
{
  return _rotation.due();
}

void ThemeBank::acknowledge_rotation()
{
  _rotation.acknowledge();
  const auto line = _rotation.take_log(true);
  if (!line.empty()) {
    std::cerr << line << std::flush;
  }
}

void ThemeBank::note_rotation(ThemeRotationClock::Last blocked)
{
  _rotation.note(blocked);
  const auto line = _rotation.take_log(false);
  if (!line.empty()) {
    std::cerr << line << std::flush;
  }
}

void ThemeBank::note_rotation_waiting()
{
  note_rotation(ThemeRotationClock::Last::WaitingOnCache);
}

void ThemeBank::note_rotation_empty()
{
  note_rotation(ThemeRotationClock::Last::EmptyPool);
}

uint64_t ThemeBank::rotation_remaining_ms() const
{
  return _rotation.remaining_ms();
}

std::string ThemeBank::rotation_status() const
{
  return _rotation.status();
}

void ThemeBank::request_advance()
{
  _advance_requested = true;
}

bool ThemeBank::advance_requested() const
{
  return _advance_requested;
}

void ThemeBank::clear_advance_request()
{
  _advance_requested = false;
}

bool ThemeBank::rotation_has_candidate() const
{
  if (!_pinned_themes.empty()) {
    return true;
  }
  for (const auto& pair : _enabled_theme_weights) {
    if (pair.second) {
      return true;
    }
  }
  return false;
}

void ThemeBank::apply_theme_selection()
{
  const trance_pb::Program& program = *_program;
  _enabled_theme_weights.clear();
  _pinned_themes.clear();
  for (auto& theme : _themes) {
    theme->enabled = false;
  }
  for (const auto& theme : program.enabled_theme()) {
    // A row can name a theme that isn't in theme_map at all (a hand-edited session, or a
    // folder that went missing and left its enabled_theme row behind -- discovery keeps
    // those on purpose), and a theme that IS there can have nothing to draw: a directory
    // that turned out to be a pure container expands to an empty theme, as does one whose
    // drive is not mounted. Honouring the weight anyway hands that share of the rotation
    // to a husk that renders black, and the tier scheme makes the empty case ordinary
    // rather than exotic. Skipped at RUNTIME only -- the session keeps the row, so the
    // theme comes straight back the moment its content does.
    auto index_it = _theme_map.find(theme.theme_name());
    if (index_it == _theme_map.end() || !_themes[index_it->second]->drawable) {
      continue;
    }
    if (theme.random_weight()) {
      _enabled_theme_weights[theme.theme_name()] = theme.random_weight();
    }
    if (theme.pinned()) {
      _pinned_themes.push_back(theme.theme_name());
    }
    if (theme.random_weight() || theme.pinned()) {
      _themes[index_it->second]->enabled = true;
    }
  }
  // Refresh every tier's weight from the program's rotation weights. Deliberately the
  // SAME number the theme-rotation lottery uses: "how much do I want to see this" is one
  // idea, and a second per-theme knob would be one more slider on an already-crowded row
  // for a distinction nobody has needed yet. A tier whose source theme carries no weight
  // here (or is not enabled at all) falls back to 1 rather than 0 -- an inherited tier
  // going silent just because the parent is switched OFF as a live theme would be a
  // surprise, since inheriting it is a separate, explicit choice.
  for (auto& theme : _themes) {
    std::lock_guard<std::mutex> lock{theme->load_mutex};
    for (std::size_t i = 0; i < theme->tier_sources.size(); ++i) {
      auto weight_it = _enabled_theme_weights.find(theme->tier_sources[i]);
      theme->tier_weights[i] = weight_it != _enabled_theme_weights.end() && weight_it->second
          ? weight_it->second
          : 1;
    }
    for (auto* tiers : {&theme->text_tiers, &theme->animation_tiers, &theme->audio_tiers}) {
      for (auto& tier : *tiers) {
        auto weight_it = _enabled_theme_weights.find(tier.source);
        tier.weight = weight_it != _enabled_theme_weights.end() && weight_it->second
            ? weight_it->second
            : 1;
      }
    }
  }
  // Runtime overlay (`theme pin`, #59) applied LAST, on top of everything the program
  // said, and deliberately AFTER the tier refresh above: tier weights are about how an
  // inherited pool splits internally, which a solo has no opinion about, so they keep
  // reading the session's own numbers. The overlay replaces the program's solo set and
  // rotation weights; it does not write the proto.
  //
  //   one runtime name -> that theme on both lanes (weights are cleared).
  //   one saved pin    -> that theme stays; the other occupant is a positive weight.
  //   two names        -> those two ARE the live pair; they alternate.
  //   three+           -> the two live slots lottery among the set.
  if (!_runtime_theme_pin.empty()) {
    _enabled_theme_weights.clear();
    for (auto& theme : _themes) {
      theme->enabled = false;
    }
    _pinned_themes = _runtime_theme_pin;
    for (const auto& name : _runtime_theme_pin) {
      _themes[_theme_map[name]]->enabled = true;
    }
  }
  // A saved pin list can name the same theme twice. Policy is by distinct names.
  // Runtime pins are already unique.
  {
    std::vector<std::string> unique;
    unique.reserve(_pinned_themes.size());
    for (const auto& name : _pinned_themes) {
      if (std::find(unique.begin(), unique.end(), name) == unique.end()) {
        unique.push_back(name);
      }
    }
    _pinned_themes = std::move(unique);
  }
  recompute_theme_swaps();
}

bool ThemeBank::queue_occupants_ready() const
{
  for (uint32_t i = 1; i <= 3 && i < _active_themes.size(); ++i) {
    if (!_active_themes[i].load()) {
      return false;
    }
  }
  return true;
}

void ThemeBank::install_empty_fallback()
{
  std::lock_guard<std::recursive_mutex> queue{_active_queue_mutex};
  if (!_empty_fallback) {
    _empty_fallback.reset(new ThemeInfo{0, false, {}, 0, {}, {0}, {0}, {0}, {}, {}, {}, {}, {0}});
    _empty_fallback->drawable = false;
  }
  for (auto& slot : _active_themes) {
    if (!slot.load()) {
      slot.store(_empty_fallback.get());
    }
  }
}

void ThemeBank::recompute_theme_swaps()
{
  // Assign, do not accumulate. Once both adjacent pairs match the policy the
  // corrective work is over, including work left by an older program.
  if (!queue_occupants_ready() || !rotation_has_candidate()) {
    _swaps_to_match_theme = 0;
    return;
  }

  const bool runtime = !_runtime_theme_pin.empty();
  const auto* s1 = _active_themes[1].load();
  const auto* s2 = _active_themes[2].load();
  const auto* s3 = _active_themes[3].load();

  auto positive = [&](const ThemeInfo* theme) {
    if (!theme) {
      return false;
    }
    auto it = _enabled_theme_weights.find(theme->name);
    return it != _enabled_theme_weights.end() && it->second > 0;
  };
  auto pinned = [&](const ThemeInfo* theme) {
    return theme && std::find(_pinned_themes.begin(), _pinned_themes.end(), theme->name) !=
                        _pinned_themes.end();
  };
  auto positive_count = [&] {
    uint32_t count = 0;
    for (const auto& pair : _enabled_theme_weights) {
      if (pair.second) {
        ++count;
      }
    }
    return count;
  };

  bool pair12 = false;
  bool pair23 = false;
  if (_pinned_themes.empty()) {
    const uint32_t themes = positive_count();
    auto ok = [&](const ThemeInfo* a, const ThemeInfo* b) {
      if (!positive(a) || !positive(b)) {
        return false;
      }
      return themes < 2 || a->name != b->name;
    };
    pair12 = ok(s1, s2);
    pair23 = ok(s2, s3);
  } else if (_pinned_themes.size() == 1 && runtime) {
    const auto& pin = _pinned_themes.front();
    auto is_pin = [&](const ThemeInfo* theme) { return theme && theme->name == pin; };
    pair12 = is_pin(s1) && is_pin(s2);
    pair23 = is_pin(s2) && is_pin(s3);
  } else if (_pinned_themes.size() == 1) {
    const auto& pin = _pinned_themes.front();
    bool partner = false;
    for (const auto& pair : _enabled_theme_weights) {
      if (pair.second && pair.first != pin) {
        partner = true;
      }
    }
    auto ok = [&](const ThemeInfo* a, const ThemeInfo* b) {
      if (!a || !b) {
        return false;
      }
      const bool a_pin = a->name == pin;
      const bool b_pin = b->name == pin;
      if (!partner) {
        return a_pin && b_pin;
      }
      const bool a_ok = a_pin || positive(a);
      const bool b_ok = b_pin || positive(b);
      return a_ok && b_ok && (a_pin != b_pin);
    };
    pair12 = ok(s1, s2);
    pair23 = ok(s2, s3);
  } else {
    auto ok = [&](const ThemeInfo* a, const ThemeInfo* b) {
      return a && b && a->name != b->name && pinned(a) && pinned(b);
    };
    pair12 = ok(s1, s2);
    pair23 = ok(s2, s3);
  }

  if (pair12 && pair23) {
    _swaps_to_match_theme = 0;
  } else if (pair12) {
    _swaps_to_match_theme = 2;
  } else {
    _swaps_to_match_theme = 3;
  }
}

std::vector<ThemeBank::ThemeListing> ThemeBank::list_themes() const
{
  std::vector<ThemeListing> out;
  out.reserve(_themes.size());
  const auto* primary = _active_themes[1].load();
  const auto* alternate = _active_themes[2].load();
  for (const auto& theme : _themes) {
    ThemeListing listing;
    listing.name = theme->name;
    // Configured program weight, not the effective map. A runtime pin clears that
    // map, and `themes` would otherwise report every weight as 0.
    listing.weight = 0;
    if (_program) {
      for (const auto& row : _program->enabled_theme()) {
        if (row.theme_name() == theme->name) {
          listing.weight = row.random_weight();
          break;
        }
      }
    }
    listing.live = theme.get() == primary || theme.get() == alternate;
    listing.pinned = std::find(_pinned_themes.begin(), _pinned_themes.end(), theme->name) !=
                     _pinned_themes.end();
    listing.drawable = theme->drawable;
    out.push_back(std::move(listing));
  }
  std::sort(out.begin(), out.end(),
            [](const ThemeListing& a, const ThemeListing& b) { return a.name < b.name; });
  return out;
}

std::string ThemeBank::set_runtime_theme_pin(const std::vector<std::string>& names)
{
  // Validate EVERYTHING before touching the selection state: a half-applied pin (first name
  // good, second unknown) would leave the rotation in a shape nobody asked for.
  if (names.empty()) {
    return "no theme named";
  }
  std::vector<std::string> unique;
  unique.reserve(names.size());
  for (const auto& name : names) {
    auto it = _theme_map.find(name);
    if (it == _theme_map.end()) {
      return "no theme named '" + name + "' (send `themes` for the list)";
    }
    if (!_themes[it->second]->drawable) {
      return "theme '" + name + "' has nothing to draw (empty folder, or its media is missing)";
    }
    if (std::find(unique.begin(), unique.end(), name) == unique.end()) {
      unique.push_back(name);
    }
  }
  _runtime_theme_pin = std::move(unique);
  apply_theme_selection();
  return {};
}

std::string ThemeBank::toggle_runtime_theme_pin(const std::string& name)
{
  auto it = std::find(_runtime_theme_pin.begin(), _runtime_theme_pin.end(), name);
  if (it != _runtime_theme_pin.end()) {
    _runtime_theme_pin.erase(it);
    apply_theme_selection();
    return {};
  }
  auto next = _runtime_theme_pin;
  next.push_back(name);
  return set_runtime_theme_pin(next);
}

void ThemeBank::clear_runtime_theme_pin()
{
  _runtime_theme_pin.clear();
  apply_theme_selection();
}

const std::vector<std::string>& ThemeBank::runtime_theme_pin() const
{
  return _runtime_theme_pin;
}

void ThemeBank::set_pinned_text(std::vector<std::string> words)
{
  _pinned_text = std::move(words);
  _pinned_text_index = 0;
  _pinned_text_started = false;
}

const std::vector<std::string>& ThemeBank::pinned_text() const
{
  return _pinned_text;
}

void ThemeBank::advance_frames()
{
  _streamer->advance_frame(_global_fps, _change_animation, _active_themes[1].load());
  _alt_streamer->advance_frame(_global_fps, _alt_change_animation, _active_themes[2].load());
  _change_animation = _alt_change_animation = false;

  // See begin_loader_uploads(). The size check rules out an unrelated texture that has the
  // same name in this context.
  if (const auto probe = _upload_probe.exchange(0)) {
    GLint width = 0;
    glBindTexture(GL_TEXTURE_2D, probe);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (width == upload_probe_width) {
      glDeleteTextures(1, &probe);
      _loader_uploads = true;
    }
  }
}

void ThemeBank::begin_loader_uploads()
{
  static const std::vector<uint8_t> pixels(upload_probe_width * 4);
  GLuint probe = 0;
  glGenTextures(1, &probe);
  if (!probe) {
    return;
  }
  glBindTexture(GL_TEXTURE_2D, probe);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, upload_probe_width, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE,
               pixels.data());
  glBindTexture(GL_TEXTURE_2D, 0);
  glFinish();
  _upload_probe = probe;
}

Image ThemeBank::get_image(bool alternate, bool* from_current_theme)
{
  if (from_current_theme) {
    *from_current_theme = false;
  }
  auto& last_good = _last_good_image[alternate ? 1 : 0];
  // Stills first -- this is the `image` draw -- but a theme made entirely of gifs has
  // none, and get_still_image says so by returning nothing rather than by reaching for
  // another theme's content.
  Image image = get_still_image(alternate);
  if (image) {
    if (from_current_theme) {
      *from_current_theme = true;
    }
    last_good = image;
    return image;
  }
  // No still: the theme is pure animation, or nothing of its own is resident yet. The
  // animation lane answers both, and it is the ONLY thing an animation-only theme can
  // ever draw, so it is not a degraded path for those -- it is the path.
  Image frame = get_animation_frame(alternate);
  if (frame) {
    if (from_current_theme) {
      *from_current_theme = true;
    }
    last_good = frame;
    // An `image` pull is a request for a NEW piece of content, and on a stills theme it
    // gets one (the shuffle). Served from the animation lane instead, it used to get
    // whatever animation was already playing -- every cut of a visual showed the same
    // gif, which is exactly "the same image many times in a row" on an animation-only
    // theme. Requesting the next animation here gives cuts the same variety stills have;
    // the switch still waits for the current animation to finish a pass (_reached_end)
    // and for the next one to be buffered, so it cannot thrash at fast cut rates.
    change_animation(alternate);
    return frame;
  }
  // Nothing available at all this instant (a theme mid-swap, or one whose every file
  // failed to load). Repeat the lane's last good frame rather than handing back an empty
  // image that draws black.
  return last_good;
}

Image ThemeBank::get_animation(bool alternate)
{
  auto& theme = *_active_themes[alternate ? 2 : 1].load();
  auto& last_good = _last_good_image[alternate ? 1 : 0];
  auto& fallback = _anim_fallback[alternate ? 1 : 0];
  Image frame = get_animation_frame(alternate);
  if (frame) {
    // A real animation is flowing, so any substitute's selection lifetime is over: the
    // next dry spell re-picks a current still rather than resurrecting one that may
    // have been hidden behind the gif for minutes.
    fallback = {};
    last_good = frame;
    return frame;
  }
  // The mirror of get_image's fallback, and the one whose absence was drawing black
  // screens: MOST themes are a folder of stills with no gif in them at all, so an `anim`
  // draw op landing on one has nothing to show. It used to have something only because
  // the animation shuffler silently widened to every other theme's gifs (see
  // do_load_animation) -- that was the cross-theme leak, and taking it away without
  // putting this here turned the leak into a black frame. A still from the right theme
  // is the honest answer to "animate this theme" when the theme does not animate.
  //
  // LATCHED, not re-rolled: the draw side reads the animation lane every frame, and a
  // fresh shuffle per read strobed a new random still on every frame of an anim cut
  // (and burned a recency slot each time). One substitute holds -- the way a real
  // animation holds between change requests -- until change_animation asks for the next
  // one or the lane's occupancy changes (generation mismatch, checked at read time so
  // no clearing is owed anywhere else).
  if (theme.size) {
    if (!fallback.image || fallback.generation != _lane_generation[alternate ? 1 : 0]) {
      Image image = get_still_image(alternate);
      if (image) {
        fallback = {image, _lane_generation[alternate ? 1 : 0]};
      } else {
        // A miss with stills present: nothing resident yet, or a stale-generation latch
        // whose new theme cannot pick this instant. Wrong-theme content must not
        // masquerade as the current substitute -- fall to last_good below, which is
        // ALLOWED to be stale, and retry the current theme next read.
        fallback = {};
      }
    }
    if (fallback.image) {
      last_good = fallback.image;
      return fallback.image;
    }
  }
  return last_good;
}

Image ThemeBank::get_current_theme_image(bool alternate)
{
  // Deliberately NOT routed through get_image: the whole point is to skip the
  // last-good fallback so the caller can tell "the new theme gave me this" from "the old
  // theme's frame is all there is". A valid result is recorded as last good like any
  // other successful pick, so the never-black backstop stays current.
  Image image = get_still_image(alternate);
  if (!image) {
    image = get_animation_frame(alternate);
  }
  if (image) {
    _last_good_image[alternate ? 1 : 0] = image;
  }
  return image;
}

uint32_t ThemeBank::lane_generation(bool alternate) const
{
  return _lane_generation[alternate ? 1 : 0];
}

bool ThemeBank::lane_is_animation_only(bool alternate) const
{
  // ThemeInfo::size is the image count and is const after construction, so this is safe
  // to read from the render thread against the async loader.
  const auto* theme = _active_themes[alternate ? 2 : 1].load();
  return theme && !theme->size;
}

Image ThemeBank::get_animation_frame(bool alternate)
{
  // Passing the lane's live theme is what makes this honest: a streamer loaded for a
  // theme that no longer occupies the lane serves nothing, rather than the outgoing
  // theme's animation. get_current_theme_image's contract depends on this.
  return (alternate ? _alt_streamer : _streamer)
      ->get_frame(_active_themes[alternate ? 2 : 1].load(),
                  [&](const Image& image) { do_video_upload(image); });
}

Image ThemeBank::get_still_image(bool alternate)
{
  auto& theme = *_active_themes[alternate ? 2 : 1].load();
  if (!theme.size) {
    return {};
  }
  std::size_t index;
  Image image;
  {
    std::lock_guard<std::mutex> lock{theme.load_mutex};
    // Tiered pool: pick the SOURCE by rotation weight first, then an image within it.
    // Without this the union is sampled by raw file count, so the mix is decided by how
    // many files each folder happens to hold instead of by the weights -- with two
    // equal-sized folders weighted 4:1 you get 50/50, and a small folder inheriting a
    // large one is drowned entirely.
    //
    // Falls through to the flat shuffle when the theme has no tiers, when every tier
    // weight is zero, and when the chosen tier has nothing RESIDENT (rather than returning
    // nothing at all).
    index = static_cast<std::size_t>(-1);
    if (!theme.tier_shufflers.empty()) {
      static const std::vector<char> all_eligible;
      auto tier = weighted_tier(theme.tier_weights, all_eligible);
      if (tier != static_cast<std::size_t>(-1)) {
        index = theme.tier_shufflers[tier].next();
      }
    }
    // The miss case is the important half. A tier whose members are all unloaded hands
    // back a perfectly valid index, so testing for -1 alone never fired: every miss became
    // a repeated frame AND skipped the _last_images bookkeeping below, which left the same
    // tier free to miss again on the very next call.
    // The `!image_members.count` half is the same shuffler fall-through do_load_animation
    // guards against: with every member decreased to 0 by the recency bookkeeping
    // (reachable for a theme small enough that its whole pool fits in the last-8 window),
    // next() starts drawing from the entire _all_images range. The other live theme's
    // images ARE resident, so the residency test alone would pass a foreign one through.
    // Rarer than the animation case only because it needs the fall-through AND the
    // stranger to be loaded.
    if (index >= _all_images.size() || !_all_images[index].image ||
        !theme.image_members.count(index)) {
      index = theme.image_shuffler.next();
    }
    // The flat shuffle can fall through the same way; there is nothing left to fall back
    // to, so reject rather than draw another theme's image (last_good repeats below).
    if (!theme.image_members.count(index)) {
      index = static_cast<std::size_t>(-1);
    }
    // Recency can lower the last healthy resident below unloaded candidates, especially
    // in a one-image cache. A miss is not proof that this theme has nothing drawable:
    // select from its actual resident list before the lane's last-good fallback. This
    // also protects the first draw on the other lane, which may have no last good yet.
    if ((index >= _all_images.size() || !_all_images[index].image) &&
        !theme.loaded_index.empty()) {
      index = theme.loaded_index[random(theme.loaded_index.size())];
    }
    std::lock_guard<std::mutex> resident_lock{_resident_mutex};
    if (index < _all_images.size() && _all_images[index].image) {
      do_video_upload(*_all_images[index].image);
      image = *_all_images[index].image;
    }
  }
  if (!image) {
    // Nothing drawable right now (every image in the theme failed to load, or the
    // shuffler fell through to an unloaded slot). Reported as a miss, NOT patched over
    // here: the callers own the fallback chain now, and the recency bookkeeping below
    // must not run for a pick that did not happen.
    return {};
  }
  _last_images.push_back(index);
  for (auto& other_theme : _themes) {
    std::lock_guard<std::mutex> lock{other_theme->load_mutex};
    other_theme->image_shuffler.decrease(_last_images.back());
    if (_last_images.size() > last_image_count) {
      other_theme->image_shuffler.increase(_last_images.front());
    }
    // Tier shufflers need the identical treatment: they are the structures actually being
    // drawn from now, so leaving them out would drop the anti-repeat entirely for every
    // inheriting theme and let it show the same image back to back.
    for (auto& tier : other_theme->tier_shufflers) {
      tier.decrease(_last_images.back());
      if (_last_images.size() > last_image_count) {
        tier.increase(_last_images.front());
      }
    }
  }
  if (_last_images.size() > last_image_count) {
    _last_images.erase(_last_images.begin());
  }
  return image;
}

const std::string& ThemeBank::get_text(bool alternate, bool exclusive)
{
  // `text pin` (#59): the caller's words stand in for every theme's text pool. Checked
  // ahead of the pools rather than merged into them -- "display exactly these words" is the
  // whole request, and mixing them with theme text would make the pin look broken on any
  // theme with a large pool. Both lanes read the same list: the words are the CALLER's, so
  // there is nothing thematic about them to keep on one side.
  if (!_pinned_text.empty()) {
    // Only the main text moves the round-robin, starting at the first entry. Captions and
    // subtext echo the entry on screen; if they advanced it, the main text would skip.
    if (exclusive) {
      if (_pinned_text_started) {
        _pinned_text_index = (_pinned_text_index + 1) % _pinned_text.size();
      }
      _pinned_text_started = true;
    }
    return _pinned_text[_pinned_text_index];
  }
  auto& theme = *_active_themes[alternate ? 2 : 1].load();
  if (theme.text_lines.empty()) {
    const static std::string none;
    return none;
  }
  std::size_t index;
  if (theme.text_tiers.empty()) {
    index = theme.text_shuffler.next();
  } else {
    const auto last = theme.text_lookup.find(_last_text);
    index = pick_media_tier(theme.text_tiers, [](std::size_t) { return true; },
                            exclusive && last != theme.text_lookup.end() ? &last->second : nullptr);
  }
  if (!exclusive) {
    return theme.text_lines[index];
  }
  auto text = theme.text_lines[index];
  for (auto& other_theme : _themes) {
    auto it = other_theme->text_lookup.find(text);
    if (it != other_theme->text_lookup.end()) {
      for (auto index : it->second) {
        other_theme->text_shuffler.decrease(index);
      }
    }
    it = other_theme->text_lookup.find(_last_text);
    if (!_last_text.empty() && it != other_theme->text_lookup.end()) {
      for (auto index : it->second) {
        other_theme->text_shuffler.increase(index);
      }
    }
  }
  _last_text = text;
  return _last_text;
}

const std::string& ThemeBank::get_font(bool alternate)
{
  auto& theme = *_active_themes[alternate ? 2 : 1].load();
  if (theme.font_paths.empty()) {
    return find_system_font();
  }
  auto r = random(theme.font_paths.size());
  return theme.font_paths[r];
}

const std::string& ThemeBank::get_audio(bool alternate)
{
  auto& theme = *_active_themes[alternate ? 2 : 1].load();
  if (theme.audio_paths.empty()) {
    const static std::string none;
    return none;
  }
  auto r = theme.audio_tiers.empty()
      ? random(theme.audio_paths.size())
      : pick_media_tier(theme.audio_tiers, [](std::size_t) { return true; });
  return theme.audio_paths[r];
}

void ThemeBank::change_animation(bool alternate)
{
  // "Give me the next animation" also ends a still substitute's lifetime (see
  // get_animation): the next fallback read re-picks, so a gif-less theme gets one fresh
  // still per animation change instead of holding a single substitute forever.
  _anim_fallback[alternate ? 1 : 0] = {};
  if (alternate) {
    _alt_change_animation = true;
  } else {
    _change_animation = true;
  }
}

bool ThemeBank::change_themes()
{
  if (!rotation_has_candidate()) {
    _swaps_to_match_theme = 0;
    return false;
  }
  const auto* next = _active_themes.back().load();
  const auto* prev = _active_themes.front().load();
  if (!next || !prev || !all_loaded() || !all_unloaded()) {
    return false;
  }
  _cooldown = switch_cooldown;
  advance_theme();
  recompute_theme_swaps();
  return true;
}

bool ThemeBank::swaps_to_match_theme() const
{
  return _swaps_to_match_theme;
}

uint32_t ThemeBank::cache_per_theme() const
{
  std::size_t enabled_themes = 0;
  for (const auto& theme : _themes) {
    if (theme->enabled) {
      ++enabled_themes;
    }
  }
  // Nothing enabled used to return 0, and the async thread then evicted whatever
  // the queue was still holding. Keep a budget for the themes actually resident.
  if (enabled_themes == 0) {
    std::unordered_set<const ThemeInfo*> resident;
    for (const auto& slot : _active_themes) {
      const auto* theme = slot.load();
      if (theme && theme != _empty_fallback.get() && theme->size) {
        resident.insert(theme);
      }
    }
    enabled_themes = resident.empty() ? 1 : resident.size();
  }
  if (_image_cache_size == 0) {
    return 0;
  }
  return _image_cache_size / uint32_t(std::min<std::size_t>(3, enabled_themes));
}

void ThemeBank::async_update()
{
  do_purge();
  auto callback = [&](const Image& image) {
    _purge_mutex.lock();
    _purgeable_images.push_back(image.pixels());
    _purge_mutex.unlock();
  };
  // The streamers pump on EVERY tick, cooldown or not. The cooldown paces the image
  // cache's load/unload churn after a theme swap -- but a swap is exactly when a lane's
  // animation needs replacing (its streamer was loaded for the outgoing theme), and
  // sitting behind the cooldown guaranteed 500 ticks (~5s) of the wrong theme's
  // animation on any animation-backed lane before the reload could even start.
  _streamer->async_update(_active_themes[1].load(), callback, _loader_uploads);
  _alt_streamer->async_update(_active_themes[2].load(), callback, _loader_uploads);
  // The 500-tick cooldown paces optional image churn (do_swap) after a theme
  // change. It must not postpone the preload the next rotation is waiting on.
  const bool cooling = _cooldown.load() > 0;
  if (_cooldown) {
    --_cooldown;
  }
  if (!cooling) {
    ++_updates;
  }
  const bool swap_tick = !cooling && _updates == 128;
  if (swap_tick) {
    if (auto* primary = _active_themes[1].load()) {
      do_swap(1);
    }
    if (auto* alternate = _active_themes[2].load()) {
      do_swap(2);
    }
    _updates = 0;
  } else {
    // One view of the queue. Reading the front, then all_unloaded(), then
    // unloading that first pointer lets a shift authorize B and unload A.
    std::array<ThemeInfo*, 4> slots{};
    for (std::size_t i = 0; i < slots.size(); ++i) {
      slots[i] = _active_themes[i].load();
    }
    if (slots[1]) {
      // At most one decode per update: a large photo takes a tenth of a second or more, and
      // the animations above must not run dry behind several of them. The live theme with
      // less to show goes first, then the other, then the preload.
      ThemeInfo* first = slots[1];
      ThemeInfo* second = slots[2] ? slots[2] : slots[1];
      if (second->loaded_size < first->loaded_size) {
        std::swap(first, second);
      }
      const bool loaded = do_reconcile(*first) || do_reconcile(*second);
      // Held across the decision and the eviction. advance_theme publishes
      // the shift under the same mutex, so the front cannot move onto a live
      // slot between the check and do_unload.
      std::lock_guard<std::recursive_mutex> queue{_active_queue_mutex};
      for (std::size_t i = 0; i < slots.size(); ++i) {
        slots[i] = _active_themes[i].load();
      }
      if (ThemeInfo* outgoing = slots[0]) {
        std::size_t count = 0;
        for (ThemeInfo* slot : slots) {
          if (slot == outgoing) {
            ++count;
          }
        }
        if (outgoing->loaded_size && count == 1) {
          do_unload(*outgoing);
        }
      }
      if (ThemeInfo* incoming = slots[3]) {
        const bool needs_load = !loaded && incoming->loaded_size < incoming->available_size &&
            incoming->loaded_size < cache_per_theme();
        if (needs_load) {
          do_load(*incoming);
        }
      }
    }
  }
}

std::size_t ThemeBank::pick_next_theme_index()
{
  const std::string last =
      _active_themes.back().load() ? _active_themes.back().load()->name : std::string{};

  auto index_of = [this](const std::string& name) -> std::size_t {
    auto it = _theme_map.find(name);
    return it == _theme_map.end() ? 0 : it->second;
  };

  if (_pinned_themes.empty()) {
    // uint32 sums wrap. Two weights of 2147483648 add to 0 and then look like
    // an empty pool, or a saved pin with no partner.
    uint64_t total = 0;
    uint64_t other = 0;
    for (const auto& pair : _enabled_theme_weights) {
      total += pair.second;
      if (pair.first != last) {
        other += pair.second;
      }
    }
    // Nothing enabled: do not pick. Theme vector order is protobuf map order,
    // not a meaningful fallback, and advancing would cycle a disabled theme.
    if (!total) {
      return static_cast<std::size_t>(-1);
    }
    // Exclude the current tail when any other positive-weight theme exists, so
    // consecutive queue entries differ. A one-theme pool cannot do that.
    const bool exclude = !last.empty() && other > 0;
    const uint64_t span = exclude ? other : total;
    auto r = random(span);
    uint64_t t = 0;
    for (const auto& pair : _enabled_theme_weights) {
      if (exclude && pair.first == last) {
        continue;
      }
      t += pair.second;
      if (r < t) {
        return index_of(pair.first);
      }
    }
    return static_cast<std::size_t>(-1);
  }

  if (_pinned_themes.size() == 1) {
    const auto& solo = _pinned_themes.front();
    uint64_t roommate_total = 0;
    for (const auto& pair : _enabled_theme_weights) {
      if (pair.first != solo) {
        roommate_total += pair.second;
      }
    }
    if (last != solo || !roommate_total) {
      return index_of(solo);
    }
    auto r = random(roommate_total);
    uint64_t t = 0;
    for (const auto& pair : _enabled_theme_weights) {
      if (pair.first == solo) {
        continue;
      }
      t += pair.second;
      if (r < t) {
        return index_of(pair.first);
      }
    }
    return index_of(solo);
  }

  if (_pinned_themes.size() == 2) {
    if (last == _pinned_themes[0]) {
      return index_of(_pinned_themes[1]);
    }
    if (last == _pinned_themes[1]) {
      return index_of(_pinned_themes[0]);
    }
    return index_of(_pinned_themes[0]);
  }

  std::vector<std::string> choices;
  choices.reserve(_pinned_themes.size());
  for (const auto& name : _pinned_themes) {
    if (name != last) {
      choices.push_back(name);
    }
  }
  if (choices.empty()) {
    choices = _pinned_themes;
  }
  return index_of(choices[random(uint32_t(choices.size()))]);
}

void ThemeBank::advance_theme()
{
  std::lock_guard<std::recursive_mutex> queue{_active_queue_mutex};
  if (!rotation_has_candidate()) {
    install_empty_fallback();
    return;
  }
  std::size_t random_theme_index = pick_next_theme_index();
  if (random_theme_index >= _themes.size()) {
    install_empty_fallback();
    return;
  }

  for (std::size_t i = 0; 1 + i < _active_themes.size(); ++i) {
    _active_themes[i].store(_active_themes[1 + i].load());
  }
  _active_themes.back() = _themes[random_theme_index].get();
  // After the shift, slot 0 is the OLD primary and slot 1 the new one; slot 1 is the old
  // alternate and slot 2 the new one. So these two comparisons are exactly "this lane's
  // theme changed" -- what a holder of a captured still needs to know. (The animation
  // streamers notice the same event on their own, by tag comparison against the live
  // slot pointer.)
  if (_active_themes[0].load() != _active_themes[1].load()) {
    ++_lane_generation[0];
  }
  if (_active_themes[1].load() != _active_themes[2].load()) {
    ++_lane_generation[1];
  }
}

bool ThemeBank::all_loaded() const
{
  const auto* next = _active_themes.back().load();
  if (!next) {
    return false;
  }
  const auto& next_theme = *next;
  return next_theme.loaded_size >= next_theme.available_size ||
      next_theme.loaded_size >= cache_per_theme();
}

bool ThemeBank::all_unloaded() const
{
  const auto* prev = _active_themes.front().load();
  if (!prev) {
    return false;
  }
  const auto& prev_theme = *prev;
  std::size_t count = 0;
  for (const auto& active_theme : _active_themes) {
    if (active_theme.load() == &prev_theme) {
      ++count;
    }
  }
  return !prev_theme.loaded_size || count > 1;
}

void ThemeBank::do_swap(std::size_t active_theme_index)
{
  auto& theme = *_active_themes[active_theme_index].load();
  if (!theme.loaded_size || theme.loaded_size >= theme.available_size) {
    return;
  }
  // Keep the outgoing resident until a replacement has actually decoded. Failed
  // files must not punch a one-tick hole in a small cache (or the first draw on a lane).
  const auto before = theme.loaded_size.load();
  do_load(theme);
  if (theme.loaded_size > before) {
    do_unload(theme);
  }
}

bool ThemeBank::do_reconcile(ThemeInfo& theme)
{
  const bool load =
      theme.loaded_size < theme.available_size && theme.loaded_size < cache_per_theme();
  if (load) {
    do_load(theme);
  }
  if (theme.loaded_size > cache_per_theme()) {
    do_unload(theme);
  }
  return load;
}

void ThemeBank::do_load(ThemeInfo& theme)
{
  if (theme.loaded_size >= theme.available_size) {
    return;
  }
  // Residency is built with the SAME weighted draw get_image selects with. Loading flat
  // over the merged pool spends cache slots in proportion to tier SIZE while selection
  // spends picks in proportion to tier WEIGHT, so the tier the weights favour is usually
  // not in RAM when it comes up: 10 images inheriting 280 at 4:1 with a 21-image cache
  // measured 0.9 of the 10 resident, 75% of picks missing, and the own tier taking 4% of
  // frames rather than 80%. Tiers with everything already resident are held out of the
  // draw so it can't spend the cache re-loading them.
  std::size_t index = static_cast<std::size_t>(-1);
  if (!theme.tier_load_shufflers.empty()) {
    // tier_weights is refreshed by set_program on the main thread under this same lock.
    std::lock_guard<std::mutex> lock{theme.load_mutex};
    std::vector<char> eligible(theme.tier_load_shufflers.size());
    for (std::size_t t = 0; t < eligible.size(); ++t) {
      eligible[t] = theme.tier_loaded_count[t] <
          theme.tier_members[t].size() - theme.tier_failed_count[t] ? 1 : 0;
    }
    auto tier = weighted_tier(theme.tier_weights, eligible);
    if (tier != static_cast<std::size_t>(-1)) {
      index = theme.tier_load_shufflers[tier].next();
    }
  }
  if (index >= _all_images.size()) {
    index = theme.load_shuffler.next();
  }
  auto& image = _all_images[index];
  // Could store spare capacity due to duplicated images and load more. Might
  // get a bit confusing though.
  if (!image.use_count && !image.failed) {
    auto loaded = std::make_unique<Image>(
        load_image(_root_path + "/" + image.path, _image_size_limit));
    if (*loaded) {
      if (_loader_uploads) {
        loaded->upload_on_loader_thread();
        loaded->clear_pixels();
      }
      std::lock_guard<std::mutex> lock{_resident_mutex};
      image.image = std::move(loaded);
    } else {
      // Mark it dead: never retry the file, and never put the blank image in
      // the draw shuffler.
      // Also strip the base priority every theme image gets in image_shuffler
      // at construction -- otherwise the dead index still competes with
      // recently-drawn healthy images and starves rotation on small themes.
      image.failed = true;
      for (auto& other_theme : _themes) {
        if (!other_theme->image_members.count(index)) {
          continue;
        }
        --other_theme->available_size;
        other_theme->load_shuffler.modify(index, -static_cast<int32_t>(last_image_count));
        std::lock_guard<std::mutex> lock{other_theme->load_mutex};
        other_theme->image_shuffler.modify(index, -static_cast<int32_t>(last_image_count));
        // Strip it from the tier shufflers too, and ONLY from the tiers that own it --
        // a tier left holding a dead index keeps offering an image that can never draw,
        // and one left holding it on the LOAD side keeps spending cache slots on it.
        for (std::size_t t = 0; t < other_theme->tier_shufflers.size(); ++t) {
          if (other_theme->tier_members[t].count(index)) {
            ++other_theme->tier_failed_count[t];
            other_theme->tier_shufflers[t].modify(index, -static_cast<int32_t>(last_image_count));
            other_theme->tier_load_shufflers[t].modify(index,
                                                       -static_cast<int32_t>(last_image_count));
          }
        }
      }
    }
  }
  if (image.failed) {
    return;
  }
  ++image.use_count;
  theme.load_shuffler.decrease(index);
  for (std::size_t t = 0; t < theme.tier_load_shufflers.size(); ++t) {
    if (theme.tier_members[t].count(index)) {
      theme.tier_load_shufflers[t].decrease(index);
      ++theme.tier_loaded_count[t];
    }
  }
  if (!image.failed) {
    std::lock_guard<std::mutex> lock{theme.load_mutex};
    theme.loaded_index.emplace_back(index);
    theme.image_shuffler.increase(index);
    // Tier shufflers must track residency exactly as the flat one does. The whole scheme
    // rests on a LOADED image sitting one priority level above an unloaded one, so that
    // next() -- which draws from the top level only -- returns something that is actually
    // in RAM. Without this a tier offers its entire membership regardless of the cache,
    // and on any theme larger than the cache most picks land on an unloaded index and
    // get_image falls back to repeating the previous frame.
    for (std::size_t t = 0; t < theme.tier_shufflers.size(); ++t) {
      if (theme.tier_members[t].count(index)) {
        theme.tier_shufflers[t].increase(index);
      }
    }
  }
  // Only successful loads occupy the cache. A failed attempt reduced available_size,
  // so startup and preloading continue until the cache is useful or the pool exhausted.
  ++theme.loaded_size;
}

void ThemeBank::do_unload(ThemeInfo& theme)
{
  if (!theme.loaded_size) {
    return;
  }
  auto index = theme.loaded_index.front();
  theme.load_shuffler.increase(index);
  // Mirror of do_load's load-side bookkeeping: the image is a candidate for loading again,
  // and its tier has one fewer resident member (so it becomes eligible for the weighted
  // load draw again once it was full).
  for (std::size_t t = 0; t < theme.tier_load_shufflers.size(); ++t) {
    if (theme.tier_members[t].count(index)) {
      theme.tier_load_shufflers[t].increase(index);
      if (theme.tier_loaded_count[t]) {
        --theme.tier_loaded_count[t];
      }
    }
  }
  auto& image = _all_images[index];
  if (!image.failed) {
    std::lock_guard<std::mutex> lock{theme.load_mutex};
    theme.loaded_index.erase(theme.loaded_index.begin());
    theme.image_shuffler.decrease(index);
    // Mirror of the increase in do_load -- an unloaded image drops back below the loaded
    // ones so the tier stops offering it.
    for (std::size_t t = 0; t < theme.tier_shufflers.size(); ++t) {
      if (theme.tier_members[t].count(index)) {
        theme.tier_shufflers[t].decrease(index);
      }
    }
  }
  if (!--image.use_count) {
    std::unique_ptr<Image> unloaded;
    std::lock_guard<std::mutex> lock{_resident_mutex};
    unloaded.swap(image.image);
  }
  --theme.loaded_size;
}

StreamerLoad ThemeBank::do_load_animation(bool alternate)
{
  // ONE read of the lane's slot: the pick below and the tag returned with it must name
  // the same theme, or a swap landing between two reads would stamp the new theme's tag
  // on the old theme's animation and the staleness check would wave it through.
  ThemeInfo* theme_ptr = _active_themes[alternate ? 2 : 1].load();
  auto& theme = *theme_ptr;
  // Membership is checked EXPLICITLY rather than trusted to the shuffler. Shuffler
  // gives every index priority 0 and next() draws from the highest occupied level, so
  // "this theme's animations" is expressed only as "its own indices sit at priority 1".
  // The moment no index is above 0 the top level is the whole world and next() hands
  // back a uniformly random animation belonging to some OTHER theme -- which it then
  // loads straight off disk (unlike images, animations have no residency check to fail
  // on, so nothing downstream catches it). Two ways in, both routine:
  //   - a theme with no animations at all: nothing was ever raised above 0, so EVERY
  //     pick is another theme's. This is the common case, and it is why gifs from one
  //     folder show up under themes whose folders contain none.
  //   - a theme whose own animations have all been marked dead (the -5 below), which
  //     drops them under the untouched rest of the pool.
  if (theme.animation_members.empty()) {
    return {nullptr, theme_ptr};
  }
  std::size_t index;
  if (theme.animation_tiers.empty()) {
    index = theme.animation_shuffler.next();
  } else {
    // Tier weights are rewritten by the render thread (apply_theme_selection).
    std::lock_guard<std::mutex> lock{theme.load_mutex};
    index = pick_media_tier(theme.animation_tiers,
                            [&](std::size_t member) { return !_animation_dead[member]; });
  }
  if (!theme.animation_members.count(index) || index >= _all_animations.size() ||
      _animation_dead[index]) {
    return {nullptr, theme_ptr};
  }

  auto streamer = load_animation(_root_path + "/" + _all_animations[index]);
  if (!streamer || !streamer->success()) {
    // Mark it dead and don't try to load again: AsyncStreamer::async_update
    // requests a replacement streamer every 10ms tick, so a retryable failure
    // means reopening/reparsing the bad file ~100x/second (CPU spikes). Also
    // never hand back a failed streamer -- advance_frame would immediately
    // churn it out again, repeating the reload cycle.
    _animation_dead[index] = true;
    streamer.reset();
    for (auto& other_theme : _themes) {
      other_theme->animation_shuffler.modify(index, -5);
    }
  }
  return {std::move(streamer), theme_ptr};
}

void ThemeBank::do_video_upload(const Image& image) const
{
  if (image.ensure_texture_uploaded()) {
    // Swap the pixel pointer so we can delete it on the async thread (see
    // do_purge() below).
    _purge_mutex.lock();
    _purgeable_images.push_back(image.pixels());
    _purge_mutex.unlock();
    image.clear_pixels();
  }
}

void ThemeBank::do_purge()
{
  // Freed outside the lock: returning many megabytes to the system takes milliseconds,
  // and the render thread needs the lock to upload.
  std::vector<std::shared_ptr<const uint8_t>> purging;
  std::lock_guard<std::mutex> lock{_purge_mutex};
  purging.swap(_purgeable_images);
}
