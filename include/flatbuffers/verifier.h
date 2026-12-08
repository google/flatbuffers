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

#ifndef FLATBUFFERS_VERIFIER_H_
#define FLATBUFFERS_VERIFIER_H_

#include <iterator>

#include "flatbuffers/base.h"
#include "flatbuffers/bounded_access.h"
#include "flatbuffers/vector.h"

namespace flatbuffers {

// Helper class to verify the integrity of a FlatBuffer
template <bool TrackVerifierBufferSize>
class VerifierTemplate FLATBUFFERS_FINAL_CLASS {
 public:
  struct Options {
    // The maximum nesting of tables and vectors before we call it invalid.
    uoffset_t max_depth = 64;
    // The maximum number of tables we will verify before we call it invalid.
    uoffset_t max_tables = 1000000;
    // If true, verify all data is aligned.
    bool check_alignment = true;
    // If true, run verifier on nested flatbuffers
    bool check_nested_flatbuffers = true;
    // The maximum size of a buffer.
    size_t max_size = FLATBUFFERS_MAX_BUFFER_SIZE;
    // Use assertions to check for errors.
    bool assert = false;
  };

  explicit VerifierTemplate(const uint8_t* const buf, const size_t buf_len,
                            const Options& opts)
      : buf_(buf), size_(buf_len), opts_(opts) {
    FLATBUFFERS_ASSERT(size_ < opts.max_size);
  }

  // Deprecated API, please construct with VerifierTemplate::Options.
  VerifierTemplate(const uint8_t* const buf, const size_t buf_len,
                   const uoffset_t max_depth = 64,
                   const uoffset_t max_tables = 1000000,
                   const bool check_alignment = true)
      : VerifierTemplate(buf, buf_len, [&] {
          Options opts;
          opts.max_depth = max_depth;
          opts.max_tables = max_tables;
          opts.check_alignment = check_alignment;
          return opts;
        }()) {}

  // Central location where any verification failures register.
  bool Check(const bool ok) const {
    // clang-format off
    #ifdef FLATBUFFERS_DEBUG_VERIFICATION_FAILURE
      if (opts_.assert) { FLATBUFFERS_ASSERT(ok); }
    #endif
    // clang-format on
    if (TrackVerifierBufferSize) {
      if (!ok) {
        upper_bound_ = 0;
      }
    }
    return ok;
  }

  // Verify any range within the buffer.
  bool Verify(const size_t elem, const size_t elem_len) const {
    const bool in_bounds = elem_len < size_ && elem <= size_ - elem_len;
    if (TrackVerifierBufferSize && in_bounds) {
      const auto upper_bound = elem + elem_len;
      if (upper_bound_ < upper_bound) upper_bound_ = upper_bound;
    }
    return Check(in_bounds);
  }

  bool VerifyAlignment(const size_t elem, const size_t align) const {
    return Check((elem & (align - 1)) == 0 || !opts_.check_alignment);
  }

  // Verify a range indicated by sizeof(T).
  template <typename T>
  bool Verify(const size_t elem) const {
    return VerifyAlignment(elem, sizeof(T)) && Verify(elem, sizeof(T));
  }

  bool VerifyFromPointer(const uint8_t* const p, const size_t len) {
    size_t offset;
    if (!GetOffset(p, len, offset)) return Check(false);
    return Verify(offset, len);
  }

  // Verify relative to a base whose address is within the supplied buffer.
  bool VerifyFieldStruct(const uint8_t* const base, const voffset_t elem_off,
                         const size_t elem_len, const size_t align) const {
    size_t f;
    if (!GetOffset(base, 0, f) || elem_off > size_ - f) return Check(false);
    f += elem_off;
    return VerifyAlignment(f, align) && Verify(f, elem_len);
  }

  template <typename T>
  bool VerifyField(const uint8_t* const base, const voffset_t elem_off,
                   const size_t align) const {
    size_t f;
    if (!GetOffset(base, 0, f) || elem_off > size_ - f) return Check(false);
    f += elem_off;
    return VerifyAlignment(f, align) && Verify(f, sizeof(T));
  }

