#ifndef TRANCE_SRC_COMMON_MEDIA_IMAGE_H
#define TRANCE_SRC_COMMON_MEDIA_IMAGE_H
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace sf
{
  class Image;
}
struct vpx_image;

// In-memory image with load-on-request OpenGL texture which is ref-counted
// and automatically unloaded once no longer used.
class Image
{
public:
  Image();
  // Copies width * height RGBA pixels.
  Image(uint32_t width, uint32_t height, const unsigned char* data);
  // Takes shared ownership of width * height RGBA pixels, without copying them.
  Image(uint32_t width, uint32_t height, std::shared_ptr<const uint8_t> pixels);
  Image(const sf::Image& image);
  explicit operator bool() const;

  uint32_t width() const;
  uint32_t height() const;
  uint32_t texture() const;

  // Call only on a thread with a current OpenGL context.
  bool ensure_texture_uploaded() const;
  // Uploads from a thread whose context shares objects with the render thread's, waiting
  // until the texture is complete and so safe to draw with there. Keeps the pixels.
  void upload_on_loader_thread() const;
  const std::shared_ptr<const uint8_t>& pixels() const;
  void clear_pixels() const;
  static void delete_textures();

private:
  // In order to ensure textures are deleted from the rendering thread, we
  // use a separate set.
  static std::vector<uint32_t> textures_to_delete;
  static std::mutex textures_to_delete_mutex;

  struct texture_deleter {
    texture_deleter(uint32_t texture) : texture{texture}
    {
    }
    ~texture_deleter();
    uint32_t texture;
  };

  uint32_t _width;
  uint32_t _height;

  mutable uint32_t _texture;
  mutable std::shared_ptr<const uint8_t> _pixels;
  mutable std::shared_ptr<texture_deleter> _deleter;
};

// The largest size an image fitted to the display can ever be drawn at, in pixels. Zero
// means unlimited.
struct ImageSizeLimit {
  float width = 0.f;
  float height = 0.f;
};

// Decodes a still, reduced to what `limit` can show when it is much larger than that.
Image load_image(const std::string& path, const ImageSizeLimit& limit = {});

#endif