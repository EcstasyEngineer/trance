#ifndef TRANCE_SRC_TRANCE_VISUAL_API_H
#define TRANCE_SRC_TRANCE_VISUAL_API_H
// Image by value, not by forward declaration: VisualApiImpl holds a vector of them (the
// per-frame animation-lane replay recording), which needs the complete type here.
#include <common/media/image.h>
#include <trance/media/font.h>
#include <array>
#include <cstddef>
#include <string>
#include <vector>

class Director;
class ThemeBank;
namespace trance_pb
{
  class Session;
  class System;
}

class VisualControl
{
public:
  virtual ~VisualControl() = default;

  // 2/3 were SPLIT_WORD_GAPS/SPLIT_LINE_GAPS, reachable only from the retired v1 grammar
  // (no v3 authoring surface, never serialized to a .session). Values kept stable rather
  // than renumbered; the gap is intentional.
  enum SplitType {
    SPLIT_WORD = 0,
    SPLIT_LINE = 1,
    SPLIT_ONCE_ONLY = 4,
  };

  // Optional provenance is false for a last-good fallback or an empty result.
  virtual Image get_image(bool alternate = false,
                          bool* from_current_theme = nullptr) const = 0;
  // ThemeBank::get_current_theme_image / lane_generation -- together, "is this captured
  // image still from the theme on that lane, and if not, give me one that is (or nothing,
  // so I know to try again)". Used by CompiledVisual to refresh registers across a theme
  // swap; see ThemeBank's declarations for why get_image cannot answer this.
  virtual Image get_current_theme_image(bool alternate) const = 0;
  virtual uint32_t lane_generation(bool alternate) const = 0;
  // Random pick from the active theme's precanned audio pool (ThemeBank::get_audio),
  // same shape as get_image -- the v3 `audio` effect resolves content
  // (primary/secondary/runtime) to a path with this before calling play_theme_audio.
  virtual const std::string& get_theme_audio(bool alternate = false) const = 0;

  virtual void rotate_spiral(float amount) = 0;
  virtual void change_spiral() = 0;
  // Deterministically pin the spiral shape/width (v3 `look { spiral type/width }`), instead of
  // change_spiral()'s random roll. Does not touch the rotation phase.
  virtual void set_spiral(uint32_t type, uint32_t width) = 0;
  virtual void change_animation(bool alternate = false) = 0;
  virtual void change_font(bool force = false) = 0;
  virtual void change_text(SplitType split_type, bool alternate = false) = 0;
  virtual void change_subtext(bool alternate = false) = 0;
  virtual void change_small_subtext(bool force = false, bool alternate = false) = 0;
  virtual bool change_themes() = 0;

  // Grammar-driven theme audio: bridges to Audio::play_theme_audio /
  // stop_theme_audio / set_theme_audio_volume via the director. Single-slot v0,
  // same shape as the single live text slot -- starting a new play stops
  // whatever grammar audio was already playing. Audio is always live (Director
  // holds it by reference), so these always reach a real Audio.
  virtual void play_theme_audio(const std::string& path, bool loop) = 0;
  virtual void stop_theme_audio() = 0;
  virtual void set_theme_audio_volume(float volume) = 0;
};

class VisualRender
{
public:
  virtual ~VisualRender() = default;

  enum class ThemeSlot {
    None,
    Primary,
    Alternate,
  };
  struct DebugLayer {
    float alpha;
    ThemeSlot slot;
  };

  enum class Anim {
    NONE,
    ANIM,
    ANIM_ALTERNATE,
  };
  virtual void render_animation_or_image(Anim type, const Image& image, float alpha,
                                         float zoom_origin, float zoom,
                                         ThemeSlot slot = ThemeSlot::None) const = 0;
  virtual void
  render_image(const Image& image, float alpha, float zoom_origin, float zoom,
               ThemeSlot slot = ThemeSlot::None) const = 0;
  virtual void
  render_text(float zoom_origin, float zoom, float shadow_zoom_origin, float shadow_zoom) const = 0;
  virtual void render_subtext(float alpha, float zoom_origin) const = 0;
  virtual void render_small_subtext(float alpha, float zoom_origin) const = 0;
  virtual void render_spiral() const = 0;
  // Exposed on the render interface so the v3 render block can advance the spiral by a
  // curve-driven per-frame speed (spiral speed is a render param like zoom). Same method as
  // VisualControl::rotate_spiral; VisualApiImpl's single override satisfies both.
  virtual void rotate_spiral(float amount) = 0;
  // v3 wave warp: set the per-frame image-displacement state (amp 0 = disabled).
  virtual void set_warp(float amp, float wavelength, float speed) = 0;
  // Exposed on the render interface so a curve/expr `volume` modulator on the v3 `audio`
  // effect can be applied every frame, the same dual-declaration shape as
  // rotate_spiral above: same method as VisualControl::set_theme_audio_volume;
  // VisualApiImpl's single override satisfies both.
  virtual void set_theme_audio_volume(float volume) = 0;

