// SPDX-License-Identifier: GPL-3.0-or-later
//
// Save states: the machine's state written to, or read back from, a buffer
// by the same code (each part's state(StateIO&) names its fields once, in
// order). Taken and put back only at a point where every guest thread is at a
// known place (see Machine::take_state), so the host's own stacks need not
// be saved.
#pragma once

#include <cstddef>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

#include "gekko/types.h"

namespace hw {

using gekko::u8;
using gekko::u32;
using gekko::u64;

class StateIO {
 public:
  // Writing appends to `buffer`; reading reads it from the start.
  StateIO(std::vector<u8>& buffer, bool loading) : buffer_(buffer), loading_(loading) {}

  bool loading() const { return loading_; }
  bool failed() const { return failed_; }
  const std::string& error() const { return error_; }
  void fail(const std::string& why) {
    if (!failed_) error_ = why;
    failed_ = true;
  }

  void raw(void* data, std::size_t size) {
    if (failed_) return;
    if (loading_) {
      if (position_ + size > buffer_.size()) return fail("the save state ends early");
      std::memcpy(data, buffer_.data() + position_, size);
      position_ += size;
    } else {
      const u8* bytes = static_cast<const u8*>(data);
      buffer_.insert(buffer_.end(), bytes, bytes + size);
    }
  }

  template <class T>
  void operator()(T& value) {
    static_assert(std::is_trivially_copyable_v<T>, "a plain value");
    raw(&value, sizeof value);
  }

  template <class T>
  void vector(std::vector<T>& values) {
    static_assert(std::is_trivially_copyable_v<T>, "plain values");
    u64 count = values.size();
    (*this)(count);
    if (loading_) {
      if (failed_ || count * sizeof(T) > buffer_.size() - position_) return fail("the save state ends early");
      values.resize(static_cast<std::size_t>(count));
    }
    raw(values.data(), values.size() * sizeof(T));
  }

  // A part's name: written, and checked when reading, so that a state of
  // another layout is refused instead of misread.
  void section(const char* name) {
    char tag[16] = {};
    std::strncpy(tag, name, sizeof tag - 1);
    if (!loading_) return raw(tag, sizeof tag);
    char read[16] = {};
    raw(read, sizeof read);
    if (!failed_ && std::memcmp(tag, read, sizeof tag) != 0) fail(std::string("the save state's part \"") + name + "\" is not where expected");
  }

 private:
  std::vector<u8>& buffer_;
  bool loading_;
  std::size_t position_ = 0;
  bool failed_ = false;
  std::string error_;
};

}  // namespace hw
