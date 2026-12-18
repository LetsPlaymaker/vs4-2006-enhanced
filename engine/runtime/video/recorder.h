// SPDX-License-Identifier: GPL-3.0-or-later
//
// Writes a video with its sound as an MP4 file (H.264 and AAC), with the
// system's own encoders (Windows: Media Foundation, the graphics card's
// encoder where there is one). The pictures and the sound are handed over
// as they come and encoded on a thread of its own; the file is finished
// (and kept or thrown away) on that thread too, so nothing here waits for
// the encoder. Elsewhere than Windows: no video (start() says so).
#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "gekko/types.h"

namespace video {

using namespace gekko;

class Recorder {
 public:
  Recorder();
  ~Recorder();
  Recorder(const Recorder&) = delete;
  Recorder& operator=(const Recorder&) = delete;

  // Starts a video of width x height pictures (RGBA) at `fps` into `path`
  // (UTF-8; written as it goes). False (and why) if it cannot: no video then.
  // A video still being finished is waited for first.
  bool start(const std::string& path, u32 width, u32 height, double fps, std::string* error);
  bool recording() const { return recording_.load(std::memory_order_acquire); }

  // A picture (RGBA, top row first, width x height), at `seconds` from the
  // video's start. Dropped if the encoder is far behind.
  void push_picture(std::vector<u8>&& rgba, double seconds);
  // Sound: interleaved left/right samples at `rate` Hz, from the video's
  // start on (thread-safe: from the sound's thread).
  void push_sound(const s16* samples, u32 frames, u32 rate);

  // Ends the video: kept as `keep_as` (UTF-8; it is moved there), or thrown
  // away (`keep_as` empty, or nothing in it). Finished on the encoder's
  // thread: take_result() says how it went.
  void finish(const std::string& keep_as);
  struct Result {
    std::string kept;   // the path of the video kept
    std::string error;  // why it could not be written
  };
  // A video finished since the last call (false: none).
  bool take_result(Result* result);
  // Waits until the video last finished is written (as the game quits).
  void wait();

  // Pictures left out (the encoder behind), for the log.
  u64 dropped() const { return dropped_.load(); }

 private:
  struct Picture {
    std::vector<u8> rgba;
    double seconds;
  };
  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<Picture> pictures_;
  std::vector<s16> sound_;  // 48 kHz, waiting to be encoded
  double sound_phase_ = 0;  // the resampler's place between the last two input frames
  s16 sound_last_[2] = {};
  bool ending_ = false;
  std::string keep_as_;
  std::vector<Result> results_;
  std::atomic<bool> recording_{false};
  std::atomic<u64> dropped_{0};
  void run();
};

}  // namespace video
