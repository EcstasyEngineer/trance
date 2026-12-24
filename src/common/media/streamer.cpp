#include <common/media/streamer.h>
#include <common/media/image.h>
#include <common/util.h>
#include <algorithm>
#include <cstring>
#include <iostream>
#include <thread>

#pragma warning(push, 0)
#include <gif_lib.h>
#pragma warning(pop)

// Largest GIF canvas we will allocate a pixel buffer for; a corrupt header can
// report absurd dimensions that overflow or exhaust memory.
static const int gif_max_dimension = 16384;

namespace
{
  std::shared_ptr<uint8_t> new_pixels(std::size_t width, std::size_t height)
  {
    return {new uint8_t[width * height * 4], std::default_delete<uint8_t[]>{}};
  }

  // Fixed-point colour values with this many fractional bits.
  const int kFixedShift = 20;

  constexpr int32_t to_fixed(double value)
  {
    return int32_t(value * (1 << kFixedShift) + .5);
  }

  inline uint32_t from_fixed(int32_t value)
  {
    return uint32_t(std::max(0, std::min(255, value >> kFixedShift)));
  }

  // Converts I420 (YUV with NxN Y-plane and (N/2)x(N/2) U- and V-planes) to RGBA, in
  // fixed point: this runs on every pixel of every video frame.
  std::shared_ptr<const uint8_t> i420_to_rgba(const vpx_image_t& image)
  {
    constexpr int32_t y_scale = to_fixed(1.164);
    constexpr int32_t r_v = to_fixed(1.596);
    constexpr int32_t g_u = to_fixed(.391);
    constexpr int32_t g_v = to_fixed(.813);
    constexpr int32_t b_u = to_fixed(2.017);
    // The compiler turns the loops below into vector code, which needs the chroma spread to
    // full width first and each pixel written as one word.
    const uint32_t width = image.d_w;
    const uint32_t height = image.d_h;
    auto pixels = new_pixels(width, height);
    std::vector<int32_t> chroma(std::size_t(width + 1) * 3);
    int32_t* r = chroma.data();
    int32_t* g = r + width + 1;
    int32_t* b = g + width + 1;
    for (uint32_t y = 0; y < height; ++y) {
      const auto row = [&](int plane, uint32_t line) {
        return image.planes[plane] + std::ptrdiff_t(line) * image.stride[plane];
      };
      if (y % 2 == 0) {
        const uint8_t* u_row = row(VPX_PLANE_U, y / 2);
        const uint8_t* v_row = row(VPX_PLANE_V, y / 2);
        for (uint32_t x = 0; x < (width + 1) / 2; ++x) {
          const int32_t u = u_row[x] - 128;
          const int32_t v = v_row[x] - 128;
          r[2 * x] = r[2 * x + 1] = r_v * v;
          g[2 * x] = g[2 * x + 1] = -g_u * u - g_v * v;
          b[2 * x] = b[2 * x + 1] = b_u * u;
        }
      }
      const uint8_t* luma = row(VPX_PLANE_Y, y);
      auto* out = reinterpret_cast<uint32_t*>(pixels.get()) + std::size_t(y) * width;
      for (uint32_t x = 0; x < width; ++x) {
        const int32_t l = y_scale * (luma[x] - 16);
        out[x] = from_fixed(l + r[x]) | from_fixed(l + g[x]) << 8 | from_fixed(l + b[x]) << 16 |
            0xff000000u;
      }
    }
    return pixels;
  }
}

GifStreamer::GifStreamer(const std::string& path) : _path{path}
{
  int error_code = 0;
  _gif = DGifOpenFileName(path.c_str(), &error_code);
  if (!_gif) {
    std::cerr << "couldn't load " << path << ": " << GifErrorString(error_code) << std::endl;
    return;
  }
  if (_gif->SWidth <= 0 || _gif->SHeight <= 0 || _gif->SWidth > gif_max_dimension ||
      _gif->SHeight > gif_max_dimension) {
    std::cerr << "couldn't load " << path << ": bad dimensions " << _gif->SWidth << "x"
              << _gif->SHeight << std::endl;
    return;
  }
  // The first frame is read up front so that a file with nothing playable in it is
  // reported as a failure rather than as an empty animation.
  if (!read_frame()) {
    std::cerr << "couldn't load " << path << ": "
              << (_gif->Error ? GifErrorString(_gif->Error) : "no frames") << std::endl;
    return;
  }
  _pixels.reset(new uint32_t[_gif->SWidth * _gif->SHeight]);
  _success = true;
}

