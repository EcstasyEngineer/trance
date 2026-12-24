#include <common/media/image.h>
#include <algorithm>
#include <cmath>
#include <iostream>

#define VPX_CODEC_DISABLE_COMPAT 1
#pragma warning(push, 0)
#include <SFML/Graphics.hpp>
#include <SFML/OpenGL.hpp>
#pragma warning(pop)

std::vector<GLuint> Image::textures_to_delete;
std::mutex Image::textures_to_delete_mutex;

Image::Image() : _width{0}, _height{0}, _texture{0}
{
}

Image::Image(uint32_t width, uint32_t height, const unsigned char* data)
: Image{sf::Image{{width, height}, data}}
{
}

Image::Image(uint32_t width, uint32_t height, std::shared_ptr<const uint8_t> pixels)
: _width{width}, _height{height}, _texture{0}, _pixels{std::move(pixels)}
{
}

Image::Image(const sf::Image& image)
: _width{image.getSize().x}
, _height{image.getSize().y}
, _texture{0}
{
  auto copy = std::make_shared<const sf::Image>(image);
  _pixels = {copy, copy->getPixelsPtr()};
}

Image::operator bool() const
{
  return _width && _height;
}

uint32_t Image::width() const
{
  return _width;
}

uint32_t Image::height() const
{
  return _height;
}

uint32_t Image::texture() const
{
  return _texture;
}

bool Image::ensure_texture_uploaded() const
{
  if (_texture || !(*this)) {
    return false;
  }

  // Upload the texture to video memory and set its texture_deleter so that
  // it's cleaned up when there are no more Image objects referencing it.
  glGenTextures(1, &_texture);
  _deleter.reset(new texture_deleter{_texture});

  glBindTexture(GL_TEXTURE_2D, _texture);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, _width, _height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
               _pixels.get());
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);

  // Return true for purging on the async thread.
  return true;
}

void Image::upload_on_loader_thread() const
{
  if (ensure_texture_uploaded()) {
    glBindTexture(GL_TEXTURE_2D, 0);
    glFinish();
  }
}

const std::shared_ptr<const uint8_t>& Image::pixels() const
{
  return _pixels;
}

void Image::clear_pixels() const
{
  _pixels.reset();
}

void Image::delete_textures()
{
  textures_to_delete_mutex.lock();
  for (const auto& texture : textures_to_delete) {
    glDeleteTextures(1, &texture);
  }
  textures_to_delete.clear();
  textures_to_delete_mutex.unlock();
}

Image::texture_deleter::~texture_deleter()
{
  textures_to_delete_mutex.lock();
  textures_to_delete.push_back(texture);
  textures_to_delete_mutex.unlock();
}

// Reject images whose dimensions are zero or larger than any GPU will accept.
// A corrupt header can report absurd sizes, and width*height*4 then overflows
// or exhausts memory inside sf::Image::create / glTexImage2D and takes the
// process down with no diagnostic.
static const int max_image_dimension = 16384;

namespace
{
  // Area-averaging downscale: every source pixel contributes, so nothing shimmers the way
  // a sparse bilinear sample of a huge photo does.
  std::shared_ptr<const uint8_t> reduce(const uint8_t* source, uint32_t source_width,
                                        uint32_t source_height, uint32_t width, uint32_t height)
  {
    // Which source pixels each output pixel covers, with weights summing to 1.
    struct Span {
      uint32_t first;
      uint32_t count;
      std::size_t weights;
    };
    auto spans = [](uint32_t from, uint32_t to, std::vector<float>& weights) {
      std::vector<Span> out;
      const double step = double(from) / to;
      for (uint32_t i = 0; i < to; ++i) {
        const double begin = i * step;
        const double end = std::min(double(from), begin + step);
        const auto first = std::min(from - 1, uint32_t(begin));
        const auto last = std::min(from, std::max(first + 1, uint32_t(std::ceil(end))));
        out.push_back({first, last - first, weights.size()});
        for (uint32_t s = first; s < last; ++s) {
          const double covered = std::min(end, s + 1.) - std::max(begin, double(s));
          weights.push_back(float(std::max(0., covered) / (end - begin)));
        }
      }
      return out;
    };
    std::vector<float> x_weights;
    std::vector<float> y_weights;
    const auto columns = spans(source_width, width, x_weights);
    const auto rows = spans(source_height, height, y_weights);

    std::shared_ptr<uint8_t> output{new uint8_t[std::size_t(width) * height * 4],
                                    std::default_delete<uint8_t[]>{}};
    const std::size_t source_stride = std::size_t(source_width) * 4;
    std::vector<float> line(source_stride);
    for (uint32_t y = 0; y < height; ++y) {
      std::fill(line.begin(), line.end(), 0.f);
      for (uint32_t k = 0; k < rows[y].count; ++k) {
        const uint8_t* in = source + (rows[y].first + k) * source_stride;
        const float weight = y_weights[rows[y].weights + k];
        for (std::size_t i = 0; i < source_stride; ++i) {
          line[i] += weight * in[i];
        }
      }
      uint8_t* out = output.get() + std::size_t(y) * width * 4;
      for (const auto& column : columns) {
        float sum[4] = {.5f, .5f, .5f, .5f};
        const float* in = line.data() + std::size_t(column.first) * 4;
        for (uint32_t k = 0; k < column.count; ++k, in += 4) {
          const float weight = x_weights[column.weights + k];
          for (int c = 0; c < 4; ++c) {
            sum[c] += weight * in[c];
          }
        }
        for (int c = 0; c < 4; ++c) {
          *out++ = uint8_t(std::min(255.f, sum[c]));
        }
      }
    }
    return output;
  }
}

// JPEGs used to go through a vendored copy of the jpgd library because SFML 2
// could not decode progressive JPEGs. SFML 3's image loader is stb_image, which
// handles baseline and progressive alike (and additionally CMYK/YCCK Adobe files
// and truncated scans, all of which jpgd rejected), so every format goes through
// the one loadFromFile path below.
Image load_image(const std::string& path, const ImageSizeLimit& limit)
{
  auto decoded = std::make_shared<sf::Image>();
  const sf::Image& sf_image = *decoded;
  if (!decoded->loadFromFile(path)) {
    std::cerr << "\ncouldn't load " << path << std::endl;
    return {};
  }
  if (sf_image.getSize().x > uint32_t(max_image_dimension) ||
      sf_image.getSize().y > uint32_t(max_image_dimension)) {
    std::cerr << "\nrefusing " << path << ": bad dimensions " << sf_image.getSize().x << "x"
              << sf_image.getSize().y << std::endl;
    return {};
  }

  const auto size = sf_image.getSize();
  std::shared_ptr<const uint8_t> pixels{decoded, sf_image.getPixelsPtr()};
  if (limit.width > 0.f && limit.height > 0.f && size.x && size.y) {
    const float scale = std::min(limit.width / size.x, limit.height / size.y);
    // Resampling costs time and a little sharpness, so only bother for a real saving.
    if (scale < .85f) {
      const auto width = std::max(1u, uint32_t(std::ceil(size.x * scale)));
      const auto height = std::max(1u, uint32_t(std::ceil(size.y * scale)));
      return {width, height, reduce(pixels.get(), size.x, size.y, width, height)};
    }
  }
  return {size.x, size.y, std::move(pixels)};
}