  // True on the FIRST pass of the frame only. The render block is evaluated once per
  // pass, and a frame is up to three passes (left eye, right eye, desktop), so any
  // render op that ACCUMULATES state -- rotate_spiral's angle, set_warp's time base, the
  // stale-image refresh -- would advance two or three times per frame and leave the eyes
  // showing different content. eval_render consults this and skips those advances on
  // every later pass, which redraw what the first one produced.
  // Note this gates only the RENDER-path callers: the same rotate_spiral reached from a
  // cycler action already runs once per frame and must keep ticking.
  virtual bool render_mutations_enabled() const = 0;
  // Playback time this frame covers, expressed in 60Hz reference frames, so a per-frame
  // accumulation rate can simply be multiplied by it. 0 while paused/hidden and on every
  // pass after the first. Keeps accumulating visuals running at the same speed whatever
  // rate the frame was presented at -- notably, at the same speed attached to a 90Hz
  // headset as detached on a 60Hz desktop (docs/spec-xr-unified.md trap 1).
  virtual double render_mutation_frames() const = 0;
};

class VisualApiImpl : public VisualControl, public VisualRender
{
public:
  VisualApiImpl(Director& director, ThemeBank& themes, const trance_pb::Session& session,
                const trance_pb::System& system, uint32_t height_pixels);

  Image get_image(bool alternate = false,
                  bool* from_current_theme = nullptr) const override;
  Image get_current_theme_image(bool alternate) const override;
  uint32_t lane_generation(bool alternate) const override;
  const std::string& get_theme_audio(bool alternate = false) const override;

  void rotate_spiral(float amount) override;
  void change_spiral() override;
  void set_spiral(uint32_t type, uint32_t width) override;
  void change_animation(bool alternate = false) override;
  void change_font(bool force = false) override;
  void change_text(SplitType split_type, bool alternate = false) override;
  void change_subtext(bool alternate = false) override;
  void change_small_subtext(bool force = false, bool alternate = false) override;
  bool change_themes() override;
  // Font and spiral shape, once, after a scheduled rotation has been accepted.
  // Empty current font forces the font roll inside this one call. Pin
  // reconciliation does not call this.
  void reroll_font_and_spiral();

  void play_theme_audio(const std::string& path, bool loop) override;
  void stop_theme_audio() override;
  void set_theme_audio_volume(float volume) override;

  // Draws `image` exactly as given, with no animation-lane substitution: the frame is
  // already the live one (the `anim` path) or there is deliberately nothing to re-read.
  void render_image_raw(const Image& image, float alpha, float zoom_origin, float zoom,
                        ThemeSlot slot) const;
  void render_animation_or_image(Anim type, const Image& image, float alpha, float zoom_origin,
                                 float zoom, ThemeSlot slot = ThemeSlot::None) const override;
  void render_image(const Image& image, float alpha, float zoom_origin, float zoom,
                    ThemeSlot slot = ThemeSlot::None) const override;
  void render_text(float zoom_origin, float zoom, float shadow_zoom_origin,
                   float shadow_zoom) const override;
  void render_subtext(float alpha, float zoom_origin) const override;
  void render_small_subtext(float alpha, float zoom_origin) const override;
  void render_spiral() const override;
  void set_warp(float amp, float wavelength, float speed) override;
  bool render_mutations_enabled() const override;
  double render_mutation_frames() const override;

  // Start of one PASS of the current frame (Director::render's per-pass callback). Rewinds
  // the replay cursor for the animation-lane pulls below; the frame's first pass also
  // discards the previous frame's recording.
  void begin_pass() const;

  // Debug overlay accessors. Reset the per-frame layer capture at the start of
  // a rendered frame; render_image() then records the alpha of each image layer
  // it draws, which reveals how many images the current visual overlays (e.g.
  // the 3-image SUPER_PARALLEL fade).
  void debug_begin_frame() const;
  const std::vector<VisualRender::DebugLayer>& debug_layers() const;
  float debug_spiral() const;
  uint32_t debug_spiral_type() const;
  uint32_t debug_spiral_width() const;

private:
  float zoom_intensity(float zoom_origin, float zoom) const;
  // ThemeBank::get_animation for a draw, resolved ONCE per frame and replayed on the
  // frame's later passes. See the definition: get_animation is not a pure read -- on a
  // theme with no gifs (most themes) it serves a latched still substitute, and
  // establishing that latch is a shuffled pick -- so this keeps every pass of one frame
  // (each eye and the desktop mirror) drawing the same thing (spec trap 1, D4).
  Image pass_animation(bool alternate) const;

  // The screenful of lines `_subtext` is broken into, kept until the text, the font or the
  // size of the pass changes. Finding the breaks means measuring every glyph on screen.
  struct SubtextLayout {
    std::string font;
    sf::Vector2f pixel;
    float height = 0;
    std::vector<std::string> lines;
  };
  const SubtextLayout& subtext_layout(const Font& font, float target_y) const;

  Director& _director;
  ThemeBank& _themes;
  FontCache _font_cache;

  float _spiral;
  uint32_t _spiral_type;
  uint32_t _spiral_width;
  std::string _current_font;
  std::string _current_subfont;
  std::vector<std::string> _subtext;
  mutable std::array<SubtextLayout, 2> _subtext_layouts;  // desktop, eye
  std::string _small_subtext;
  float _small_subtext_x;
  float _small_subtext_y;

  std::vector<std::string> _current_text;

  // Image layers drawn during the current frame (debug overlay): alpha + concrete theme slot.
  mutable std::vector<VisualRender::DebugLayer> _debug_layers;

  // The animation-lane pulls the frame's FIRST pass resolved, in call order, and how far
  // the pass currently being drawn has replayed through them. See pass_animation().
  mutable std::vector<Image> _pass_animations;
  mutable std::size_t _pass_animation_cursor = 0;
};

#endif
