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

#ifndef FLATBUFFERS_BOUNDED_ACCESS_SPAN_H_
#define FLATBUFFERS_BOUNDED_ACCESS_SPAN_H_

#include "flatbuffers/bounded_access.h"
#include "flatbuffers/stl_emulation.h"

namespace flatbuffers {
namespace bounded {

// Zero-copy adapter from the existing FlatBuffers span.
inline BufferView MakeBufferView(flatbuffers::span<const uint8_t> bytes) {
  return BufferView(bytes.data(), bytes.size());
}

}  // namespace bounded
}  // namespace flatbuffers

#endif  // FLATBUFFERS_BOUNDED_ACCESS_SPAN_H_
