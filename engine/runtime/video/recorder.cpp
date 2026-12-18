// SPDX-License-Identifier: GPL-3.0-or-later
#include "video/recorder.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <future>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <codecapi.h>
#endif

#include "os/utf8.h"

namespace video {

namespace {
constexpr u32 kSoundRate = 48000;               // the AAC encoder's (it takes 44.1 or 48 kHz)
constexpr std::size_t kMaxPictures = 24;        // waiting for the encoder (8 MB each at 1080p)
constexpr u32 kSoundChunk = 1024;               // frames a sound sample
constexpr u32 kVideoBitrate = 16'000'000;       // bits a second
constexpr u32 kSoundBytesPerSecond = 24000;     // 192 kbit/s AAC
}  // namespace

#ifdef _WIN32

template <typename T>
void release(T*& p) {
  if (p) p->Release();
  p = nullptr;
}

struct Recorder::Impl {
  std::string path;
  u32 width = 0, height = 0;
  double fps = 60;
  IMFSinkWriter* writer = nullptr;
  DWORD video_stream = 0, sound_stream = 0;
  u64 pictures = 0;          // written
  u64 sound_frames = 0;      // written
  double last_seconds = -1;  // the last picture's time

  std::string open() {
    IMFAttributes* attributes = nullptr;
    MFCreateAttributes(&attributes, 2);
    attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    attributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
    const std::wstring wide = os::utf8_path(path).wstring();
    HRESULT hr = MFCreateSinkWriterFromURL(wide.c_str(), nullptr, attributes, &writer);
    release(attributes);
    if (FAILED(hr)) return "cannot write " + path;

    const UINT32 rate_n = static_cast<UINT32>(fps * 1000.0 + 0.5), rate_d = 1000;
    IMFMediaType* out = nullptr;
    MFCreateMediaType(&out);
    out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    out->SetUINT32(MF_MT_AVG_BITRATE, kVideoBitrate);
    out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    MFSetAttributeSize(out, MF_MT_FRAME_SIZE, width, height);
    MFSetAttributeRatio(out, MF_MT_FRAME_RATE, rate_n, rate_d);
    MFSetAttributeRatio(out, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    hr = writer->AddStream(out, &video_stream);
    release(out);
    if (FAILED(hr)) return "no H.264 encoder";
    IMFMediaType* in = nullptr;
    MFCreateMediaType(&in);
    in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    in->SetUINT32(MF_MT_DEFAULT_STRIDE, width * 4);  // top row first
    MFSetAttributeSize(in, MF_MT_FRAME_SIZE, width, height);
    MFSetAttributeRatio(in, MF_MT_FRAME_RATE, rate_n, rate_d);
    MFSetAttributeRatio(in, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    hr = writer->SetInputMediaType(video_stream, in, nullptr);
    release(in);
    if (FAILED(hr)) return "the H.264 encoder takes no RGB pictures";

    MFCreateMediaType(&out);
    out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    out->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
    out->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    out->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kSoundRate);
    out->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    out->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kSoundBytesPerSecond);
    hr = writer->AddStream(out, &sound_stream);
    release(out);
    if (FAILED(hr)) return "no AAC encoder";
    MFCreateMediaType(&in);
    in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    in->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    in->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    in->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kSoundRate);
    in->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    in->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
    in->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kSoundRate * 4);
    hr = writer->SetInputMediaType(sound_stream, in, nullptr);
    release(in);
    if (FAILED(hr)) return "the AAC encoder takes no 48 kHz sound";
    if (FAILED(writer->BeginWriting())) return "the encoders would not start";
    return {};
  }

  bool write(DWORD stream, IMFMediaBuffer* buffer, double seconds, double duration) {
    IMFSample* sample = nullptr;
    MFCreateSample(&sample);
    sample->AddBuffer(buffer);
    sample->SetSampleTime(static_cast<LONGLONG>(seconds * 1e7 + 0.5));
    sample->SetSampleDuration(static_cast<LONGLONG>(duration * 1e7 + 0.5));
    const HRESULT hr = writer->WriteSample(stream, sample);
    release(sample);
    return SUCCEEDED(hr);
  }

  void picture(const std::vector<u8>& rgba, double seconds) {
    // Each picture after the last: a picture of the same moment again (or
    // earlier) is left out.
    if (seconds <= last_seconds) return;
    const DWORD size = width * height * 4;
    IMFMediaBuffer* buffer = nullptr;
    if (FAILED(MFCreateMemoryBuffer(size, &buffer))) return;
    BYTE* p = nullptr;
    buffer->Lock(&p, nullptr, nullptr);
    // RGBA to the encoder's RGB32 (B, G, R, X in memory).
    const u8* s = rgba.data();
    for (DWORD i = 0; i < size; i += 4) {
      p[i] = s[i + 2];
      p[i + 1] = s[i + 1];
      p[i + 2] = s[i];
      p[i + 3] = 255;
    }
    buffer->Unlock();
    buffer->SetCurrentLength(size);
    write(video_stream, buffer, seconds, 1.0 / fps);
    release(buffer);
    last_seconds = seconds;
    ++pictures;
  }

  void sound(const s16* samples, u32 frames) {
    IMFMediaBuffer* buffer = nullptr;
    if (FAILED(MFCreateMemoryBuffer(frames * 4, &buffer))) return;
    BYTE* p = nullptr;
    buffer->Lock(&p, nullptr, nullptr);
    std::memcpy(p, samples, frames * 4);
    buffer->Unlock();
    buffer->SetCurrentLength(frames * 4);
    write(sound_stream, buffer, static_cast<double>(sound_frames) / kSoundRate, static_cast<double>(frames) / kSoundRate);
    release(buffer);
    sound_frames += frames;
  }

  // True if anything was written (and the file is whole).
  bool close() {
    if (!writer) return false;
    const bool any = pictures > 0;
    const bool finished = SUCCEEDED(writer->Finalize());
    release(writer);
    return any && finished;
  }
};

