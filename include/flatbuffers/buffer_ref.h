/*
 * Copyright 2021 Google Inc. All rights reserved.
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

#ifndef FLATBUFFERS_BUFFER_REF_H_
#define FLATBUFFERS_BUFFER_REF_H_

#include "flatbuffers/base.h"
#include "flatbuffers/verifier.h"

namespace flatbuffers {

// Convenient way to bundle a buffer and its length, to pass it around
// typed by its root.
// A BufferRef does not own its buffer.
struct BufferRefBase {};  // for std::is_base_of

template <typename T>
struct BufferRef : BufferRefBase {
  BufferRef() : buf(nullptr), len(0), must_free(false) {}
  BufferRef(uint8_t* _buf, uoffset_t _len)
      : buf(_buf), len(_len), must_free(false) {}

  ~BufferRef() {
    if (must_free) free(buf);
  }

  // Validates the root table metadata against the BufferRef extent.
  // This does not recursively verify the full FlatBuffer.
  bool GetRootView(bounded::TableView& root) const {
    return bounded::BufferView(buf, static_cast<size_t>(len)).GetRoot(root);
  }

  // Creates an additive generated bounded root view while retaining the
  // BufferRef extent. BoundedView must provide the generated Create(BufferView,
  // BoundedView&, bool) interface. The legacy pointer-returning GetRoot()
  // remains available for source compatibility.
  template <typename BoundedView>
  bool GetBoundedRootView(BoundedView& root, bool size_prefixed = false) const {
    if (BoundedView::Create(bounded::BufferView(buf, static_cast<size_t>(len)),
                            root, size_prefixed)) {
      return true;
    }
    root = BoundedView();
    return false;
  }

  // Creates an extent-carrying mutable root after validating the complete
  // FlatBuffer. The generated bounded wrapper must provide
  // CreateVerifiedMutable(data, size, root, size_prefixed). This keeps the
  // owning BufferRef extent available to bounded mutation methods.
  template <typename BoundedView>
  bool GetVerifiedMutableBoundedRootView(BoundedView& root,
                                         bool size_prefixed = false) const {
    if (BoundedView::CreateVerifiedMutable(buf, static_cast<size_t>(len), root,
                                           size_prefixed)) {
      return true;
    }
    root = BoundedView();
    return false;
  }

  // Returns nullptr when the root metadata lies outside the BufferRef.
  const T* GetRoot() const {
    const bounded::BufferView buffer(buf, static_cast<size_t>(len));
    bounded::TableView root;
    size_t root_offset;
    const uint8_t* root_address;
    if (!buffer.GetRoot(root) || !root.GetTableOffset(root_offset) ||
        !buffer.GetSpan(root_offset, sizeof(soffset_t), root_address)) {
      return nullptr;
    }
    return reinterpret_cast<const T*>(root_address);
  }

  bool Verify() {
    Verifier verifier(buf, len);
    return verifier.VerifyBuffer<T>(nullptr);
  }

  uint8_t* buf;
  uoffset_t len;
  bool must_free;
};

}  // namespace flatbuffers

#endif  // FLATBUFFERS_BUFFER_REF_H_
