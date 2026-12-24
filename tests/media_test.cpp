// Decoding of stills and animations. Headless: nothing here uploads a texture.
#include <common/media/image.h>
#include <common/media/streamer.h>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#pragma warning(push, 0)
#include <SFML/Graphics.hpp>
#pragma warning(pop)

namespace
{
  int failures = 0;

  void check(bool ok, const std::string& what)
  {
    std::cout << (ok ? "  ok  " : "FAIL  ") << what << std::endl;
    failures += !ok;
  }

  std::string scratch(const std::string& name)
  {
    const auto root = std::filesystem::temp_directory_path() / "trance_media_test";
    std::filesystem::create_directories(root);
    return (root / name).string();
  }

  std::string write(const std::string& name, const std::vector<uint8_t>& bytes, std::size_t size)
  {
    const auto path = scratch(name);
    std::ofstream file{path, std::ios::binary};
    file.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(size));
    return path;
  }

  uint32_t pixel(const Image& image, uint32_t x, uint32_t y)
  {
    const uint8_t* p = image.pixels().get() + 4 * (x + std::size_t(y) * image.width());
    return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24;
  }

  void test_size_limit()
  {
    // Left half black, right half a one-pixel checkerboard of 0 and 200.
    sf::Image source{{400, 200}, sf::Color::Black};
    for (uint32_t y = 0; y < 200; ++y) {
      for (uint32_t x = 200; x < 400; ++x) {
        const auto v = uint8_t((x + y) % 2 ? 200 : 0);
        source.setPixel({x, y}, sf::Color{v, v, v});
      }
    }
    const auto path = scratch("still.png");
    check(source.saveToFile(path), "the still fixture is written");

    const auto full = load_image(path);
    check(full.width() == 400 && full.height() == 200, "no limit keeps every pixel");
    const auto fits = load_image(path, {400.f, 1000.f});
    check(fits.width() == 400 && fits.height() == 200, "an image within the limit is untouched");
    const auto small = load_image(path, {1000.f, 50.f});
    check(small.width() == 100 && small.height() == 50,
          "a larger image is reduced to fit, keeping its shape");
    check(pixel(small, 10, 25) == 0xff000000u, "a flat area keeps its colour and opacity");
    check(pixel(small, 90, 25) == 0xff646464u, "fine detail averages instead of aliasing");
  }

  // 1x2 pixels, three frames in white, red, blue. The second frame is interlaced and only
  // covers the lower pixel; the third is transparent where it would be blue on top.
  std::vector<uint8_t> gif()
  {
    return {
        'G',  'I',  'F',  '8',  '9',  'a',                           // header
        0x01, 0x00, 0x02, 0x00, 0x91, 0x00, 0x00,                    // 1x2, 4 colours
        0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0xff,
        0x21, 0xf9, 0x04, 0x00, 0x05, 0x00, 0x00, 0x00,              // delay 5/100s
        0x2c, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x00,  // whole picture
        0x02, 0x02, 0x4c, 0x0a, 0x00,                                // clear 1 1 end
        0x21, 0xf9, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00,              // delay unset
        0x2c, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x01, 0x00, 0x40,  // lower pixel, interlaced
        0x02, 0x02, 0x54, 0x01, 0x00,                                // clear 2 end
        0x21, 0xf9, 0x04, 0x01, 0x14, 0x00, 0x00, 0x00,              // delay 20/100s, 0 clear
        0x2c, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x00,  // whole picture
        0x02, 0x02, 0xc4, 0x0a, 0x00,                                // clear 0 3 end
        0x3b};
  }

  void test_gif()
  {
    auto bytes = gif();
    const uint32_t white = 0xffffffffu;
    const uint32_t red = 0xff0000ffu;
    const uint32_t blue = 0xffff0000u;
    {
      GifStreamer streamer{write("whole.gif", bytes, bytes.size())};
      check(streamer.success(), "a GIF opens");
      const auto a = streamer.next_frame();
      check(a && a.width() == 1 && a.height() == 2 && pixel(a, 0, 0) == white &&
                pixel(a, 0, 1) == white,
            "the first frame fills the picture");
      check(std::abs(streamer.frame_delay_seconds() - .05f) < 1e-6f, "and has its own delay");
      const auto b = streamer.next_frame();
      check(b && pixel(b, 0, 0) == white && pixel(b, 0, 1) == red,
            "a partial frame is drawn over the last one");
      check(std::abs(streamer.frame_delay_seconds() - .1f) < 1e-6f,
            "an unset delay plays at 100ms");
      check(pixel(a, 0, 1) == white, "a frame already handed out does not change");
      const auto c = streamer.next_frame();
      check(c && pixel(c, 0, 0) == white && pixel(c, 0, 1) == blue,
            "transparent pixels show the frame below");
      check(!streamer.next_frame() && !streamer.next_frame(), "the animation ends");
      check(streamer.success(), "and ending is not a failure");
    }
    {
      GifStreamer streamer{write("cut.gif", bytes, bytes.size() - 20)};
      check(streamer.success() && streamer.next_frame() && streamer.next_frame() &&
                !streamer.next_frame(),
            "a truncated GIF plays the frames it has");
    }
    {
      GifStreamer streamer{write("empty.gif", bytes, 30)};
      check(!streamer.success(), "a GIF without a whole frame is a failure");
    }
  }
}

int main()
{
  test_size_limit();
  test_gif();
  return failures ? 1 : 0;
}