GifStreamer::~GifStreamer()
{
  if (_gif) {
    int error_code = 0;
    if (DGifCloseFile(_gif, &error_code) != GIF_OK) {
      std::cerr << "couldn't close " << _path << ": " << GifErrorString(error_code) << std::endl;
    }
  }
}

bool GifStreamer::success() const
{
  return _success;
}

// Decodes the next frame into _raster. One at a time: a long GIF held fully decoded is
// hundreds of megabytes, and decoding it in one go stalls the loader thread.
bool GifStreamer::read_frame()
{
  _frame_ready = false;
  _transparent = -1;
  _dispose_to_background = false;
  int delay_time = 0;
  GifRecordType record;
  while (DGifGetRecordType(_gif, &record) == GIF_OK) {
    if (record == EXTENSION_RECORD_TYPE) {
      int code = 0;
      GifByteType* data = nullptr;
      if (DGifGetExtension(_gif, &code, &data) != GIF_OK) {
        return false;
      }
      while (data) {
        // Data is length-prefixed.
        // Delay time in hundredths of a second, from this frame's graphics-control block.
        // (This used to be parsed and then discarded -- "it messes with the rhythm" --
        // which left every animation playing at one fixed rate the player chose: a 50fps
        // GIF ran in slow motion and a 5fps one raced. A GIF's timing is part of the GIF;
        // the rhythm the visuals impose is the rate at which whole animations are swapped,
        // not the rate at which one animation's own frames advance.)
        if (code == GRAPHICS_EXT_FUNC_CODE && data[0] >= 4) {
          _transparent = data[1] & 1 ? data[4] : -1;
          _dispose_to_background |= ((data[1] >> 2) & 7) == 2;
          delay_time = data[2] + (data[3] << 8);
        }
        if (DGifGetExtensionNext(_gif, &data) != GIF_OK) {
          return false;
        }
      }
      continue;
    }
    if (record != IMAGE_DESC_RECORD_TYPE) {
      return false;
    }
    if (DGifGetImageDesc(_gif) != GIF_OK) {
      return false;
    }
    const auto& frame = _gif->Image;
    if (frame.Width <= 0 || frame.Height <= 0 || frame.Width > gif_max_dimension ||
        frame.Height > gif_max_dimension) {
      return false;
    }
    _raster.resize(std::size_t(frame.Width) * frame.Height);
    static const int first[] = {0, 4, 2, 1};
    static const int step[] = {8, 8, 4, 2};
    const int passes = frame.Interlace ? 4 : 1;
    for (int pass = 0; pass < passes; ++pass) {
      for (int y = frame.Interlace ? first[pass] : 0; y < frame.Height;
           y += frame.Interlace ? step[pass] : 1) {
        if (DGifGetLine(_gif, _raster.data() + std::size_t(y) * frame.Width, frame.Width) !=
            GIF_OK) {
          return false;
        }
      }
    }
    // 0 (and the legacy 1) mean "as fast as possible", which every real decoder renders as
    // 100ms rather than a busy loop -- browsers have clamped it that way since Netscape,
    // and a huge number of GIFs in the wild are authored against that behaviour.
    _next_frame_delay = delay_time > 1 ? delay_time / 100.f : 0.1f;
    _frame_ready = true;
    return true;
  }
  return false;
}

Image GifStreamer::next_frame()
{
  if (!success() || !_frame_ready) {
    return {};
  }
  const std::size_t size = std::size_t(_gif->SWidth) * _gif->SHeight;
  if (!_started || _dispose_to_background) {
    std::fill_n(_pixels.get(), size, uint32_t(_gif->SBackGroundColor));
  }
  _started = true;
  _frame_delay = _next_frame_delay;

  const auto& frame = _gif->Image;
  auto map = frame.ColorMap ? frame.ColorMap : _gif->SColorMap;

  auto fw = frame.Width;
  auto fh = frame.Height;
  auto fl = frame.Left;
  auto ft = frame.Top;

  // A malformed GIF can omit the colour map, or place a frame partly outside the logical
  // screen; either would otherwise deref null or write past _pixels. Bail (and clamp
  // below) instead of crashing.
  if (!map || !map->Colors || map->ColorCount <= 0) {
    return {};
  }

  for (int y = 0; y < fh && ft + y < _gif->SHeight; ++y) {
    if (ft + y < 0) {
      continue;
    }
    for (int x = 0; x < fw && fl + x < _gif->SWidth; ++x) {
      if (fl + x < 0) {
        continue;
      }
      uint8_t byte = _raster[x + std::size_t(y) * fw];
      if (byte == _transparent) {
        continue;
      }
      if (byte >= map->ColorCount) {
        continue;
      }
      const auto& c = map->Colors[byte];
      _pixels[fl + x + (ft + y) * _gif->SWidth] =
          c.Red | (c.Green << 8) | (c.Blue << 16) | (0xff << 24);
    }
  }

  auto pixels = new_pixels(_gif->SWidth, _gif->SHeight);
  std::memcpy(pixels.get(), _pixels.get(), size * sizeof(uint32_t));
  read_frame();
  return {static_cast<std::uint32_t>(_gif->SWidth), static_cast<std::uint32_t>(_gif->SHeight),
          std::move(pixels)};
}