Recorder::Recorder() = default;
Recorder::~Recorder() {
  if (thread_.joinable()) {
    finish({});
    thread_.join();
  }
}

bool Recorder::start(const std::string& path, u32 width, u32 height, double fps, std::string* error) {
  if (thread_.joinable()) thread_.join();  // the last one finished
  {
    std::lock_guard lock(mutex_);
    pictures_.clear();
    sound_.clear();
    sound_phase_ = 0;
    sound_last_[0] = sound_last_[1] = 0;
    ending_ = false;
    keep_as_.clear();
  }
  impl_ = std::make_unique<Impl>();
  impl_->path = path;
  impl_->width = width;
  impl_->height = height;
  impl_->fps = fps;
  std::promise<std::string> opened;
  std::future<std::string> result = opened.get_future();
  thread_ = std::thread([this, &opened] {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_LITE);
    std::string why = impl_->open();
    const bool ok = why.empty();
    if (!ok) {
      impl_->close();
      DeleteFileW(os::utf8_path(impl_->path).wstring().c_str());
    }
    opened.set_value(why);
    if (ok) run();
    MFShutdown();
    CoUninitialize();
  });
  const std::string why = result.get();
  if (!why.empty()) {
    thread_.join();
    if (error) *error = why;
    return false;
  }
  recording_.store(true, std::memory_order_release);
  return true;
}

void Recorder::push_picture(std::vector<u8>&& rgba, double seconds) {
  if (!recording()) return;
  {
    std::lock_guard lock(mutex_);
    if (pictures_.size() >= kMaxPictures) {
      dropped_.fetch_add(1);
      return;
    }
    pictures_.push_back({std::move(rgba), seconds});
  }
  wake_.notify_one();
}

