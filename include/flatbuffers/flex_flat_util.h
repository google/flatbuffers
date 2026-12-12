/*
 * Copyright 2022 Google Inc. All rights reserved.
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

#ifndef FLATBUFFERS_FLEX_FLAT_UTIL_H_
#define FLATBUFFERS_FLEX_FLAT_UTIL_H_

#include "flatbuffers/bounded_flexbuffers_view.h"
#include "flatbuffers/flatbuffers.h"
#include "flatbuffers/flexbuffers.h"

namespace flexbuffers {

// Verifies the `nested` flexbuffer within a flatbuffer vector is valid.
template <bool B>
inline bool VerifyNestedFlexBuffer(
    const flatbuffers::Vector<uint8_t>* const nested,
    flatbuffers::VerifierTemplate<B>& verifier) {
  if (!nested) return true;
  flatbuffers::bounded::VectorView<uint8_t> nested_vector;
  if (!verifier.GetScalarVectorView(nested, nested_vector)) return false;
  flatbuffers::bounded::BufferView nested_bytes;
  if (!nested_vector.GetBufferView(nested_bytes)) return verifier.Check(false);
  flatbuffers::bounded::FlexBufferView bounded_nested;
  return verifier.Check(flatbuffers::bounded::FlexBufferView::Create(
      nested_bytes, bounded_nested, verifier.GetFlexReuseTracker()));
}

}  // namespace flexbuffers

#endif  // FLATBUFFERS_FLEX_FLAT_UTIL_H_