  // Verify a pointer (may be NULL) of a table type.
  template <typename T>
  bool VerifyTable(const T* const table) {
    return !table || table->Verify(*this);
  }

  // Verify a pointer (may be NULL) of any vector type.
  template <int&..., typename T, typename LenT>
  bool VerifyVector(const Vector<T, LenT>* const vec) const {
    return !vec || VerifyVectorOrString<LenT>(
                       reinterpret_cast<const uint8_t*>(vec), sizeof(T));
  }

  // Verify a pointer (may be NULL) of a vector to struct.
  template <int&..., typename T, typename LenT>
  bool VerifyVector(const Vector<const T*, LenT>* const vec) const {
    return VerifyVector(reinterpret_cast<const Vector<T, LenT>*>(vec));
  }

  // Verify a pointer (may be NULL) to string.
  bool VerifyString(const String* const str) const {
    if (!str) return true;
    size_t end;
    if (!VerifyVectorOrString<uoffset_t>(reinterpret_cast<const uint8_t*>(str),
                                         1, &end) ||
        !Verify(end, 1)) {  // A string must include its terminator.
      return false;
    }
    uint8_t terminator = 0;
    return Check(BoundedBuffer().GetByte(end, terminator) && terminator == 0);
  }

  // Common code between vectors and strings.
  template <typename LenT = uoffset_t>
  bool VerifyVectorOrString(const uint8_t* const vec, const size_t elem_size,
                            size_t* const end = nullptr) const {
    size_t vec_offset;
    if (!GetOffset(vec, 0, vec_offset)) return Check(false);
    // Check we can read the size field before decoding it from the bounded
    // buffer view.
    if (!Verify<LenT>(vec_offset)) return false;
    LenT size;
    if (!BoundedBuffer().Read(vec_offset, size)) return Check(false);
    // Check the whole array. If this is a string, the byte past the array must
    // be 0.
    const auto max_elems = opts_.max_size / elem_size;
    if (!Check(size < max_elems))
      return false;  // Protect against byte_size overflowing.
    const auto byte_size = sizeof(LenT) + elem_size * size;
    if (end) *end = vec_offset + byte_size;
    return Verify(vec_offset, byte_size);
  }

  // Special case for string contents, after the above has been called.
  bool VerifyVectorOfStrings(const Vector<Offset<String>>* const vec) const {
    if (!vec || Vector<Offset<String>>::IsEmptyVector(vec)) return true;
    size_t elements_offset;
    uoffset_t count;
    if (!GetVectorElementsOffset(reinterpret_cast<const uint8_t*>(vec),
                                 elements_offset, count))
      return false;
    for (uoffset_t i = 0; i < count; i++) {
      const size_t element_offset =
          elements_offset + static_cast<size_t>(i) * sizeof(uoffset_t);
      const size_t string_offset = VerifyOffset(element_offset);
      if (!string_offset) return false;
      const size_t string_table_offset = element_offset + string_offset;
      const uint8_t* string_data = nullptr;
      if (!BoundedBuffer().GetSpan(string_table_offset, 1, string_data) ||
          !VerifyString(reinterpret_cast<const String*>(string_data))) {
        return Check(false);
      }
    }
    return true;
  }

  // Special case for table contents, after the above has been called.
  template <typename T>
  bool VerifyVectorOfTables(const Vector<Offset<T>>* const vec) {
    if (!vec || Vector<Offset<T>>::IsEmptyVector(vec)) return true;
    size_t elements_offset;
    uoffset_t count;
    if (!GetVectorElementsOffset(reinterpret_cast<const uint8_t*>(vec),
                                 elements_offset, count))
      return false;
    for (uoffset_t i = 0; i < count; i++) {
      const size_t element_offset =
          elements_offset + static_cast<size_t>(i) * sizeof(uoffset_t);
      const size_t table_offset = VerifyOffset(element_offset);
      if (!table_offset) return false;
      const size_t table_data_offset = element_offset + table_offset;
      const uint8_t* table_data = nullptr;
      if (!BoundedBuffer().GetSpan(table_data_offset, 1, table_data) ||
          !reinterpret_cast<const T*>(table_data)->Verify(*this)) {
        return Check(false);
      }
    }
    return true;
  }

