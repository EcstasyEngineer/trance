// WASAPI shared-mode, event-driven output.
#include <windows.h>

#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <cstring>
#include <string>

#include "core/clock.h"
#include "sound/feed.h"

namespace sound {

namespace {

using Microsoft::WRL::ComPtr;

// Event-driven, with Windows converting our stereo float to whatever channel layout and format the device mixes. The rate is already the
// device's own, so its resampler stays idle.
constexpr DWORD FLAGS = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
// 60 ms in units of 100 ns: the most a change lags, and how long the audio thread itself may be held up.
constexpr REFERENCE_TIME BUFFER = 600'000;

class Device final : public Output {
public:
    explicit Device(Line& line) : line_(line) {}

    Lost open(std::uint32_t& rate, std::uint32_t& frames) override {
        const HRESULT hr = begin(rate, frames);
        if (SUCCEEDED(hr)) return {};
        close();
        return {static_cast<std::int32_t>(hr)};
    }
    Lost start() override { return lost(client_->Start()); }
    bool wait() override { return WaitForSingleObject(event_, 1000) == WAIT_OBJECT_0; }
    Lost queued(std::uint32_t& frames) override { return lost(client_->GetCurrentPadding(&frames)); }
    Lost put(std::span<const float> samples) override {
        const auto n = static_cast<UINT32>(samples.size() / 2);
        BYTE* to = nullptr;
        if (const Lost l = lost(render_->GetBuffer(n, &to))) return l;
        std::memcpy(to, samples.data(), samples.size_bytes());
        return lost(render_->ReleaseBuffer(n, 0));
    }
    // One that cannot be read counts as moved.
    bool moved() override {
        std::wstring now;
        ComPtr<IMMDevice> device;
        return FAILED(enumerator_->GetDefaultAudioEndpoint(eRender, eConsole, &device)) || FAILED(name(device.Get(), now)) || now != id_;
    }
    void close() override {
        if (client_) client_->Stop();
        render_.Reset();
        client_.Reset();
        enumerator_.Reset();
        if (event_) CloseHandle(event_);
        event_ = nullptr;
    }
    std::uint64_t now() override { return core::now_ns(); }
    void rest(std::uint32_t ms) override { line_.rest(ms); }

private:
    static Lost lost(HRESULT hr) { return {FAILED(hr) ? static_cast<std::int32_t>(hr) : 0}; }

    static HRESULT name(IMMDevice* device, std::wstring& id) {
        wchar_t* text = nullptr;
        const HRESULT hr = device->GetId(&text);
        if (FAILED(hr)) return hr;
        id = text;
        CoTaskMemFree(text);
        return S_OK;
    }

    HRESULT begin(std::uint32_t& rate, std::uint32_t& frames) {
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator_));
        if (FAILED(hr)) return hr;
        ComPtr<IMMDevice> device;
        if (FAILED(hr = enumerator_->GetDefaultAudioEndpoint(eRender, eConsole, &device))) return hr;
        if (FAILED(hr = name(device.Get(), id_))) return hr;
        if (FAILED(hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client_))) return hr;
        WAVEFORMATEX* mix = nullptr;
        if (FAILED(hr = client_->GetMixFormat(&mix))) return hr;
        rate = mix->nSamplesPerSec;
        CoTaskMemFree(mix);
        const WAVEFORMATEX format{WAVE_FORMAT_IEEE_FLOAT, 2, rate, rate * 8, 8, 32, 0};
        if (FAILED(hr = client_->Initialize(AUDCLNT_SHAREMODE_SHARED, FLAGS, BUFFER, 0, &format, nullptr))) return hr;
        event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!event_) return -1;
        if (FAILED(hr = client_->SetEventHandle(event_))) return hr;
        if (FAILED(hr = client_->GetBufferSize(&frames))) return hr;
        return client_->GetService(IID_PPV_ARGS(&render_));
    }

    Line& line_;
    ComPtr<IMMDeviceEnumerator> enumerator_;
    ComPtr<IAudioClient> client_;
    ComPtr<IAudioRenderClient> render_;
    HANDLE event_ = nullptr;
    std::wstring id_;
};

}  // namespace

void feed(Line& line) {
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    DWORD task = 0;
    const HANDLE boost = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
    {
        Device device(line);
        keep_playing(line, device);
    }
    if (boost) AvRevertMmThreadCharacteristics(boost);
    if (com) CoUninitialize();
}

}  // namespace sound
