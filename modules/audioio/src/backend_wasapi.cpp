#include "backend.hpp"

#include "pcm_convert.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX  // keep std::min/std::max usable; windows.h macros break them
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "ole32.lib")

namespace oa {
namespace audioio {
namespace {

class ComInit {
 public:
  ComInit() {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    // S_OK: we own a new init and must CoUninitialize.
    // S_FALSE: apartment already initialized — do not unbalance.
    // Other failures: leave uninitialized.
    if (hr == S_OK) {
      owned_ = true;
      ok_ = true;
    } else if (hr == S_FALSE) {
      ok_ = true;
    } else {
      ok_ = SUCCEEDED(hr);
    }
  }
  ~ComInit() {
    if (owned_) {
      CoUninitialize();
    }
  }
  bool ok() const { return ok_; }

 private:
  bool ok_ = false;
  bool owned_ = false;
};

class WasapiBackend final : public DeviceBackend {
 public:
  const char* name() const override { return "wasapi"; }

  Status open(BackendKind kind, const AudioFormat& format, int /*device_index*/) override {
    close();
    com_ = std::unique_ptr<ComInit>(new ComInit());
    if (!com_->ok()) {
      // Already initialized on another apartment — continue.
    }

    IMMDeviceEnumerator* enumerator = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator),
                                  reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr) || !enumerator) {
      return Status::error(StatusCode::IoError, "wasapi: CoCreateInstance MMDeviceEnumerator failed");
    }

    const EDataFlow flow = (kind == BackendKind::Playback) ? eRender : eCapture;
    IMMDevice* device = nullptr;
    hr = enumerator->GetDefaultAudioEndpoint(flow, eConsole, &device);
    enumerator->Release();
    if (FAILED(hr) || !device) {
      return Status::error(StatusCode::IoError, "wasapi: GetDefaultAudioEndpoint failed");
    }

    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                          reinterpret_cast<void**>(&client_));
    device->Release();
    if (FAILED(hr) || !client_) {
      return Status::error(StatusCode::IoError, "wasapi: Activate IAudioClient failed");
    }

    WAVEFORMATEX fmt{};
    fmt.wFormatTag = WAVE_FORMAT_PCM;
    fmt.nChannels = static_cast<WORD>(format.num_channels);
    fmt.nSamplesPerSec = static_cast<DWORD>(format.sample_rate);
    fmt.wBitsPerSample = 16;
    fmt.nBlockAlign = static_cast<WORD>(fmt.nChannels * fmt.wBitsPerSample / 8);
    fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;
    fmt.cbSize = 0;