  bool VerifyTableStart(const uint8_t* const table) {
    // Check the vtable offset.
    size_t tableo;
    if (!GetOffset(table, sizeof(soffset_t), tableo)) return Check(false);
    if (!Verify<soffset_t>(tableo)) return false;
    soffset_t signed_vtable_offset;
    if (!BoundedBuffer().Read(tableo, signed_vtable_offset))
      return Check(false);
    size_t vtableo;
    if (signed_vtable_offset >= 0) {
      const size_t backwards = static_cast<size_t>(signed_vtable_offset);
      if (backwards > tableo) return Check(false);
      vtableo = tableo - backwards;
    } else {
      const size_t forwards =
          static_cast<size_t>(-static_cast<int64_t>(signed_vtable_offset));
      if (forwards > size_ - tableo) return Check(false);
      vtableo = tableo + forwards;
    }
    // Check the vtable size field, then check vtable fits in its entirety.
    if (!VerifyComplexity() || !Verify<voffset_t>(vtableo)) return false;
    voffset_t vsize;
    if (!BoundedBuffer().Read(vtableo, vsize) ||
        !VerifyAlignment(vsize, sizeof(voffset_t))) {
      return Check(false);
    }
    return Check((vsize & 1) == 0) && Verify(vtableo, vsize);
  }

  template <typename T>
  bool VerifyBufferFromStart(const char* const identifier, const size_t start) {
    // Buffers have to be of some size to be valid. The reason it is a runtime
    // check instead of static_assert, is that nested flatbuffers go through
    // this call and their size is determined at runtime.
    if (!Check(size_ >= FLATBUFFERS_MIN_BUFFER_SIZE)) return false;
    if (!Verify(start, sizeof(uoffset_t))) return false;

    // If an identifier is provided, check the root offset and identifier bytes.
    if (identifier) {
      if (!Verify(start, sizeof(uoffset_t) + kFileIdentifierLength)) {
        return false;
      }
      bounded::BufferView payload;
      const bounded::BufferView buffer(buf_, size_);
      const bounded::BufferView expected_identifier(
          reinterpret_cast<const uint8_t*>(identifier), kFileIdentifierLength);
      if (!buffer.Subview(start, size_ - start, payload) ||
          !Check(payload.EqualBytes(sizeof(uoffset_t), expected_identifier, 0,
                                    kFileIdentifierLength))) {
        return false;
      }
    }

    // Call T::Verify, which must be in the generated code for this type.
    const auto o = VerifyOffset<uoffset_t>(start);
    if (!Check(o != 0)) return false;
    const size_t root_offset = start + static_cast<size_t>(o);
    const uint8_t* root_data = nullptr;
    // The root byte is the pointer anchor; T::Verify checks the complete
    // table and vtable extents before reading them.
    if (!BoundedBuffer().GetSpan(root_offset, 1, root_data)) {
      return Check(false);
    }
    if (!(reinterpret_cast<const T*>(root_data)->Verify(*this))) {
      return false;
    }
    if (TrackVerifierBufferSize) {
      if (GetComputedSize() == 0) return false;
    }
    return true;
  }

  template <typename T, int&..., typename SizeT>
  bool VerifyNestedFlatBuffer(const Vector<uint8_t, SizeT>* const buf,
                              const char* const identifier) {
    // Caller opted out of this.
    if (!opts_.check_nested_flatbuffers) return true;

    // An empty buffer is OK as it indicates not present.
    if (!buf) return true;

    bounded::VectorView<uint8_t, SizeT> nested_vector;
    if (!GetScalarVectorView(buf, nested_vector) ||
        !Check(nested_vector.size() >= FLATBUFFERS_MIN_BUFFER_SIZE)) {
      return false;
    }
    bounded::BufferView nested_bytes;
    if (!nested_vector.GetBufferView(nested_bytes)) return Check(false);
    const uint8_t* nested_data = nullptr;
    if (!nested_bytes.GetSpan(0, nested_bytes.size(), nested_data))
      return Check(false);

    VerifierTemplate<TrackVerifierBufferSize> nested_verifier(
        nested_data, nested_bytes.size(), opts_);
    return nested_verifier.VerifyBuffer<T>(identifier);
  }

