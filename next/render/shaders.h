// GLSL 1.20, which every driver takes. All numbers of a draw go over in one array.
#pragma once

namespace render::shaders {

// A picture fills the view with tiles, every other one mirrored. They are folded out of one quad, so any number of them is four corners.
// 0: a scale and an offset for the quad. 1: half the size of the grid, in tiles; how solid it is.
// For planes, 2: the picture's size, and that of a texel. 3: the size of a plane of colour; where the second one begins, and the rows of
// how solid it is, if there are any. 4 and 5: `core::Colours`.
inline constexpr const char* PICTURE_VERTEX = R"(
attribute vec2 corner;
uniform vec4 u[6];
varying vec2 tile;
void main()
{
  gl_Position = vec4(corner * u[0].xy + u[0].zw, 0., 1.);
  tile = corner * u[1].xy;
}
)";

#define RENDER_FOLD R"(
uniform vec4 u[6];
varying vec2 tile;
vec2 fold()
{
  vec2 cell = floor(tile + .5);
  vec2 at = tile - cell + .5;
  at = mix(at, 1. - at, mod(cell, 2.));
  // Row 0 is the top of the picture. The very edge is left out.
  return vec2(at.x, 1. - at.y) * (255. / 256.) + 1. / 512.;
}
)"

inline constexpr const char* PICTURE_FRAGMENT = RENDER_FOLD R"(
uniform sampler2D picture;
void main()
{
  gl_FragColor = vec4(1., 1., 1., u[1].z) * texture2D(picture, fold());
}
)";

inline constexpr const char* PLANES_FRAGMENT = RENDER_FOLD R"(
uniform sampler2D sheet;
void main()
{
  vec2 light = fold() * u[2].xy;
  // What is sampled stays half a texel inside of its plane, or the next one would show.
  vec2 hue = clamp(light * .5, vec2(.5), u[3].xy - .5) + vec2(0., u[2].y);
  light = clamp(light, vec2(.5), u[2].xy - .5);
  float y = (texture2D(sheet, light * u[2].zw).r - u[4].x) * u[4].y;
  float cb = texture2D(sheet, hue * u[2].zw).r - 128. / 255.;
  float cr = texture2D(sheet, (hue + vec2(u[3].z, 0.)) * u[2].zw).r - 128. / 255.;
  float solid = u[3].w > 0. ? texture2D(sheet, (light + vec2(0., u[3].w)) * u[2].zw).r : 1.;
  gl_FragColor = vec4(y + u[4].z * cr, y + u[4].w * cb + u[5].x * cr, y + u[5].y * cb, u[1].z * solid);
}
)";

// 0: a scale and an offset. 1: the size of a texel. 2: the colour.
inline constexpr const char* WORDS_VERTEX = R"(
// Pixels, then texels of the atlas.
attribute vec4 corner;
uniform vec4 u[3];
varying vec2 coord;
void main()
{
  gl_Position = vec4(corner.xy * u[0].xy + u[0].zw, 0., 1.);
  coord = corner.zw * u[1].xy;
}
)";
inline constexpr const char* WORDS_FRAGMENT = R"(
uniform sampler2D atlas;
uniform vec4 u[3];
varying vec2 coord;
void main()
{
  gl_FragColor = vec4(u[2].rgb, u[2].a * texture2D(atlas, coord).r);
}
)";

inline constexpr const char* SPIRAL_VERTEX = R"(
attribute vec2 corner;
varying vec2 device;
void main()
{
  gl_Position = vec4(corner, 0., 1.);
  device = corner;
}
)";
// 0: how far the far plane is, and the eye to the side; the view's width by its height; the width of an arm, a divisor of 360.
// 1: the kind, 0 to 6; how far it has turned, 0 to 1. 2 and 3: the colours of the arms.
inline constexpr const char* SPIRAL_FRAGMENT = R"(
uniform vec4 u[4];
varying vec2 device;

float bent(float r)
{
  float kind = u[1].x;
  if (kind == 1.) return log(r);
  if (kind == 2.) return r * r;
  if (kind == 3.) return r;
  if (kind == 4.) return sqrt(r);
  if (kind == 5.) return -abs(r - 1.);
  if (kind == 6.) return r < 1. ? pow(r * 1.2, 6.) : -pow((1.5 - .5 * r) * 1.2, 6.);
  float m = mod(r, .2);
  return r + (m < .1 ? m : .2 - m) * 3.;
}

// From the eye through the near plane onto a cone between the near plane and the middle of the far one, and back through the middle.
// See https://www.geometrictools.com/Documentation/IntersectionLineCone.pdf.
vec2 on_cone(vec2 at)
{
  float far = u[0].x, eye = u[0].y;
  vec3 axis = vec3(0., 0., -1.);
  float wide = u[0].z + abs(eye);
  float angle = atan(sqrt(wide * wide + 1.) / (far - 1.));
  vec3 origin = vec3(eye, 0., 0.);
  vec3 ray = normalize(vec3(at, 1.));
  vec3 m = axis * axis - cos(angle) * cos(angle);
  vec3 delta = origin - vec3(0., 0., far);
  float a = dot(m, ray * ray);
  float b = 2. * dot(m, ray * delta);
  float c = dot(m, delta * delta);
  float d = sqrt(b * b - 4. * a * c);
  float t0 = (-b - d) / (2. * a);
  float t1 = (-b + d) / (2. * a);
  // Behind the near plane or beyond the far one it is the other crossing.
  float t = t0 < 0. || dot(axis, origin + t0 * ray - vec3(0., 0., far)) < 0. ? t1 : t0;
  vec3 hit = origin + t * ray;
  return hit.xy / hit.z;
}

void main()
{
  float width = u[0].w;
  vec2 at = device * vec2(u[0].z, 1.);
  // An eye in the middle sees every point where it is.
  if (u[0].y != 0.) at = on_cone(at);
  float radius = length(at);
  float angle = at.x != 0. && at.y != 0. ? degrees(atan(at.y, at.x)) : 0.;
  float turn = mod(angle - width * u[1].y - 2. * width * bent(radius), width);
  float v = turn < width / 2. ? 0. : 1.;
  // The edges of the arms are soft, more so in the middle.
  float t = .2 + 2. * (1. - pow(min(1., radius), .4));
  if (turn > width / 2. - t && turn < width / 2. + t) v = (turn - width / 2. + t) / (2. * t);
  if (turn < t) v = 1. - (turn + t) / (2. * t);
  if (turn > width - t) v = 1. - (turn - width + t) / (2. * t);
  gl_FragColor = mix((u[2] + u[3]) / 2., mix(u[2], u[3], v), clamp(radius * 1024. / (360. / width), 0., 1.));
}
)";

}  // namespace render::shaders
