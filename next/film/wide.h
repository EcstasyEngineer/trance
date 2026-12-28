// Paths for Windows, which are UTF-8 everywhere else.
#pragma once

#include <windows.h>

#include <string>
#include <string_view>

namespace film {

inline std::wstring wide(std::string_view s) {
    std::wstring out(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), static_cast<int>(out.size()));
    return out;
}

inline std::string narrow(std::wstring_view s) {
    std::string out(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), static_cast<int>(out.size()), nullptr, nullptr);
    return out;
}

// Also one longer than the 260 letters that Windows takes without being told.
inline std::wstring wide_path(std::string_view s) {
    std::wstring w = wide(s);
    if (w.size() < 240 || w.starts_with(L"\\\\?\\")) return w;
    std::wstring full(GetFullPathNameW(w.c_str(), 0, nullptr, nullptr), L'\0');
    full.resize(GetFullPathNameW(w.c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr));
    return full.starts_with(L"\\\\") ? L"\\\\?\\UNC" + full.substr(1) : L"\\\\?\\" + full;
}

}  // namespace film