  // Verify this whole buffer, starting with root type T.
  template <typename T>
  bool VerifyBuffer() {
    return VerifyBuffer<T>(nullptr);
  }

  template <typename T>
  bool VerifyBuffer(const char* const identifier) {
    return VerifyBufferFromStart<T>(identifier, 0);
  }

  template <typename T, typename SizeT = uoffset_t>
  bool VerifySizePrefixedBuffer(const char* const identifier) {
    if (!Verify<SizeT>(0U)) return false;
    SizeT prefixed_size;
    if (!BoundedBuffer().Read(0, prefixed_size)) return Check(false);
    // Compare against the remaining extent to avoid overflow when the prefix
    // contains an adversarially large serialized length.
    if (prefixed_size > size_ - sizeof(SizeT)) return Check(false);
    return VerifyBufferFromStart<T>(identifier, sizeof(SizeT));
  }

  template <typename OffsetT = uoffset_t, typename SOffsetT = soffset_t>
  size_t VerifyOffset(const size_t start) const {
    if (!Verify<OffsetT>(start)) return 0;
    OffsetT o;
    if (!BoundedBuffer().Read(start, o)) return Check(false);
    // May not point to itself.
    if (!Check(o != 0)) return 0;
    // Can't wrap around larger than the max size.
    if (!Check(static_cast<SOffsetT>(o) >= 0)) return 0;
    // Must be inside the buffer to create a pointer from it (pointer outside
    // buffer is UB).
    if (!Check(o < size_ - start)) return 0;
    const auto target = start + static_cast<size_t>(o);
    if (!Verify(target, 1)) return 0;
    return o;
  }

  template <typename OffsetT = uoffset_t>
  size_t VerifyOffset(const uint8_t* const base, const voffset_t start) const {
    size_t offset;
    if (!GetOffset(base, 0, offset) || start > size_ - offset) {
      Check(false);
      return 0;
    }
    return VerifyOffset<OffsetT>(offset + start);
  }

  // Called at the start of a table to increase counters measuring data
  // structure depth and amount, and possibly bails out with false if limits set
  // by the constructor have been hit. Needs to be balanced with EndTable().
  bool VerifyComplexity() {
    depth_++;
    num_tables_++;
    return Check(depth_ <= opts_.max_depth && num_tables_ <= opts_.max_tables);
  }

  // Called at the end of a table to pop the depth count.
  bool EndTable() {
    depth_--;
    return true;
  }

  // Returns the message size in bytes.
  //
  // This should only be called after first calling VerifyBuffer or
  // VerifySizePrefixedBuffer.
  //
  // This method should only be called for VerifierTemplate instances
  // where the TrackVerifierBufferSize template parameter is true,
  // i.e. for SizeVerifier.  For instances where TrackVerifierBufferSize
  // is false, this fails at runtime or returns zero.
  size_t GetComputedSize() const {
    if (TrackVerifierBufferSize) {
      uintptr_t size = upper_bound_;
      // Align the size to uoffset_t
      size = (size - 1 + sizeof(uoffset_t)) & ~(sizeof(uoffset_t) - 1);
      return (size > size_) ? 0 : size;
    }
    // Must use SizeVerifier, or (deprecated) turn on
    // FLATBUFFERS_TRACK_VERIFIER_BUFFER_SIZE, for this to work.
    (void)upper_bound_;
    FLATBUFFERS_ASSERT(false);
    return 0;
  }

