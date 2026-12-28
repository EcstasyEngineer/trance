#include <trance/visual/pattern_preview.h>
#include <common/util.h>
#include <trance/visual/api.h>
#include <trance/visual/compiled_visual.h>
#include <trance/visual/cyclers.h>
#include <trance/visual/pattern_parser.h>
#include <exception>
#include <iostream>

namespace
{
  const char* side_name(bool alternate)
  {
    return alternate ? "secondary" : "primary";
  }

  const char* side_name(VisualRender::ThemeSlot slot)
  {
    return side_name(slot == VisualRender::ThemeSlot::Alternate);
  }

  class PreviewApi : public VisualControl, public VisualRender
  {
  public:
    PreviewApi()
    {
      unsigned char pixel[] = {255, 255, 255, 255};
      _image = Image(1, 1, pixel);
    }

    uint32_t frame = 0;

    Image get_image(bool alternate, bool* from_current_theme) const override
    {
      if (from_current_theme) {
        *from_current_theme = true;
      }
      line("pick-image") << side_name(alternate) << '\n';
      return _image;
    }
    Image get_current_theme_image(bool) const override { return _image; }
    uint32_t lane_generation(bool) const override { return 0; }
    const std::string& get_theme_audio(bool) const override
    {
      static const std::string none;
      return none;
    }

    void rotate_spiral(float amount) override { line("rotate-spiral") << amount << '\n'; }
    void change_spiral() override { line("change-spiral") << '\n'; }
    void set_spiral(uint32_t type, uint32_t width) override
    {
      line("set-spiral") << type << ' ' << width << '\n';
    }
    void change_animation(bool alternate) override
    {
      line("pick-animation") << side_name(alternate) << '\n';
    }
    void change_font(bool) override {}
    void change_text(SplitType split, bool alternate) override
    {
      line(split == SPLIT_LINE ? "pick-line" : "pick-word") << side_name(alternate) << '\n';
    }
    void change_subtext(bool alternate) override
    {
      line("pick-subtext") << side_name(alternate) << '\n';
    }
    void change_small_subtext(bool, bool alternate) override
    {
      line("pick-small-text") << side_name(alternate) << '\n';
    }
    bool change_themes() override { return false; }
    void play_theme_audio(const std::string&, bool) override {}
    void stop_theme_audio() override {}
    void set_theme_audio_volume(float) override {}

    void render_animation_or_image(Anim type, const Image&, float alpha, float origin, float zoom,
                                   ThemeSlot slot) const override
    {
      line(type == Anim::NONE ? "draw-image" : "draw-animation")
          << (type == Anim::NONE ? side_name(slot) : side_name(type == Anim::ANIM_ALTERNATE))
          << " alpha=" << alpha << " origin=" << origin << " zoom=" << zoom << '\n';
    }
    void render_image(const Image& image, float alpha, float origin, float zoom,
                      ThemeSlot slot) const override
    {
      render_animation_or_image(Anim::NONE, image, alpha, origin, zoom, slot);
    }
    void render_text(float origin, float zoom, float shadow_origin,
                     float shadow_zoom) const override
    {
      line("draw-text") << "origin=" << origin << " zoom=" << zoom
                        << " shadow_origin=" << shadow_origin << " shadow_zoom=" << shadow_zoom
                        << '\n';
    }
    void render_subtext(float alpha, float origin) const override
    {
      line("draw-subtext") << "alpha=" << alpha << " origin=" << origin << '\n';
    }
    void render_small_subtext(float alpha, float origin) const override
    {
      line("draw-small-text") << "alpha=" << alpha << " origin=" << origin << '\n';
    }
    void render_spiral() const override { line("draw-spiral") << '\n'; }
    void set_warp(float, float, float) override {}
    bool render_mutations_enabled() const override { return true; }
    double render_mutation_frames() const override { return 1.; }

  private:
    std::ostream& line(const char* what) const { return std::cout << frame << ' ' << what << ' '; }
    Image _image;
  };
}

namespace pattern
{
  int preview(const std::string& source, uint32_t frames, uint32_t seed)
  {
    const auto parsed = parse_source(source);
    if (!parsed.ok) {
      std::cerr << "error: " << parsed.error << std::endl;
      return 1;
    }
    for (const auto& warning : parsed.warnings) {
      std::cerr << "warning: " << warning << std::endl;
    }
    get_mersenne_twister().seed(seed);
    PreviewApi api;
    try {
      CompiledVisual visual{api, parsed.root, parsed.render_block};
      for (; api.frame < frames; ++api.frame) {
        visual.cycler()->advance();
        visual.render(api);
      }
    } catch (const std::exception& e) {
      std::cerr << "error: frame " << api.frame << ", seed " << seed << ": " << e.what()
                << std::endl;
      return 1;
    }
    std::cout << std::flush;
    return 0;
  }
}
