// Clips for the menus, by the decoders that the show has: `menu::Options::plays`.
#pragma once

#include <Windows.h>

#include <algorithm>

#include "media/media.h"
#include "menu/menu.h"
#include "webm/webm.h"

namespace trance {

class Moving final : public menu::Moving {
public:
    static std::unique_ptr<menu::Moving> open(const std::string& path, std::string& why) {
        auto m = std::unique_ptr<Moving>(new Moving);
        std::wstring name(path.size() + 1, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, name.data(), static_cast<int>(name.size()));
        m->file_ = CreateFileW(name.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        LARGE_INTEGER size{};
        if (m->file_ == INVALID_HANDLE_VALUE || !GetFileSizeEx(m->file_, &size)) return why = "It cannot be read.", nullptr;
        m->fetch_ = [at = m->file_](std::uint64_t from, std::size_t len, std::uint8_t* to) {
            while (len) {
                OVERLAPPED o{.Offset = static_cast<DWORD>(from), .OffsetHigh = static_cast<DWORD>(from >> 32)};
                DWORD got = 0;
                if (!ReadFile(at, to, static_cast<DWORD>(std::min<std::size_t>(len, 1u << 30)), &got, &o) || !got) return false;
                from += got, to += got, len -= got;
            }
            return true;
        };
        const auto bytes = static_cast<std::uint64_t>(size.QuadPart);
        media::Error e;
        m->gif_ = media::Gif::open(bytes, {.side = [](std::uint32_t, std::uint32_t) { return SIDE; }, .memory = MEMORY}, m->fetch_, e);
        if (m->gif_) return m;
        webm::Fault fault{};
        m->film_ = webm::Film::open(bytes, SIDE, MEMORY, m->fetch_, fault);
        if (m->film_) return m;
        return why = std::string("It ") + webm::text(fault) + ".", nullptr;
    }
    ~Moving() override {
        if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
    }

    bool next(menu::Still& out, float& seconds) override {
        // At the end it begins again, unless there was nothing before it.
        for (int i = 0; i < 2; ++i) {
            if (gif_) {
                if (gif_->next(fetch_)) {
                    out = {gif_->width(), gif_->height(), {gif_->rgba(), gif_->rgba() + std::size_t{gif_->width()} * gif_->height() * 4}, {}};
                    seconds = gif_->delay();
                    return true;
                }
                gif_->reset();
            } else {
                webm::Frame f;
                webm::Fault why{};
                if (film_->next(sheet_, f, fetch_, why)) {
                    colour(f, out);
                    seconds = f.delay;
                    return true;
                }
                if (why != webm::Fault::None) return out.why = std::string("It ") + webm::text(why) + ".", false;
                film_->reset();
            }
        }
        return out.why = "Nothing in it can be shown.", false;
    }

private:
    static constexpr std::uint32_t SIDE = 480;
    static constexpr std::size_t MEMORY = std::size_t{256} << 20;
    Moving() = default;

    // What the renderer's shader does with a sheet of planes.
    void colour(const webm::Frame& f, menu::Still& out) const {
        const std::uint32_t w = f.picture.width, h = f.picture.height;
        const std::size_t across = core::texels_across(f.picture, f.layout);
        const core::Colours& c = f.colours;
        const std::uint8_t* const y = sheet_.data();
        const std::uint8_t* const uv = y + across * h;
        const std::uint8_t* const alpha = f.layout == core::Layout::PlanesAlpha ? uv + across * ((h + 1) / 2) : nullptr;
        out.w = w, out.h = h;
        out.rgba.resize(std::size_t{4} * w * h);
        std::uint8_t* to = out.rgba.data();
        for (std::uint32_t row = 0; row < h; ++row) {
            const std::uint8_t *ys = y + across * row, *us = uv + across * (row / 2), *vs = us + across / 2;
            for (std::uint32_t x = 0; x < w; ++x, to += 4) {
                const float l = (static_cast<float>(ys[x]) - c.black * 255) * c.y, u = static_cast<float>(us[x / 2]) - 128, v = static_cast<float>(vs[x / 2]) - 128;
                const auto put = [](float part) { return static_cast<std::uint8_t>(std::clamp(part + 0.5f, 0.0f, 255.0f)); };
                to[0] = put(l + c.rv * v);
                to[1] = put(l + c.gu * u + c.gv * v);
                to[2] = put(l + c.bu * u);
                to[3] = alpha ? alpha[across * row + x] : 255;
            }
        }
    }

    HANDLE file_ = INVALID_HANDLE_VALUE;
    media::Fetch fetch_;
    std::optional<media::Gif> gif_;
    std::unique_ptr<webm::Film> film_;
    media::Buffer sheet_;
};

}  // namespace trance