  std::vector<uint8_t>* GetFlexReuseTracker() { return flex_reuse_tracker_; }

  // Creates a bounded view of a scalar vector in this verifier's input
  // buffer. The vector pointer must refer to the vector's length prefix within
  // the buffer; VectorView::Create validates the encoded element extent.
  template <typename T, typename SizeT>
  bool GetScalarVectorView(const Vector<T, SizeT>* const vec,
                           bounded::VectorView<T, SizeT>& view) const {
    static_assert(bounded::IsSupportedScalar<T>::value,
                  "Verifier scalar vector views require scalar elements");
    static_assert(
        std::is_unsigned<SizeT>::value &&
            (sizeof(SizeT) == sizeof(uoffset_t) ||
             sizeof(SizeT) == sizeof(uoffset64_t)),
        "Verifier scalar vector views require 32-bit or 64-bit sizes");
    size_t vector_offset;
    bounded::VectorView<T, SizeT> candidate;
    if (!vec ||
        !GetOffset(reinterpret_cast<const uint8_t*>(vec), sizeof(SizeT),
                   vector_offset) ||
        !bounded::VectorView<T, SizeT>::Create(BoundedBuffer(), vector_offset,
                                               candidate) ||
        !Check(candidate.size() < opts_.max_size / sizeof(T))) {
      return Check(false);
    }
    view = candidate;
    return true;
  }

  void SetFlexReuseTracker(std::vector<uint8_t>* const rt) {
    flex_reuse_tracker_ = rt;
  }

 private:
  bounded::BufferView BoundedBuffer() const {
    return bounded::BufferView(buf_, size_);
  }

  bool GetOffset(const uint8_t* pointer, size_t length, size_t& offset) const {
    return BoundedBuffer().OffsetOf(pointer, length, offset);
  }

  template <typename SizeT>
  bool GetVectorElementsOffset(const uint8_t* const vec,
                               size_t& elements_offset, SizeT& count) const {
    size_t vector_offset;
    if (!GetOffset(vec, 0, vector_offset)) return Check(false);
    if (!VerifyVectorOrString<SizeT>(vec, sizeof(uoffset_t))) return false;
    if (!BoundedBuffer().Read(vector_offset, count)) return Check(false);
    elements_offset = vector_offset + sizeof(SizeT);
    return true;
  }

  const uint8_t* buf_;
  const size_t size_;
  const Options opts_;

  mutable size_t upper_bound_ = 0;

  uoffset_t depth_ = 0;
  uoffset_t num_tables_ = 0;
  std::vector<uint8_t>* flex_reuse_tracker_ = nullptr;
};

// Specialization for 64-bit offsets.
template <>
template <>
inline size_t VerifierTemplate<false>::VerifyOffset<uoffset64_t>(
    const size_t start) const {
  return VerifyOffset<uoffset64_t, soffset64_t>(start);
}
template <>
template <>
inline size_t VerifierTemplate<true>::VerifyOffset<uoffset64_t>(
    const size_t start) const {
  return VerifyOffset<uoffset64_t, soffset64_t>(start);
}

// Instance of VerifierTemplate that supports GetComputedSize().
using SizeVerifier = VerifierTemplate</*TrackVerifierBufferSize = */ true>;

// The FLATBUFFERS_TRACK_VERIFIER_BUFFER_SIZE build configuration macro is
// deprecated, and should not be defined, since it is easy to misuse in ways
// that result in ODR violations. Rather than using Verifier and defining
// FLATBUFFERS_TRACK_VERIFIER_BUFFER_SIZE, please use SizeVerifier instead.
#ifdef FLATBUFFERS_TRACK_VERIFIER_BUFFER_SIZE  // Deprecated, see above.
using Verifier = SizeVerifier;
#else
// Instance of VerifierTemplate that is slightly faster, but does not
// support GetComputedSize().
using Verifier = VerifierTemplate</*TrackVerifierBufferSize = */ false>;
#endif

}  // namespace flatbuffers

#endif  // FLATBUFFERS_VERIFIER_H_
