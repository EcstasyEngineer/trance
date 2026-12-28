#ifndef TRANCE_SRC_TRANCE_MEDIA_FONT_H
#define TRANCE_SRC_TRANCE_MEDIA_FONT_H
#include <list>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#pragma warning(push, 0)
#include <SFML/Graphics.hpp>
#pragma warning(pop)

namespace trance_pb
{
  class Session;
}

// Wrapper for an sf::Font.
class Font
{
public:
  Font(const std::string& path, uint32_t large_char_size, uint32_t small_char_size);

  struct vertex {
    float x;
    float y;
    float u;
    float v;
  };

  // Running bounds of a line of text, so appending to it costs only the new characters.
  struct extent {
    sf::Vector2f pos;
    sf::Vector2f min = {256.f, 256.f};
    sf::Vector2f max = {-256.f, -256.f};
    uint32_t prev = 0;

    sf::Vector2f size() const { return {max.x - min.x, max.y - min.y}; }
  };

  const std::string& get_path() const;
  void bind_texture(bool large) const;
  sf::Vector2f get_size(const std::string& text, bool large) const;
  void extend(extent& bounds, const std::string& text, bool large) const;
  const std::vector<vertex>& get_vertices(const std::string& text, bool large) const;

private:
  uint32_t char_size(bool large) const;
  extent compute_size(const std::string& text, bool large) const;

  std::string _path;
  uint32_t _large_char_size;
  uint32_t _small_char_size;
  std::unique_ptr<sf::Font> _font;

  // Text on screen repeats from frame to frame, so keep what was laid out. Texture
  // coordinates are fractions of the glyph atlas, so a layout is good until that grows.
  struct layout {
    std::vector<vertex> vertices;
    sf::Vector2u atlas_size;
  };
  mutable std::unordered_map<std::string, layout> _layouts[2];
};

// An LRU cache for font objects.
class FontCache
{
public:
  FontCache(const std::string& root_path, const trance_pb::Session& session,
            uint32_t large_char_size, uint32_t small_char_size, uint32_t font_cache_size);
  const Font& get_font(const std::string& font_path) const;

private:
  std::string _root_path;
  std::vector<std::string> _paths;
  uint32_t _large_char_size;
  uint32_t _small_char_size;
  uint32_t _font_cache_size;

  mutable std::size_t _last_id;
  mutable std::list<Font> _list;
  mutable std::unordered_map<std::string, Font*> _map;
};

#endif