    const REFERENCE_TIME buffer_duration = 5000000;  // 0.5s in 100-ns units
    hr = client_->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, buffer_duration, 0, &fmt, nullptr);
    if (FAILED(hr)) {
      close();
      return Status::error(StatusCode::IoError, "wasapi: IAudioClient::Initialize failed");
    }

    hr = client_->GetBufferSize(&buffer_frames_);
    if (FAILED(hr)) {
      close();
      return Status::error(StatusCode::IoError, "wasapi: GetBufferSize failed");
    }

    if (kind == BackendKind::Playback) {
      hr = client_->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&render_));
    } else {
      hr = client_->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&capture_));
    }
    if (FAILED(hr)) {
      close();
      return Status::error(StatusCode::IoError, "wasapi: GetService failed");
    }

    hr = client_->Start();
    if (FAILED(hr)) {
      close();
      return Status::error(StatusCode::IoError, "wasapi: Start failed");
    }

    format_ = format;
    kind_ = kind;
    open_ = true;
    return Status::OK();
  }

  void close() override {
    if (client_) {
      client_->Stop();
    }
    if (render_) {
      render_->Release();
      render_ = nullptr;
    }
    if (capture_) {
      capture_->Release();
      capture_ = nullptr;
    }
    if (client_) {
      client_->Release();
      client_ = nullptr;
    }
    com_.reset();
    pending_.clear();
    open_ = false;
    buffer_frames_ = 0;
  }

  bool is_open() const override { return open_; }

  Status write(const float* interleaved, int frames, int channels) override {
    if (!open_ || !render_ || kind_ != BackendKind::Playback) {
      return Status::error(StatusCode::IoError, "wasapi: not open for playback");
    }

    int remaining = frames;
    const float* src = interleaved;
    while (remaining > 0) {
      UINT32 padding = 0;
      client_->GetCurrentPadding(&padding);
      const int avail = static_cast<int>(buffer_frames_ - padding);
      if (avail <= 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        continue;
      }
      const int chunk = std::min(remaining, avail);
      BYTE* data = nullptr;
      HRESULT hr = render_->GetBuffer(static_cast<UINT32>(chunk), &data);
      if (FAILED(hr) || !data) {
        return Status::error(StatusCode::IoError, "wasapi: GetBuffer failed");
      }
      auto* dst = reinterpret_cast<std::int16_t*>(data);
      float_to_s16(src, dst, static_cast<std::size_t>(chunk) * channels);
      hr = render_->ReleaseBuffer(static_cast<UINT32>(chunk), 0);
      if (FAILED(hr)) {
        return Status::error(StatusCode::IoError, "wasapi: ReleaseBuffer failed");
      }
      src += chunk * channels;
      remaining -= chunk;
    }
    return Status::OK();
  }

  Status read(float* interleaved, int frames, int channels, int* got_frames) override {
    if (!open_ || !capture_ || kind_ != BackendKind::Capture) {
      return Status::error(StatusCode::IoError, "wasapi: not open for capture");
    }

    // Drain any leftover samples from a previous packet before asking WASAPI again.
    int filled = 0;
    if (!pending_.empty()) {
      const int pending_frames = static_cast<int>(pending_.size() / static_cast<std::size_t>(channels));
      const int take = std::min(pending_frames, frames);
      std::copy(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(take) * channels,
                interleaved);
      pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(take) * channels);
      filled += take;
    }

    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (filled < frames && std::chrono::steady_clock::now() < deadline) {
      UINT32 packet = 0;
      HRESULT hr = capture_->GetNextPacketSize(&packet);
      if (FAILED(hr)) {
        return Status::error(StatusCode::IoError, "wasapi: GetNextPacketSize failed");
      }
      if (packet == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        continue;
      }

      BYTE* data = nullptr;
      UINT32 frames_available = 0;
      DWORD flags = 0;
      hr = capture_->GetBuffer(&data, &frames_available, &flags, nullptr, nullptr);
      if (FAILED(hr)) {
        return Status::error(StatusCode::IoError, "wasapi: GetBuffer failed");
      }

      std::vector<float> packet_f(static_cast<std::size_t>(frames_available) * channels, 0.f);
      if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && data) {
        s16_to_float(reinterpret_cast<const std::int16_t*>(data), packet_f.data(),
                     packet_f.size());
      }
      // Always release the full packet; keep unread samples in pending_.
      capture_->ReleaseBuffer(frames_available);

      const int need = frames - filled;
      const int take = std::min(static_cast<int>(frames_available), need);
      std::copy(packet_f.begin(), packet_f.begin() + static_cast<std::ptrdiff_t>(take) * channels,
                interleaved + filled * channels);
      if (take < static_cast<int>(frames_available)) {
        pending_.assign(packet_f.begin() + static_cast<std::ptrdiff_t>(take) * channels,
                        packet_f.end());
      }
      filled += take;
    }

    if (got_frames) {
      *got_frames = filled;
    }
    if (filled <= 0) {
      return Status::error(StatusCode::IoError, "wasapi: capture timeout");
    }
    return Status::OK();
  }

  Status drain() override {
    if (!open_ || !client_) {
      return Status::error(StatusCode::IoError, "wasapi: not open");
    }
    for (int i = 0; i < 2000; ++i) {
      UINT32 padding = 0;
      client_->GetCurrentPadding(&padding);
      if (padding == 0) {
        return Status::OK();
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return Status::OK();
  }

 private:
  std::unique_ptr<ComInit> com_;
  IAudioClient* client_ = nullptr;
  IAudioRenderClient* render_ = nullptr;
  IAudioCaptureClient* capture_ = nullptr;
  UINT32 buffer_frames_ = 0;
  AudioFormat format_{};
  BackendKind kind_ = BackendKind::Playback;
  bool open_ = false;
  std::vector<float> pending_;
};

}  // namespace

std::unique_ptr<DeviceBackend> create_native_backend() {
  return std::unique_ptr<DeviceBackend>(new WasapiBackend());
}

}  // namespace audioio
}  // namespace oa
