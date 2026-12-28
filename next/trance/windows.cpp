#include "trance/windows.h"

#include <avrt.h>

#include <algorithm>

#include "show/disk.h"

namespace trance {

std::string whole_path(std::string_view path) {
    // PowerShell completes a folder as 'C:\my shows\', and then hands over a quote in place of its last backslash.
    std::string plain(path);
    std::erase(plain, '"');
    if (plain.empty()) plain = ".";
    std::wstring w(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, plain.data(), static_cast<int>(plain.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, plain.data(), static_cast<int>(plain.size()), w.data(), static_cast<int>(w.size()));
    std::wstring full(32768, L'\0');
    const DWORD n = GetFullPathNameW(w.c_str(), 32768, full.data(), nullptr);
    if (!n || n >= 32768) return plain;
    full.resize(n);
    std::string out;
    return show::narrow(full, out) ? out : plain;
}

void complain(std::string_view why) {
    std::wstring w(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, why.data(), static_cast<int>(why.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, why.data(), static_cast<int>(why.size()), w.data(), static_cast<int>(w.size()));
    MessageBoxW(nullptr, w.c_str(), L"trance", MB_ICONERROR | MB_SETFOREGROUND);
}

Hurry::Hurry() {
    // The graphics driver has a thread of its own in here, and showing a picture waits for it. Under a full load that one was kept waiting
    // for a fifth of a second at a time, however urgent this thread was.
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
    DWORD index = 0;
    entry_ = AvSetMmThreadCharacteristicsW(L"Games", &index);
    // Without that service the thread is at least above the ordinary ones.
    if (!entry_ || !AvSetMmThreadPriority(entry_, AVRT_PRIORITY_HIGH)) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
}

Hurry::~Hurry() {
    if (entry_) AvRevertMmThreadCharacteristics(entry_);
}

Nap::Nap() : timer_(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS)) {
    // Before Windows 10 1803 there are only ordinary ones.
    if (!timer_) timer_ = CreateWaitableTimerW(nullptr, FALSE, nullptr);
}

Nap::~Nap() { CloseHandle(timer_); }

void Nap::sleep(std::uint64_t ns) {
    LARGE_INTEGER due;
    due.QuadPart = -static_cast<LONGLONG>(ns / 100);
    if (due.QuadPart && SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer_, INFINITE);
}

void wait(std::initializer_list<void*> events, std::uint32_t ms, bool messages) {
    HANDLE all[8];
    DWORD n = 0;
    for (void* e : events) {
        if (e && n < 8) all[n++] = e;
    }
    if (messages) {
        MsgWaitForMultipleObjectsEx(n, all, ms, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    } else if (n) {
        WaitForMultipleObjects(n, all, FALSE, ms);
    } else {
        Sleep(ms);
    }
}

}  // namespace trance