WebmStreamer::WebmStreamer(const std::string& path) : _path{path}, _codec{}
{
  if (_reader.Open(path.c_str())) {
    std::cerr << "couldn't open " << path << std::endl;
    return;
  }

  long long pos = 0;
  mkvparser::EBMLHeader ebmlHeader;
  ebmlHeader.Parse(&_reader, pos);

  mkvparser::Segment* segment_tmp;
  if (mkvparser::Segment::CreateInstance(&_reader, pos, segment_tmp)) {
    std::cerr << "couldn't load " << path << ": segment create failed" << std::endl;
    return;
  }

  _segment.reset(segment_tmp);
  if (_segment->Load() < 0) {
    std::cerr << "couldn't load " << path << ": segment load failed" << std::endl;
    return;
  }

  bool vp9 = false;
  for (unsigned long i = 0; i < _segment->GetTracks()->GetTracksCount(); ++i) {
    const auto& track = _segment->GetTracks()->GetTrackByIndex(i);
    if (track && track->GetType() == mkvparser::Track::kVideo) {
      std::string codec{track->GetCodecId()};
      if (codec.find("VP8") != std::string::npos) {
        _video_track = (const mkvparser::VideoTrack*) track;
        break;
      }
      if (codec.find("VP9") != std::string::npos) {
        vp9 = true;
        _video_track = (const mkvparser::VideoTrack*) track;
        break;
      }
    }
  }

  if (!_video_track) {
    std::cerr << "couldn't load " << path << ": no video track found" << std::endl;
    return;
  }

  // Large videos are encoded in tiles, which decode in parallel.
  vpx_codec_dec_cfg_t config{};
  config.threads = std::max(1u, std::min(4u, std::thread::hardware_concurrency() / 2));
  if (vpx_codec_dec_init(&_codec, vp9 ? vpx_codec_vp9_dx() : vpx_codec_vp8_dx(), &config, 0)) {
    codec_error("initialising codec");
    return;
  }

  // Playback rate, in preference order. Both of these are constant for the track and
  // known here, which is worth having over the per-block timestamp fallback in
  // next_frame(): that one is only correct from the second frame on.
  if (auto default_duration_ns = _video_track->GetDefaultDuration()) {
    _frame_delay = static_cast<float>(default_duration_ns) / 1e9f;
    _fixed_frame_delay = true;
  } else if (auto rate = _video_track->GetFrameRate(); rate > 0.0) {
    _frame_delay = static_cast<float>(1.0 / rate);
    _fixed_frame_delay = true;
  }
  // A nonsense declared rate (a muxer writing 0 or a duration of days) is worse than no
  // rate at all: it would freeze one frame on screen or spin the decoder. Fall back.
  if (_fixed_frame_delay && (_frame_delay < 1.f / 240.f || _frame_delay > 2.f)) {
    _frame_delay = kDefaultFrameDelaySeconds;
    _fixed_frame_delay = false;
  }

  _success = true;
  return;
}

WebmStreamer::~WebmStreamer()
{
  if (_success && vpx_codec_destroy(&_codec)) {
    codec_error("destroying codec");
  }
}

bool WebmStreamer::success() const
{
  return _success;
}