void Recorder::push_sound(const s16* samples, u32 frames, u32 rate) {
  if (!recording() || !rate) return;
  {
    std::lock_guard lock(mutex_);
    if (ending_) return;
    // To 48 kHz (the game's 32 kHz, or 48 kHz as it is), straight between
    // each two frames.
    if (rate == kSoundRate) {
      sound_.insert(sound_.end(), samples, samples + std::size_t{frames} * 2);
    } else {
      const double step = static_cast<double>(rate) / kSoundRate;
      double at = sound_phase_;  // in input frames, from sound_last_ (-1) to the frames given (0 on)
      while (at < frames - 1 + 1e-9) {
        const int i = static_cast<int>(std::floor(at));
        const double f = at - i;
        for (int c = 0; c < 2; ++c) {
          const double a = i < 0 ? sound_last_[c] : samples[2 * i + c];
          const double b = samples[2 * (i + 1) + c];
          sound_.push_back(static_cast<s16>(std::lround(a + (b - a) * f)));
        }
        at += step;
      }
      sound_phase_ = at - frames;
      if (frames) {
        sound_last_[0] = samples[2 * (frames - 1)];
        sound_last_[1] = samples[2 * (frames - 1) + 1];
      }
    }
  }
  wake_.notify_one();
}

void Recorder::finish(const std::string& keep_as) {
  recording_.store(false, std::memory_order_release);
  {
    std::lock_guard lock(mutex_);
    if (ending_ || !thread_.joinable()) return;
    ending_ = true;
    keep_as_ = keep_as;
  }
  wake_.notify_one();
}

void Recorder::wait() {
  if (thread_.joinable() && !recording()) thread_.join();
}

bool Recorder::take_result(Result* result) {
  std::lock_guard lock(mutex_);
  if (results_.empty()) return false;
  *result = results_.front();
  results_.erase(results_.begin());
  return true;
}

void Recorder::run() {
  std::vector<s16> sound;
  for (;;) {
    Picture picture;
    bool have_picture = false, end = false;
    {
      std::unique_lock lock(mutex_);
      wake_.wait(lock, [&] { return ending_ || !pictures_.empty() || sound_.size() >= kSoundChunk * 2; });
      if (!pictures_.empty()) {
        picture = std::move(pictures_.front());
        pictures_.pop_front();
        have_picture = true;
      }
      if (sound_.size() >= kSoundChunk * 2 || (ending_ && pictures_.empty())) sound.swap(sound_);
      end = ending_ && pictures_.empty() && !have_picture;
    }
    // The sound written up to the picture's time first, so the file's two
    // streams go on side by side.
    for (std::size_t at = 0; at < sound.size(); at += kSoundChunk * 2) {
      const u32 frames = static_cast<u32>(std::min<std::size_t>(kSoundChunk, (sound.size() - at) / 2));
      if (frames) impl_->sound(sound.data() + at, frames);
    }
    sound.clear();
    if (have_picture) impl_->picture(picture.rgba, picture.seconds);
    if (end) break;
  }
  std::string keep_as;
  {
    std::lock_guard lock(mutex_);
    keep_as = keep_as_;
  }
  Result result;
  const bool whole = impl_->close();
  const std::wstring from = os::utf8_path(impl_->path).wstring();
  if (!keep_as.empty() && whole) {
    if (MoveFileExW(from.c_str(), os::utf8_path(keep_as).wstring().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) result.kept = keep_as;
    else result.error = "cannot move the video to " + keep_as;
  } else {
    if (!keep_as.empty()) result.error = "the video could not be written";
  }
  if (result.kept.empty()) DeleteFileW(from.c_str());
  std::fprintf(stderr, "[video] replay video: %llu pictures, %.1f s of sound, %llu left out%s%s\n",
               static_cast<unsigned long long>(impl_->pictures), static_cast<double>(impl_->sound_frames) / kSoundRate,
               static_cast<unsigned long long>(dropped_.exchange(0)), result.kept.empty() ? " (thrown away)" : ", kept as ",
               result.kept.c_str());
  if (!keep_as.empty()) {
    std::lock_guard lock(mutex_);
    results_.push_back(result);
  }
}

#else  // no video elsewhere

struct Recorder::Impl {};
Recorder::Recorder() = default;
Recorder::~Recorder() = default;
bool Recorder::start(const std::string&, u32, u32, double, std::string* error) {
  if (error) *error = "videos are made on Windows only";
  return false;
}
void Recorder::push_picture(std::vector<u8>&&, double) {}
void Recorder::push_sound(const s16*, u32, u32) {}
void Recorder::finish(const std::string&) {}
bool Recorder::take_result(Result*) { return false; }
void Recorder::wait() {}
void Recorder::run() {}

#endif

}  // namespace video
