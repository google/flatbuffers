/*
 * Copyright 2026 Google Inc. All rights reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef FLATBUFFERS_BINARY_ANNOTATOR_BUFFER_H_
#define FLATBUFFERS_BINARY_ANNOTATOR_BUFFER_H_

#include <cstddef>
#include <cstdint>

#include "flatbuffers/bounded_access.h"

namespace flatbuffers {

struct BinarySizePrefix {
  size_t width;
};

// Reads the legacy 64-bit size prefix when it fits the buffer, otherwise
// tries the 32-bit form. No pointer is advanced until its complete scalar
// range has been checked against the retained buffer extent.
inline bool ReadBinarySizePrefix(const bounded::BufferView& buffer,
                                 size_t offset, BinarySizePrefix& prefix) {
  uint64_t size64 = 0;
  if (buffer.Read(offset, size64) && size64 <= buffer.size()) {
    prefix.width = sizeof(size64);
    return true;
  }

  uoffset_t size32 = 0;
  if (buffer.Read(offset, size32) && size32 <= buffer.size()) {
    prefix.width = sizeof(size32);
    return true;
  }
  prefix.width = 0;
  return false;
}

}  // namespace flatbuffers

#endif  // FLATBUFFERS_BINARY_ANNOTATOR_BUFFER_H_