Image WebmStreamer::next_frame()
{
  if (!_success) {
    return {};
  }
  if (!_cluster_eos && !_cluster) {
    _cluster = _segment->GetFirst();
  }

  bool block_eos = false;
  while (true) {
    if (_cluster_eos || _cluster->EOS()) {
      return {};
    }

    if (!block_eos && !_block) {
      if (_cluster->GetFirst(_block) < 0) {
        std::cerr << "couldn't load " << _path << ": couldn't parse first block of cluster"
                  << std::endl;
        _success = false;
        return {};
      }
      _block_index = -1;
    }
    if (block_eos || _block->EOS()) {
      block_eos = false;
      _cluster = _segment->GetNext(_cluster);
      if (!_cluster) {
        _cluster_eos = true;
      }
      _block = nullptr;
      continue;
    }

    if (_block_index < 0) {
      _block_index = 0;
      _iterating = false;
      _it = nullptr;
    }
    if (_block->GetBlock()->GetTrackNumber() != _video_track->GetNumber() ||
        _block_index >= _block->GetBlock()->GetFrameCount()) {
      if (_cluster->GetNext(_block, _block) < 0) {
        std::cerr << "couldn't load " << _path << ": couldn't parse next block of cluster"
                  << std::endl;
        _success = false;
        return {};
      }
      if (!_block) {
        block_eos = true;
      }
      _block_index = -1;
      continue;
    }

    if (!_iterating) {
      auto& frame = _block->GetBlock()->GetFrame(_block_index);
      _data.reset(new uint8_t[frame.len]);
      _reader.Read(frame.pos, frame.len, _data.get());

      if (vpx_codec_decode(&_codec, _data.get(), frame.len, nullptr, 0)) {
        codec_error("decoding frame");
        _success = false;
        return {};
      }
      _iterating = true;
      _image = vpx_codec_get_frame(&_codec, &_it);
    }
    if (!_image) {
      ++_block_index;
      _iterating = false;
      _it = nullptr;
      continue;
    }

    // No declared rate: time the frames off their own block timestamps. The gap is only
    // knowable once the NEXT block arrives, so what lands here is the previous interval
    // applied to the current frame -- exact for constant-rate video (which webm-from-a-
    // -video-file overwhelmingly is) and one frame stale otherwise. The first frame has
    // no predecessor and keeps the default.
    if (!_fixed_frame_delay) {
      const long long time_ns = _block->GetBlock()->GetTime(_cluster);
      if (_prev_block_time_ns >= 0 && time_ns > _prev_block_time_ns) {
        const float gap = static_cast<float>(time_ns - _prev_block_time_ns) / 1e9f;
        // Same sanity window as the declared-rate check: a seek-sized gap between blocks
        // must not park one frame on screen for a minute.
        if (gap >= 1.f / 240.f && gap <= 2.f) {
          _frame_delay = gap;
        }
      }
      if (time_ns >= 0) {
        _prev_block_time_ns = time_ns;
      }
    }
    break;
  }

  const auto w = _image->d_w;
  const auto h = _image->d_h;
  auto pixels = i420_to_rgba(*_image);

  _image = vpx_codec_get_frame(&_codec, &_it);
  return {w, h, std::move(pixels)};
}

void WebmStreamer::codec_error(const std::string& error)
{
  auto detail = vpx_codec_error_detail(&_codec);
  std::cerr << "couldn't load " << _path << ": " << error << ": " << vpx_codec_error(&_codec);
  if (detail) {
    std::cerr << ": " << detail;
  }
  std::cerr << std::endl;
};

bool is_gif_animated(const std::string& path)
{
  int error_code = 0;
  GifFileType* gif = DGifOpenFileName(path.c_str(), &error_code);
  if (!gif) {
    std::cerr << "couldn't load " << path << ": " << GifErrorString(error_code) << std::endl;
    return false;
  }
  int frames = 0;
  if (DGifSlurp(gif) != GIF_OK) {
    std::cerr << "couldn't slurp " << path << ": " << GifErrorString(gif->Error) << std::endl;
  } else {
    frames = gif->ImageCount;
  }
  if (DGifCloseFile(gif, &error_code) != GIF_OK) {
    std::cerr << "couldn't close " << path << ": " << GifErrorString(error_code) << std::endl;
  }
  return frames > 0;
}

std::unique_ptr<Streamer> load_animation(const std::string& path)
{
  if (ext_is(path, "gif")) {
    return std::unique_ptr<Streamer>{new GifStreamer(path)};
  }
  if (ext_is(path, "webm")) {
    return std::unique_ptr<Streamer>{new WebmStreamer(path)};
  }
  return {};
}