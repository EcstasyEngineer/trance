#include <trance/media/font.h>
#include <common/util.h>
#include <filesystem>
#include <iostream>
#include <string>
#include <unordered_set>

#pragma warning(push, 0)
#include <common/trance.pb.h>
#pragma warning(pop)

Font::Font(const std::string& path, uint32_t large_char_size, uint32_t small_char_size)
: _path{path}
, _large_char_size{large_char_size}
, _small_char_size{small_char_size}
, _font{new sf::Font}
{
  if (!path.empty()) {
    static_cast<void>(_font->openFromFile(path));
  }
}

const std::string& Font::get_path() const
{
  return _path;
}

void Font::bind_texture(bool large) const
{
  sf::Texture::bind(&_font->getTexture(char_size(large)));
}

sf::Vector2f Font::get_size(const std::string& text, bool large) const
{
  return compute_size(text, large).size();
}

const std::vector<Font::vertex>& Font::get_vertices(const std::string& text, bool large) const
{
  const auto& texture = _font->getTexture(char_size(large));
  auto& layouts = _layouts[large];
  const auto known = layouts.find(text);
  if (known != layouts.end() && known->second.atlas_size == texture.getSize()) {
    return known->second.vertices;
  }

  // Loads every glyph, so the atlas has its final size before it is divided by below.
  const auto entry = compute_size(text, large);

  auto hspace = _font->getGlyph(' ', char_size(large), false).advance;
  auto vspace = _font->getLineSpacing(char_size(large));
  sf::Vector2f pos;

  std::vector<Font::vertex> vertices;
  uint32_t prev = 0;
  for (char current : text) {
    pos.x += _font->getKerning(prev, current, char_size(large));
    prev = current;

    switch (current) {
    case ' ':
      pos.x += hspace;
      continue;
    case '\t':
      pos.x += hspace * 4;
      continue;
    case '\n':
      pos.y += vspace;
      pos.x = 0;
      continue;
    case '\v':
      pos.y += vspace * 4;
      continue;
    }

    const auto& g = _font->getGlyph(current, char_size(large), false);
    float x1 = pos.x + g.bounds.position.x;
    float y1 = pos.y + g.bounds.position.y;
    float x2 = pos.x + g.bounds.position.x + g.bounds.size.x;
    float y2 = pos.y + g.bounds.position.y + g.bounds.size.y;
    float u1 = float(g.textureRect.position.x) / texture.getSize().x;
    float v1 = float(g.textureRect.position.y) / texture.getSize().y;
    float u2 = float(g.textureRect.position.x + g.textureRect.size.x) / texture.getSize().x;
    float v2 = float(g.textureRect.position.y + g.textureRect.size.y) / texture.getSize().y;

    vertices.push_back({x1, y1, u1, v1});
    vertices.push_back({x2, y1, u2, v1});
    vertices.push_back({x2, y2, u2, v2});
    vertices.push_back({x1, y2, u1, v2});
    pos.x += g.advance;
  }
  for (auto& v : vertices) {
    v.x -= entry.min.x + (entry.max.x - entry.min.x) / 2;
    v.y -= entry.min.y + (entry.max.y - entry.min.y) / 2;
  }
  // Enough for every line of a few subtext screens; an old session's text is not worth
  // tracking individually.
  static const std::size_t max_layouts = 256;
  if (layouts.size() >= max_layouts) {
    layouts.clear();
  }
  auto& stored = layouts[text];
  stored = {std::move(vertices), texture.getSize()};
  return stored.vertices;
}

uint32_t Font::char_size(bool large) const
{
  return large ? _large_char_size : _small_char_size;
}

Font::extent Font::compute_size(const std::string& text, bool large) const
{
  extent bounds;
  extend(bounds, text, large);
  return bounds;
}

void Font::extend(extent& bounds, const std::string& text, bool large) const
{
  auto& pos = bounds.pos;
  auto& min = bounds.min;
  auto& max = bounds.max;
  auto& prev = bounds.prev;
  auto hspace = _font->getGlyph(' ', char_size(large), false).advance;
  auto vspace = _font->getLineSpacing(char_size(large));

  for (char current : text) {
    pos.x += _font->getKerning(prev, current, char_size(large));
    prev = current;

    switch (current) {
    case ' ':
      pos.x += hspace;
      continue;
    case '\t':
      pos.x += hspace * 4;
      continue;
    case '\n':
      pos.y += vspace;
      pos.x = 0;
      continue;
    case '\v':
      pos.y += vspace * 4;
      continue;
    }

    const auto& g = _font->getGlyph(current, char_size(large), false);
    min.x = std::min(min.x, pos.x + g.bounds.position.x);
    max.x = std::max(max.x, pos.x + g.bounds.position.x + g.bounds.size.x);
    min.y = std::min(min.y, pos.y + g.bounds.position.y);
    max.y = std::max(max.y, pos.y + g.bounds.position.y + g.bounds.size.y);
    pos.x += g.advance;
  }
}

FontCache::FontCache(const std::string& root_path, const trance_pb::Session& session,
                     uint32_t large_char_size, uint32_t small_char_size, uint32_t font_cache_size)
: _root_path{root_path}
, _large_char_size{large_char_size}
, _small_char_size{small_char_size}
, _font_cache_size{font_cache_size}
{
  // Preload some fonts.
  static const std::string preload_chars =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-!?():;,.";

  std::unordered_set<std::string> fonts;
  for (const auto& pair : session.theme_map()) {
    fonts.insert(pair.second.font_path().begin(), pair.second.font_path().end());
  }

  uint32_t i = 0;
  for (const auto& font_path : fonts) {
    const auto& font = get_font(font_path);
    font.get_vertices(preload_chars, true);
    font.get_vertices(preload_chars, false);
    if (++i >= font_cache_size) {
      return;
    }
  }
}

const Font& FontCache::get_font(const std::string& font_path) const
{
  // Absolute paths (e.g. a resolved system-font fallback from ThemeBank) must
  // not be prefixed with the session's root path.
  auto full_path = std::filesystem::path(font_path).is_absolute()
      ? font_path
      : _root_path + "/" + font_path;

  auto it = _map.find(full_path);
  if (it != _map.end()) {
    auto jt = _list.begin();
    while (&*jt != it->second) {
      ++jt;
    }
    _list.splice(_list.begin(), _list, jt);
    return *it->second;
  }

  _list.emplace_front(full_path, _large_char_size, _small_char_size);
  _map.emplace(full_path, &_list.front());
  if (_list.size() > _font_cache_size) {
    _map.erase(_list.back().get_path());
    _list.pop_back();
  }
  return _list.front();
}