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

#ifndef FLATBUFFERS_BOUNDED_ACCESS_H_
#define FLATBUFFERS_BOUNDED_ACCESS_H_

// Additive zero-copy views for reading serialized FlatBuffers while retaining
// the complete input extent at each access. Existing Table/Vector APIs remain
// unchanged and are not implicitly upgraded by this header.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <type_traits>

#include "flatbuffers/base.h"

namespace flatbuffers {
struct JsonPrinter;
namespace bounded {

class TableView;
class StringView;
class FlexBufferView;
class FlexVectorView;
class FlexMapView;
class StructView;
class UnionView;
template <typename SizeT = uoffset_t>
class StructVectorView;
template <typename T, typename OffsetT = uoffset_t>
class OffsetVectorView;
template <typename EnumT, typename SizeT = uoffset_t,
          typename OffsetT = uoffset_t>
class UnionVectorView;
template <typename T, typename SizeT = uoffset_t>
class VectorView;

template <typename T>
struct IsSupportedScalar
    : std::integral_constant<bool, (std::is_arithmetic<T>::value ||
                                    std::is_enum<T>::value) &&
                                       (sizeof(T) == 1 || sizeof(T) == 2 ||
                                        sizeof(T) == 4 || sizeof(T) == 8)> {};

class BufferView {
 public:
  BufferView() : data_(nullptr), size_(0) {}
  BufferView(const uint8_t* data, size_t size) : data_(data), size_(size) {}
  size_t size() const { return size_; }
  bool empty() const { return size_ == 0; }

  bool Subview(size_t offset, size_t length, BufferView& value) const {
    if (!Contains(offset, length) ||
        offset > static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)())) {
      return false;
    }
    const uint8_t* subdata = data_;
    if (offset) {
      if (!data_) return false;
      subdata = std::next(data_, static_cast<ptrdiff_t>(offset));
    }
    value = BufferView(subdata, length);
    return true;
  }

  bool Contains(size_t offset, size_t length) const {
    return (!size_ || data_ != nullptr) && offset <= size() &&
           length <= size() - offset;
  }

  // Alignment follows the serialized-offset convention used by Verifier,
  // including when this view starts at a size-prefixed payload.
  bool IsAligned(size_t offset, size_t alignment) const {
    if (!Contains(offset, 0) || !alignment ||
        (alignment & (alignment - 1)) != 0)
      return false;
    return (offset & (alignment - 1)) == 0;
  }

  bool GetSpan(size_t offset, size_t length, const uint8_t*& data) const {
    if (!Contains(offset, length) ||
        offset > static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)())) {
      return false;
    }
    data = data_ ? std::next(data_, static_cast<ptrdiff_t>(offset)) : nullptr;
    return true;
  }

  // Compares two byte ranges after validating both extents. This keeps
  // callers that already own lengths off legacy pointer-based comparison
  // helpers while retaining zero-copy access.
  bool EqualBytes(size_t offset, const BufferView& other, size_t other_offset,
                  size_t length) const {
    if (!Contains(offset, length) || !other.Contains(other_offset, length)) {
      return false;
    }
    for (size_t i = 0; i < length; ++i) {
      uint8_t left = 0;
      uint8_t right = 0;
      if (!GetByte(offset + i, left) ||
          !other.GetByte(other_offset + i, right) || left != right) {
        return false;
      }
    }
    return true;
  }

  // Copies a trivially copyable in-memory object representation after proving
  // the complete object range is present. Unlike Read(), this does not apply
  // serialized endianness conversion.
  template <typename T>
  bool ReadObjectRepresentation(size_t offset, T& value) const {
    static_assert(
        std::is_trivially_copyable<T>::value,
        "ReadObjectRepresentation requires a trivially copyable type");
    const size_t max_offset =
        static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)());
    if (!Contains(offset, sizeof(T)) || offset > max_offset ||
        sizeof(T) > max_offset - offset) {
      return false;
    }
    std::copy_n(std::next(data_, static_cast<ptrdiff_t>(offset)), sizeof(T),
                reinterpret_cast<uint8_t*>(&value));
    return true;
  }

  // Reads one serialized scalar after proving the complete scalar is in range.
  template <typename T>
  bool Read(size_t offset, T& value) const {
    static_assert(IsSupportedScalar<T>::value,
                  "BoundedBufferView::Read requires a supported scalar type");
    const size_t max_offset =
        static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)());
    if (!Contains(offset, sizeof(T)) || offset > max_offset ||
        sizeof(T) > max_offset - offset) {
      return false;
    }
    if (std::is_same<T, bool>::value) {
      uint8_t encoded_bool;
      if (!GetByte(offset, encoded_bool) || encoded_bool > 1) return false;
      value = static_cast<T>(encoded_bool != 0);
      return true;
    }
    T encoded;
    std::copy_n(std::next(data_, static_cast<ptrdiff_t>(offset)), sizeof(T),
                reinterpret_cast<unsigned char*>(&encoded));
    value = flatbuffers::EndianScalar(encoded);
    return true;
  }

  // Reads a scalar stored at the end of the buffer after validating its full
  // extent. Useful for formats that place width or type metadata in a trailer.
  template <typename T>
  bool ReadFromEnd(T& value) const {
    static_assert(IsSupportedScalar<T>::value,
                  "BoundedBufferView::ReadFromEnd requires a supported scalar "
                  "type");
    const size_t max_offset =
        static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)());
    if (!data_ || size_ < sizeof(T) || size_ > max_offset) return false;
    const size_t offset = size_ - sizeof(T);
    if (std::is_same<T, bool>::value) {
      uint8_t encoded_bool;
      if (!GetByte(offset, encoded_bool) || encoded_bool > 1) return false;
      value = static_cast<T>(encoded_bool != 0);
      return true;
    }
    T encoded;
    std::copy_n(std::next(data_, static_cast<ptrdiff_t>(offset)), sizeof(T),
                reinterpret_cast<unsigned char*>(&encoded));
    value = flatbuffers::EndianScalar(encoded);
    return true;
  }

  bool GetByte(size_t offset, uint8_t& value) const {
    if (!Contains(offset, 1) ||
        offset > static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)())) {
      return false;
    }
    value = *std::next(data_, static_cast<ptrdiff_t>(offset));
    return true;
  }

  bool OffsetOf(const uint8_t* pointer, size_t length, size_t& offset) const {
    if (!data_ || !pointer) return false;
    const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(data_);
    const std::uintptr_t address = reinterpret_cast<std::uintptr_t>(pointer);
    if (address < base || address - base > size_) return false;
    offset = static_cast<size_t>(address - base);
    return Contains(offset, length);
  }

  // Returns a validated root table offset. For size-prefixed buffers, the
  // prefix must fit inside the supplied extent and the root offset is relative
  // to the bytes following the prefix.
  bool GetRoot(TableView& root, bool size_prefixed = false) const;
  bool GetRoot64(TableView& root, bool size_prefixed = false) const;
  bool GetTableAt(size_t offset, TableView& table) const;
  bool GetStringAt(size_t offset, StringView& value) const;

 private:
  // Reads only after the caller has already validated the complete scalar
  // range against this immutable view. This is restricted to bounded views
  // that retain those validation invariants, avoiding a duplicate range check
  // on each element access.
  // The caller must establish offset <= size_ from a checked container
  // range in this immutable view before using this pointer. Any read through
  // it must also fit inside the remaining validated extent.
  const uint8_t* GetSpanInValidatedRange(size_t offset) const {
    return std::next(data_, static_cast<ptrdiff_t>(offset));
  }

  uint8_t GetByteInValidatedRange(size_t offset) const {
    return *std::next(data_, static_cast<ptrdiff_t>(offset));
  }

  template <typename T>
  bool ReadInValidatedRange(size_t offset, T& value) const {
    static_assert(IsSupportedScalar<T>::value,
                  "BoundedBufferView requires a supported scalar type");
    if (std::is_same<T, bool>::value) {
      uint8_t encoded_bool;
      std::copy_n(std::next(data_, static_cast<ptrdiff_t>(offset)), 1,
                  reinterpret_cast<unsigned char*>(&encoded_bool));
      if (encoded_bool > 1) return false;
      value = static_cast<T>(encoded_bool != 0);
      return true;
    }
    T encoded;
    std::copy_n(std::next(data_, static_cast<ptrdiff_t>(offset)), sizeof(T),
                reinterpret_cast<unsigned char*>(&encoded));
    value = flatbuffers::EndianScalar(encoded);
    return true;
  }

  const uint8_t* data_;
  size_t size_;

  friend class FlexVectorView;
  friend class FlexValueView;
  friend class FlexMapView;
  friend class TableView;
  friend class StringView;
  friend class FlexBufferView;
  template <typename T, typename SizeT>
  friend class VectorView;
};

// A non-owning view over an explicitly sized array of objects. This carries
// the caller-provided extent into indexed access without changing legacy span
// semantics.
template <typename T>
class ArrayView {
 public:
  ArrayView() : data_(nullptr), size_(0) {}
  ArrayView(T* data, size_t size) : data_(data), size_(size) {}

  size_t size() const { return size_; }
  bool empty() const { return size_ == 0; }

  bool IsExtentValid() const {
    const size_t max_bytes =
        static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)());
    const size_t max_elements =
        (std::numeric_limits<size_t>::max)() / sizeof(T);
    const size_t max_traversable_elements = max_bytes / sizeof(T);
    return size_ <= max_elements && size_ <= max_traversable_elements;
  }

  bool IsValid() const { return IsExtentValid() && (!size_ || data_); }

  bool Get(size_t index, T*& element) const {
    element = nullptr;
    if (!IsValid() || index >= size_) return false;
    element = std::next(data_, static_cast<ptrdiff_t>(index));
    return true;
  }

  template <typename Function>
  bool ForEach(Function&& function) const {
    if (!IsValid()) return false;
    T* element = data_;
    for (size_t i = 0; i < size_; ++i) {
      function(i, element);
      element = std::next(element, 1);
    }
    return true;
  }

  template <typename U, typename Function>
  bool TransformTo(const ArrayView<U>& output, Function function) const {
    if (!IsValid() || !output.IsValid() || size_ != output.size()) {
      return false;
    }
    T* input_element = data_;
    U* output_element = output.data_;
    for (size_t i = 0; i < size_; ++i) {
      function(*input_element, *output_element);
      input_element = std::next(input_element, 1);
      output_element = std::next(output_element, 1);
    }
    return true;
  }

 private:
  template <typename U>
  friend class ArrayView;
  T* data_;
  size_t size_;
};

class MutableBufferView {
 public:
  MutableBufferView() : data_(nullptr), size_(0) {}
  MutableBufferView(uint8_t* data, size_t size) : data_(data), size_(size) {}

  size_t size() const { return size_; }
  bool empty() const { return size_ == 0; }

  bool Contains(size_t offset, size_t length) const {
    return (!size_ || data_ != nullptr) && offset <= size_ &&
           length <= size_ - offset;
  }

  // Also rejects ranges that cannot be represented by ptrdiff_t.
  bool CanWrite(size_t offset, size_t length) const {
    const size_t max_offset =
        static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)());
    return Contains(offset, length) && offset <= max_offset &&
           length <= max_offset - offset;
  }

  // Obtains a mutable pointer only after validating the complete writable
  // range and pointer-difference representability.
  bool GetSpan(size_t offset, size_t length, uint8_t*& data) const {
    if (!CanWrite(offset, length)) return false;
    data = data_ ? std::next(data_, static_cast<ptrdiff_t>(offset)) : nullptr;
    return true;
  }

  // Writes an endian-encoded scalar using an unaligned-safe byte copy.
  template <typename T>
  bool Write(size_t offset, T value) const {
    static_assert(IsSupportedScalar<T>::value,
                  "MutableBufferView::Write requires a supported scalar type");
    if (!CanWrite(offset, sizeof(T))) return false;
    const T encoded = flatbuffers::EndianScalar(value);
    std::copy_n(reinterpret_cast<const uint8_t*>(&encoded), sizeof(T),
                std::next(data_, static_cast<ptrdiff_t>(offset)));
    return true;
  }

  // Copies a checked byte range and supports overlapping source and
  // destination extents.
  bool CopyFrom(size_t offset, const BufferView& source, size_t source_offset,
                size_t length) const {
    if (!CanWrite(offset, length) ||
        length > static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)())) {
      return false;
    }
    const size_t max_source_offset =
        static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)());
    if (source_offset > max_source_offset ||
        length > max_source_offset - source_offset) {
      return false;
    }
    const uint8_t* source_data;
    if (!source.GetSpan(source_offset, length, source_data)) return false;
    if (!length) return true;
    uint8_t* destination = std::next(data_, static_cast<ptrdiff_t>(offset));
    const std::uintptr_t source_address =
        reinterpret_cast<std::uintptr_t>(source_data);
    const std::uintptr_t destination_address =
        reinterpret_cast<std::uintptr_t>(destination);
    if (destination_address > source_address &&
        destination_address - source_address < length) {
      std::copy_backward(
          source_data, std::next(source_data, static_cast<ptrdiff_t>(length)),
          std::next(destination, static_cast<ptrdiff_t>(length)));
    } else {
      std::copy_n(source_data, length, destination);
    }
    return true;
  }

 private:
  uint8_t* data_;
  size_t size_;
};

class StringView {
 public:
  StringView() : buffer_(), data_offset_(0), length_(0) {}

  size_t size() const { return length_; }
  bool empty() const { return length_ == 0; }

  bool GetSpan(const char*& data, size_t& length) const {
    const uint8_t* bytes;
    if (!buffer_.GetSpan(data_offset_, length_, bytes)) return false;
    data = reinterpret_cast<const char*>(bytes);
    length = length_;
    return true;
  }

  bool Get(size_t index, char& value) const {
    uint8_t byte;
    if (index >= length_ || !buffer_.GetByte(data_offset_ + index, byte)) {
      return false;
    }
    value = static_cast<char>(byte);
    return true;
  }

 private:
  bool InitBytes(const BufferView& buffer, size_t data_offset, size_t length,
                 bool require_terminator) {
    if (require_terminator) {
      if (length == (std::numeric_limits<size_t>::max)() ||
          !buffer.Contains(data_offset, length + 1)) {
        return false;
      }
      uint8_t terminator;
      if (!buffer.GetByte(data_offset + length, terminator) || terminator != 0)
        return false;
    } else if (!buffer.Contains(data_offset, length)) {
      return false;
    }
    buffer_ = buffer;
    data_offset_ = data_offset;
    length_ = length;
    return true;
  }

  bool Init(const BufferView& buffer, size_t string_offset) {
    uoffset_t length;
    if (!buffer.Read(string_offset, length) ||
        string_offset >
            (std::numeric_limits<size_t>::max)() - sizeof(uoffset_t)) {
      return false;
    }
    const size_t data_offset = string_offset + sizeof(uoffset_t);
    if (data_offset > buffer.size() ||
        static_cast<size_t>(length) >= buffer.size() - data_offset) {
      return false;
    }
    uint8_t terminator;
    if (!buffer.GetByte(data_offset + static_cast<size_t>(length),
                        terminator) ||
        terminator != 0) {
      return false;
    }
    buffer_ = buffer;
    data_offset_ = data_offset;
    length_ = static_cast<size_t>(length);
    return true;
  }

  BufferView buffer_;
  size_t data_offset_;
  size_t length_;

  friend class TableView;
  friend class FlexBufferView;
  friend class FlexMapView;
  friend class FlexVectorView;
  friend class FlexTypedVectorView;
  friend class FlexValueView;
  friend class BufferView;
};

// A bounded view of an inline serialized struct. The caller supplies its
// schema-defined serialized width; scalar members are decoded with the same
// checked endian-aware path as table fields.
class StructView {
 public:
  StructView() : buffer_(), data_offset_(0), size_(0) {}

  size_t size() const { return size_; }

  bool GetSpan(const uint8_t*& data) const {
    return buffer_.GetSpan(data_offset_, size_, data);
  }

  template <typename T>
  bool GetScalar(size_t member_offset, T& value) const {
    static_assert(IsSupportedScalar<T>::value,
                  "BoundedStructView requires a supported scalar");
    return member_offset <= size_ && sizeof(T) <= size_ - member_offset &&
           buffer_.Read(data_offset_ + member_offset, value);
  }

  bool GetStruct(size_t member_offset, size_t serialized_size,
                 StructView& value) const {
    return member_offset <= size_ && serialized_size <= size_ - member_offset &&
           value.Init(buffer_, data_offset_ + member_offset, serialized_size);
  }

 private:
  bool Init(const BufferView& buffer, size_t data_offset, size_t size) {
    if (!buffer.Contains(data_offset, size)) return false;
    buffer_ = buffer;
    data_offset_ = data_offset;
    size_ = size;
    return true;
  }

  BufferView buffer_;
  size_t data_offset_;
  size_t size_;

  friend class TableView;
  friend class UnionView;
  template <typename SizeT>
  friend class StructVectorView;
};

template <typename T, typename SizeT>
class VectorView {
 public:
  VectorView() : buffer_(), data_offset_(0), length_(0) {}

  size_t size() const { return length_; }
  bool empty() const { return length_ == 0; }

  bool GetBufferView(BufferView& value) const {
    static_assert(std::is_same<T, uint8_t>::value,
                  "Only byte vectors can be exposed as bounded buffers");
    return buffer_.Subview(data_offset_, length_, value);
  }

  static bool Create(const BufferView& buffer, size_t vector_offset,
                     VectorView& value) {
    return value.Init(buffer, vector_offset);
  }

  bool Get(size_t index, T& value) const {
    static_assert(IsSupportedScalar<T>::value,
                  "BoundedVectorView supports supported scalar elements");
    static_assert(std::is_integral<SizeT>::value &&
                      std::is_unsigned<SizeT>::value &&
                      (sizeof(SizeT) == sizeof(uoffset_t) ||
                       sizeof(SizeT) == sizeof(uoffset64_t)),
                  "Bounded scalar vectors require 32-bit or 64-bit sizes");
    if (index >= length_ ||
        index >
            ((std::numeric_limits<size_t>::max)() - data_offset_) / sizeof(T)) {
      return false;
    }
    return buffer_.Read(data_offset_ + index * sizeof(T), value);
  }

  // Visits decoded elements after validating the complete encoded span once.
  // The callback returns false to stop iteration. This avoids repeating the
  // same extent checks for every element in a vector already validated by Init.
  template <typename Function>
  bool ForEach(Function function) const {
    static_assert(IsSupportedScalar<T>::value,
                  "BoundedVectorView supports supported scalar elements");
    if (length_ > (std::numeric_limits<size_t>::max)() / sizeof(T)) {
      return false;
    }
    const size_t byte_length = length_ * sizeof(T);
    const size_t max_offset =
        static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)());
    if (data_offset_ > max_offset || byte_length > max_offset - data_offset_) {
      return false;
    }
    const uint8_t* data = nullptr;
    if (!buffer_.GetSpan(data_offset_, byte_length, data)) return false;
    for (size_t i = 0; i < length_; ++i) {
      const size_t element_offset = i * sizeof(T);
      T value{};
      if (std::is_same<T, bool>::value) {
        uint8_t encoded_bool;
        std::copy_n(std::next(data, static_cast<ptrdiff_t>(element_offset)),
                    sizeof(encoded_bool), &encoded_bool);
        if (encoded_bool > 1) return false;
        value = static_cast<T>(encoded_bool != 0);
      } else {
        T encoded;
        std::copy_n(std::next(data, static_cast<ptrdiff_t>(element_offset)),
                    sizeof(T), reinterpret_cast<unsigned char*>(&encoded));
        value = flatbuffers::EndianScalar(encoded);
      }
      if (!function(i, value)) return false;
    }
    return true;
  }

 private:
  bool Init(const BufferView& buffer, size_t vector_offset) {
    static_assert(std::is_integral<SizeT>::value &&
                      std::is_unsigned<SizeT>::value &&
                      (sizeof(SizeT) == sizeof(uoffset_t) ||
                       sizeof(SizeT) == sizeof(uoffset64_t)),
                  "Bounded scalar vectors require 32-bit or 64-bit sizes");
    SizeT length;
    if (!buffer.Read(vector_offset, length) ||
        vector_offset > (std::numeric_limits<size_t>::max)() - sizeof(SizeT)) {
      return false;
    }
    const size_t data_offset = vector_offset + sizeof(SizeT);
    if (data_offset > buffer.size() ||
        length > (buffer.size() - data_offset) / sizeof(T)) {
      return false;
    }
    buffer_ = buffer;
    data_offset_ = data_offset;
    length_ = static_cast<size_t>(length);
    return true;
  }

  BufferView buffer_;
  size_t data_offset_;
  size_t length_;

  friend class TableView;
  template <typename EnumT, typename UnionSizeT, typename OffsetT>
  friend class UnionVectorView;
};

// FlatBuffers stores a vector of union tags beside a vector of offsets. This
// view validates both extents and their matching element counts, then checks
// each tag/offset pair before exposing a non-owning UnionView.
template <typename EnumT, typename SizeT, typename OffsetT>
class UnionVectorView {
 public:
  UnionVectorView() : buffer_(), tags_data_(0), offsets_data_(0), length_(0) {}
  size_t size() const { return length_; }
  bool empty() const { return length_ == 0; }
  static bool Create(const BufferView& buffer, size_t tags_offset,
                     size_t offsets_offset, UnionVectorView& value) {
    return value.Init(buffer, tags_offset, offsets_offset);
  }
  bool Get(size_t index, UnionView& value) const;

  bool GetOffsetLocation(size_t index, size_t& location) const {
    if (index >= length_ ||
        index > ((std::numeric_limits<size_t>::max)() - offsets_data_) /
                    sizeof(OffsetT)) {
      return false;
    }
    location = offsets_data_ + index * sizeof(OffsetT);
    return buffer_.Contains(location, sizeof(OffsetT));
  }

  bool GetTargetOffset(size_t index, size_t& location, size_t& target,
                       bool& present) const {
    if (!GetOffsetLocation(index, location)) return false;
    EnumT encoded_tag;
    OffsetT relative;
    const size_t tag_offset = tags_data_ + index * sizeof(EnumT);
    if (!buffer_.Read(tag_offset, encoded_tag) ||
        !buffer_.Read(location, relative)) {
      return false;
    }
    present = static_cast<uint64_t>(encoded_tag) != 0;
    if (!present) return relative == 0;
    if (!relative || static_cast<size_t>(relative) > buffer_.size() - location)
      return false;
    target = location + static_cast<size_t>(relative);
    return target < buffer_.size();
  }

 private:
  bool Init(const BufferView& buffer, size_t tags_offset,
            size_t offsets_offset) {
    static_assert(std::is_integral<SizeT>::value &&
                      std::is_unsigned<SizeT>::value &&
                      (sizeof(SizeT) == sizeof(uoffset_t) ||
                       sizeof(SizeT) == sizeof(uoffset64_t)),
                  "Bounded union vectors require 32-bit or 64-bit counts");
    static_assert(std::is_integral<OffsetT>::value &&
                      std::is_unsigned<OffsetT>::value &&
                      (sizeof(OffsetT) == sizeof(uoffset_t) ||
                       sizeof(OffsetT) == sizeof(uoffset64_t)),
                  "Bounded union offsets require 32-bit or 64-bit offsets");
    VectorView<EnumT, SizeT> tags;
    OffsetT offset_count;
    if (!tags.Init(buffer, tags_offset) ||
        !buffer.Read(offsets_offset, offset_count) ||
        offsets_offset > (std::numeric_limits<size_t>::max)() - sizeof(OffsetT))
      return false;
    const size_t offset_data = offsets_offset + sizeof(OffsetT);
    if (offset_data > buffer.size() ||
        offset_count > (buffer.size() - offset_data) / sizeof(OffsetT) ||
        static_cast<size_t>(offset_count) != tags.size())
      return false;
    buffer_ = buffer;
    tags_data_ = tags.data_offset_;
    offsets_data_ = offset_data;
    length_ = tags.size();
    return true;
  }

  BufferView buffer_;
  size_t tags_data_;
  size_t offsets_data_;
  size_t length_;

  friend class TableView;
};

class UnionView {
 public:
  UnionView()
      : buffer_(), target_(0), type_(0), has_value_(false), valid_(false) {}

  uint64_t type() const { return type_; }
  bool has_value() const { return valid_ && has_value_; }

  bool AsTable(TableView& value) const;
  bool AsString(StringView& value) const;
  bool AsStruct(size_t serialized_size, StructView& value) const {
    return valid_ && has_value_ &&
           value.Init(buffer_, target_, serialized_size);
  }

 private:
  bool InitNone(const BufferView& buffer) {
    buffer_ = buffer;
    target_ = 0;
    type_ = 0;
    has_value_ = false;
    valid_ = true;
    return true;
  }

  bool InitValue(const BufferView& buffer, size_t target, uint64_t type) {
    if (!type) return false;
    buffer_ = buffer;
    target_ = target;
    type_ = type;
    has_value_ = true;
    valid_ = true;
    return true;
  }

  BufferView buffer_;
  size_t target_;
  uint64_t type_;
  bool has_value_;
  bool valid_;

  friend class TableView;
  template <typename EnumT, typename SizeT, typename OffsetT>
  friend class UnionVectorView;
};

template <typename EnumT, typename SizeT, typename OffsetT>
bool UnionVectorView<EnumT, SizeT, OffsetT>::Get(size_t index,
                                                 UnionView& value) const {
  static_assert(std::is_enum<EnumT>::value,
                "Bounded union vectors require schema enum tags");
  static_assert(
      std::is_unsigned<typename std::underlying_type<EnumT>::type>::value,
      "Bounded union tags must use an unsigned representation");
  static_assert(sizeof(EnumT) == 1 || sizeof(EnumT) == 2 ||
                    sizeof(EnumT) == 4 || sizeof(EnumT) == 8,
                "Unsupported union tag width");
  static_assert(std::is_integral<OffsetT>::value &&
                    std::is_unsigned<OffsetT>::value &&
                    (sizeof(OffsetT) == sizeof(uoffset_t) ||
                     sizeof(OffsetT) == sizeof(uoffset64_t)),
                "Bounded union offsets require 32-bit or 64-bit offsets");
  if (index >= length_ ||
      index >
          ((std::numeric_limits<size_t>::max)() - tags_data_) / sizeof(EnumT) ||
      index > ((std::numeric_limits<size_t>::max)() - offsets_data_) /
                  sizeof(OffsetT))
    return false;
  EnumT encoded_tag;
  OffsetT relative;
  if (!buffer_.Read(tags_data_ + index * sizeof(EnumT), encoded_tag) ||
      !buffer_.Read(offsets_data_ + index * sizeof(OffsetT), relative))
    return false;
  const uint64_t tag = static_cast<uint64_t>(encoded_tag);
  if (!tag) {
    if (relative != 0) return false;
    return value.InitNone(buffer_);
  }
  const size_t location = offsets_data_ + index * sizeof(OffsetT);
  if (!relative || relative > buffer_.size() - location) return false;
  const size_t target = location + static_cast<size_t>(relative);
  if (target >= buffer_.size()) return false;
  return value.InitValue(buffer_, target, tag);
}

class TableView {
 public:
  TableView()
      : buffer_(),
        table_offset_(0),
        vtable_offset_(0),
        vtable_size_(0),
        valid_(false) {}

  bool valid() const { return valid_; }

  bool GetTableOffset(size_t& offset) const {
    if (!valid_) return false;
    offset = table_offset_;
    return true;
  }

  bool GetVTableOffset(size_t& offset) const {
    if (!valid_) return false;
    offset = vtable_offset_;
    return true;
  }

  bool GetOffsetFieldLocation(voffset_t field, size_t& location,
                              bool& present) const {
    return GetFieldLocation(field, sizeof(uoffset_t), location, present);
  }

  bool GetFieldLocation(voffset_t field, size_t width, size_t& location,
                        bool& present) const {
    size_t field_offset;
    if (!GetFieldOffset(field, field_offset, present)) return false;
    if (!present) return true;
    if (field_offset > (std::numeric_limits<size_t>::max)() - table_offset_) {
      return false;
    }
    location = table_offset_ + field_offset;
    return buffer_.Contains(location, width);
  }

  bool GetTargetOffset(voffset_t field, size_t& location, size_t& target,
                       bool& present) const {
    if (!GetOffsetFieldLocation(field, location, present)) return false;
    if (!present) return true;
    uoffset_t relative;
    if (!buffer_.Read(location, relative) || relative == 0 ||
        static_cast<size_t>(relative) > buffer_.size() - location) {
      return false;
    }
    target = location + static_cast<size_t>(relative);
    return target < buffer_.size();
  }

  bool HasField(voffset_t field, bool& present) const {
    size_t field_offset;
    return GetFieldOffset(field, field_offset, present);
  }

  bool IsFieldAligned(voffset_t field, size_t alignment, bool& present) const {
    size_t field_offset;
    if (!GetFieldOffset(field, field_offset, present)) return false;
    return !present ||
           buffer_.IsAligned(table_offset_ + field_offset, alignment);
  }

  template <typename T>
  bool GetScalar(voffset_t field, T default_value, T& value) const {
    static_assert(IsSupportedScalar<T>::value,
                  "BoundedTableView::GetScalar requires a supported scalar");
    size_t field_offset;
    bool present;
    if (!GetFieldOffset(field, field_offset, present)) return false;
    if (!present) {
      value = default_value;
      return true;
    }
    return buffer_.Read(table_offset_ + field_offset, value);
  }

  template <typename T>
  bool GetScalarIfPresent(voffset_t field, T& value, bool& present) const {
    static_assert(IsSupportedScalar<T>::value,
                  "BoundedTableView requires a supported scalar");
    size_t field_offset;
    if (!GetFieldOffset(field, field_offset, present)) return false;
    if (!present) return true;
    return buffer_.Read(table_offset_ + field_offset, value);
  }

  template <typename T>
  bool GetScalarIfPresentAligned(voffset_t field, T& value, bool& present,
                                 size_t alignment) const {
    static_assert(IsSupportedScalar<T>::value,
                  "BoundedTableView requires a supported scalar");
    size_t field_offset;
    if (!GetFieldOffset(field, field_offset, present)) return false;
    if (!present) return true;
    const size_t location = table_offset_ + field_offset;
    return buffer_.IsAligned(location, alignment) &&
           buffer_.Read(location, value);
  }

  template <typename EnumT, typename OffsetT = uoffset_t>
  bool GetUnion(voffset_t type_field, voffset_t value_field,
                UnionView& value) const;

  template <typename EnumT, typename SizeT = uoffset_t,
            typename OffsetT = uoffset_t, typename TagFieldOffsetT = uoffset_t,
            typename ValueFieldOffsetT = uoffset_t>
  bool GetUnionVector(voffset_t type_field, voffset_t value_field,
                      UnionVectorView<EnumT, SizeT, OffsetT>& value) const;

  bool GetString(voffset_t field, StringView& value) const {
    size_t target;
    bool present;
    if (!GetOffsetTarget(field, target, present) || !present) return false;
    return value.Init(buffer_, target);
  }

  bool GetString64(voffset_t field, StringView& value) const {
    size_t target;
    bool present;
    if (!GetOffsetTarget<uoffset64_t>(field, target, present) || !present)
      return false;
    return value.Init(buffer_, target);
  }

  template <typename T, typename SizeT>
  bool GetScalarVector(voffset_t field, VectorView<T, SizeT>& value) const {
    static_assert(IsSupportedScalar<T>::value,
                  "BoundedTableView vectors support supported scalar elements");
    size_t target;
    bool present;
    if (!GetOffsetTarget(field, target, present) || !present) return false;
    return value.Init(buffer_, target);
  }

  bool GetTable(voffset_t field, TableView& value) const {
    size_t target;
    bool present;
    if (!GetOffsetTarget(field, target, present) || !present) return false;
    return value.Init(buffer_, target);
  }

  bool GetTable64(voffset_t field, TableView& value) const {
    size_t target;
    bool present;
    if (!GetOffsetTarget<uoffset64_t>(field, target, present) || !present)
      return false;
    return value.Init(buffer_, target);
  }

  template <typename T, typename SizeT>
  bool GetScalarVector64(voffset_t field, VectorView<T, SizeT>& value) const {
    size_t target;
    bool present;
    return GetOffsetTarget<uoffset64_t>(field, target, present) && present &&
           value.Init(buffer_, target);
  }

  template <typename OffsetT>
  bool GetTableVector64(voffset_t field,
                        OffsetVectorView<TableView, OffsetT>& value) const {
    size_t target;
    bool present;
    return GetOffsetTarget<uoffset64_t>(field, target, present) && present &&
           value.Init(buffer_, target);
  }

  template <typename OffsetT>
  bool GetStringVector64(voffset_t field,
                         OffsetVectorView<StringView, OffsetT>& value) const {
    size_t target;
    bool present;
    return GetOffsetTarget<uoffset64_t>(field, target, present) && present &&
           value.Init(buffer_, target);
  }

  template <typename SizeT>
  bool GetStructVector64(voffset_t field, size_t serialized_element_size,
                         StructVectorView<SizeT>& value) const {
    size_t target;
    bool present;
    return GetOffsetTarget<uoffset64_t>(field, target, present) && present &&
           value.Init(buffer_, target, serialized_element_size);
  }

  bool GetStruct(voffset_t field, size_t serialized_size,
                 StructView& value) const {
    size_t field_offset;
    bool present;
    if (!GetFieldOffset(field, field_offset, present) || !present) return false;
    return value.Init(buffer_, table_offset_ + field_offset, serialized_size);
  }

  template <typename OffsetT>
  bool GetTableVector(voffset_t field,
                      OffsetVectorView<TableView, OffsetT>& value) const;
  template <typename OffsetT>
  bool GetStringVector(voffset_t field,
                       OffsetVectorView<StringView, OffsetT>& value) const;
  template <typename SizeT>
  bool GetStructVector(voffset_t field, size_t serialized_element_size,
                       StructVectorView<SizeT>& value) const;

 private:
  bool Init(const BufferView& buffer, size_t table_offset) {
    if (!buffer.Contains(table_offset, sizeof(soffset_t))) return false;

    soffset_t vtable_delta;
    if (!buffer.Read(table_offset, vtable_delta)) return false;
    size_t vtable_offset;
    if (vtable_delta >= 0) {
      const size_t distance = static_cast<size_t>(vtable_delta);
      if (distance > table_offset) return false;
      vtable_offset = table_offset - distance;
    } else {
      const size_t distance =
          static_cast<size_t>(-(vtable_delta + 1)) + static_cast<size_t>(1);
      if (distance > buffer.size() - table_offset) return false;
      vtable_offset = table_offset + distance;
    }

    voffset_t vtable_size;
    if (!buffer.Read(vtable_offset, vtable_size) ||
        (vtable_size != 0 && vtable_size < sizeof(voffset_t)) ||
        (vtable_size & 1) != 0 ||
        !buffer.Contains(vtable_offset, static_cast<size_t>(vtable_size))) {
      return false;
    }
    buffer_ = buffer;
    table_offset_ = table_offset;
    vtable_offset_ = vtable_offset;
    vtable_size_ = vtable_size;
    valid_ = true;
    return true;
  }

  bool GetFieldOffset(voffset_t field, size_t& field_offset,
                      bool& present) const {
    present = false;
    field_offset = 0;
    if (!valid_ || field < sizeof(voffset_t)) return false;
    if (field > vtable_size_ ||
        static_cast<size_t>(vtable_size_ - field) < sizeof(voffset_t)) {
      return true;
    }
    voffset_t offset;
    if (!buffer_.Read(vtable_offset_ + field, offset)) return false;
    if (!offset) return true;
    if (static_cast<size_t>(offset) > buffer_.size() - table_offset_) {
      return false;
    }
    field_offset = static_cast<size_t>(offset);
    present = true;
    return true;
  }

  bool GetOffsetTarget(voffset_t field, size_t& target, bool& present) const {
    return GetOffsetTarget<uoffset_t>(field, target, present);
  }

  template <typename OffsetT>
  bool GetOffsetTarget(voffset_t field, size_t& target, bool& present) const {
    static_assert(std::is_integral<OffsetT>::value &&
                      std::is_unsigned<OffsetT>::value &&
                      (sizeof(OffsetT) == sizeof(uoffset_t) ||
                       sizeof(OffsetT) == sizeof(uoffset64_t)),
                  "Bounded field offsets require 32-bit or 64-bit offsets");
    size_t field_offset;
    if (!GetFieldOffset(field, field_offset, present)) return false;
    if (!present) return true;
    const size_t location = table_offset_ + field_offset;
    OffsetT relative;
    if (!buffer_.Read(location, relative) || relative == 0 ||
        relative > buffer_.size() - location) {
      return false;
    }
    target = location + static_cast<size_t>(relative);
    return target < buffer_.size();
  }

  BufferView buffer_;
  size_t table_offset_;
  size_t vtable_offset_;
  voffset_t vtable_size_;
  bool valid_;

  bool GetTableAddress(const uint8_t*& address) const {
    return valid_ && buffer_.GetSpan(table_offset_, sizeof(soffset_t), address);
  }

  friend class BufferView;
  friend class MutableTableView;
  friend struct ::flatbuffers::JsonPrinter;
};

// Mutable counterpart for callers that retain the complete writable buffer
// extent. Unlike legacy Table::SetPointer, this view expresses pointer fields
// as checked offsets into that buffer and never derives a target from a raw
// pointer.
class MutableTableView {
 public:
  MutableTableView() : buffer_(), table_(), valid_(false) {}

  bool valid() const { return valid_; }

  static bool Create(const TableView& table, const MutableBufferView& writable,
                     MutableTableView& output) {
    output = MutableTableView();
    if (!table.valid()) return false;
    uint8_t* writable_data = nullptr;
    const uint8_t* table_data = nullptr;
    if (!writable.GetSpan(0, writable.size(), writable_data) ||
        !table.GetTableAddress(table_data)) {
      return false;
    }
    const BufferView bytes(writable_data, writable.size());
    size_t table_offset;
    TableView writable_table;
    if (!bytes.OffsetOf(table_data, sizeof(soffset_t), table_offset) ||
        !bytes.GetTableAt(table_offset, writable_table)) {
      return false;
    }
    output.buffer_ = writable;
    output.table_ = writable_table;
    output.valid_ = true;
    return true;
  }

  static bool GetRoot(const MutableBufferView& writable,
                      MutableTableView& output, bool size_prefixed = false) {
    output = MutableTableView();
    uint8_t* data = nullptr;
    if (!writable.GetSpan(0, writable.size(), data)) return false;
    const BufferView bytes(data, writable.size());
    TableView root;
    return bytes.GetRoot(root, size_prefixed) && Create(root, writable, output);
  }

  static bool GetRoot64(const MutableBufferView& writable,
                        MutableTableView& output, bool size_prefixed = false) {
    output = MutableTableView();
    uint8_t* data = nullptr;
    if (!writable.GetSpan(0, writable.size(), data)) return false;
    const BufferView bytes(data, writable.size());
    TableView root;
    return bytes.GetRoot64(root, size_prefixed) &&
           Create(root, writable, output);
  }

  bool GetTableView(TableView& table) const {
    if (!valid_) return false;
    table = table_;
    return true;
  }

  template <typename T>
  bool SetScalar(voffset_t field, T value) const {
    static_assert(IsSupportedScalar<T>::value,
                  "MutableTableView::SetScalar requires a supported scalar");
    size_t location;
    bool present;
    return valid_ &&
           table_.GetFieldLocation(field, sizeof(T), location, present) &&
           present && buffer_.Write(location, value);
  }

  template <typename OffsetT = uoffset_t>
  bool SetOffset(voffset_t field, size_t target_offset) const {
    static_assert(std::is_integral<OffsetT>::value &&
                      std::is_unsigned<OffsetT>::value &&
                      (sizeof(OffsetT) == sizeof(uoffset_t) ||
                       sizeof(OffsetT) == sizeof(uoffset64_t)),
                  "MutableTableView offsets must be 32-bit or 64-bit");
    size_t location;
    bool present;
    if (!valid_ ||
        !table_.GetFieldLocation(field, sizeof(OffsetT), location, present) ||
        !present) {
      return false;
    }
    if (target_offset < location || target_offset >= buffer_.size())
      return false;
    const size_t relative = target_offset - location;
    if (relative > static_cast<size_t>((std::numeric_limits<OffsetT>::max)()))
      return false;
    return buffer_.Write(location, static_cast<OffsetT>(relative));
  }

 private:
  MutableBufferView buffer_;
  TableView table_;
  bool valid_;
};

inline bool BufferView::GetRoot64(TableView& root, bool size_prefixed) const {
  root = TableView();
  if (!size_prefixed) return GetRoot(root, false);
  uoffset64_t declared_size;
  if (!Read(0, declared_size) || declared_size > size() - sizeof(uoffset64_t)) {
    return false;
  }
  BufferView payload(
      std::next(data_, static_cast<ptrdiff_t>(sizeof(uoffset64_t))),
      static_cast<size_t>(declared_size));
  uoffset_t relative;
  if (!payload.Read(0, relative) || relative == 0 ||
      static_cast<size_t>(relative) > payload.size()) {
    return false;
  }
  return root.Init(payload, static_cast<size_t>(relative));
}

inline bool BufferView::GetTableAt(size_t offset, TableView& table) const {
  return table.Init(*this, offset);
}

inline bool BufferView::GetStringAt(size_t offset, StringView& value) const {
  return value.Init(*this, offset);
}

template <typename T, typename OffsetT>
class OffsetVectorView {
 public:
  OffsetVectorView() : buffer_(), data_offset_(0), length_(0) {}

  size_t size() const { return length_; }
  bool empty() const { return length_ == 0; }

  static bool Create(const BufferView& buffer, size_t vector_offset,
                     OffsetVectorView& value) {
    return value.Init(buffer, vector_offset);
  }

  bool Get(size_t index, T& value) const {
    static_assert(std::is_same<T, TableView>::value,
                  "This bounded offset vector view returns tables");
    static_assert(std::is_integral<OffsetT>::value &&
                      std::is_unsigned<OffsetT>::value &&
                      (sizeof(OffsetT) == sizeof(uoffset_t) ||
                       sizeof(OffsetT) == sizeof(uoffset64_t)),
                  "Bounded offset vectors require 32-bit or 64-bit offsets");
    size_t target;
    if (!GetTargetOffset(index, target)) return false;
    return buffer_.GetTableAt(target, value);
  }

  bool GetOffsetLocation(size_t index, size_t& location) const {
    if (index >= length_ ||
        index > ((std::numeric_limits<size_t>::max)() - data_offset_) /
                    sizeof(OffsetT)) {
      return false;
    }
    location = data_offset_ + index * sizeof(OffsetT);
    return buffer_.Contains(location, sizeof(OffsetT));
  }

  bool GetTargetOffset(size_t index, size_t& target) const {
    size_t location;
    OffsetT relative;
    if (!GetOffsetLocation(index, location) ||
        !buffer_.Read(location, relative) || relative == 0 ||
        static_cast<size_t>(relative) > buffer_.size() - location) {
      return false;
    }
    target = location + static_cast<size_t>(relative);
    return target < buffer_.size();
  }

 private:
  bool Init(const BufferView& buffer, size_t vector_offset) {
    static_assert(std::is_integral<OffsetT>::value &&
                      std::is_unsigned<OffsetT>::value &&
                      (sizeof(OffsetT) == sizeof(uoffset_t) ||
                       sizeof(OffsetT) == sizeof(uoffset64_t)),
                  "Bounded offset vectors require 32-bit or 64-bit offsets");
    OffsetT count;
    if (!buffer.Read(vector_offset, count) ||
        vector_offset >
            (std::numeric_limits<size_t>::max)() - sizeof(OffsetT)) {
      return false;
    }
    const size_t data_offset = vector_offset + sizeof(OffsetT);
    if (data_offset > buffer.size() ||
        count > (buffer.size() - data_offset) / sizeof(OffsetT)) {
      return false;
    }
    buffer_ = buffer;
    data_offset_ = data_offset;
    length_ = static_cast<size_t>(count);
    return true;
  }

  BufferView buffer_;
  size_t data_offset_;
  size_t length_;

  friend class TableView;
};

// String offset vectors use the same checked offset arithmetic as table
// vectors, with construction specialized to retain a bounded string extent.
template <typename OffsetT>
class OffsetVectorView<StringView, OffsetT> {
 public:
  OffsetVectorView() : buffer_(), data_offset_(0), length_(0) {}

  size_t size() const { return length_; }
  bool empty() const { return length_ == 0; }

  static bool Create(const BufferView& buffer, size_t vector_offset,
                     OffsetVectorView& value) {
    return value.Init(buffer, vector_offset);
  }

  bool Get(size_t index, StringView& value) const {
    size_t target;
    if (!GetTargetOffset(index, target)) return false;
    return buffer_.GetStringAt(target, value);
  }

  bool GetOffsetLocation(size_t index, size_t& location) const {
    if (index >= length_ ||
        index > ((std::numeric_limits<size_t>::max)() - data_offset_) /
                    sizeof(OffsetT)) {
      return false;
    }
    location = data_offset_ + index * sizeof(OffsetT);
    return buffer_.Contains(location, sizeof(OffsetT));
  }

  bool GetTargetOffset(size_t index, size_t& target) const {
    size_t location;
    OffsetT relative;
    if (!GetOffsetLocation(index, location) ||
        !buffer_.Read(location, relative) || relative == 0 ||
        static_cast<size_t>(relative) > buffer_.size() - location) {
      return false;
    }
    target = location + static_cast<size_t>(relative);
    return target < buffer_.size();
  }

 private:
  bool Init(const BufferView& buffer, size_t vector_offset) {
    static_assert(std::is_integral<OffsetT>::value &&
                      std::is_unsigned<OffsetT>::value &&
                      (sizeof(OffsetT) == sizeof(uoffset_t) ||
                       sizeof(OffsetT) == sizeof(uoffset64_t)),
                  "Bounded offset vectors require 32-bit or 64-bit offsets");
    OffsetT count;
    if (!buffer.Read(vector_offset, count) ||
        vector_offset >
            (std::numeric_limits<size_t>::max)() - sizeof(OffsetT)) {
      return false;
    }
    const size_t data_offset = vector_offset + sizeof(OffsetT);
    if (data_offset > buffer.size() ||
        count > (buffer.size() - data_offset) / sizeof(OffsetT)) {
      return false;
    }
    buffer_ = buffer;
    data_offset_ = data_offset;
    length_ = static_cast<size_t>(count);
    return true;
  }

  BufferView buffer_;
  size_t data_offset_;
  size_t length_;

  friend class TableView;
};

template <typename SizeT>
class StructVectorView {
 public:
  StructVectorView()
      : buffer_(), data_offset_(0), length_(0), element_size_(0) {}

  size_t size() const { return length_; }
  bool empty() const { return length_ == 0; }

  static bool Create(const BufferView& buffer, size_t vector_offset,
                     size_t serialized_element_size, StructVectorView& value) {
    return value.Init(buffer, vector_offset, serialized_element_size);
  }

  bool Get(size_t index, StructView& value) const {
    if (index >= length_ || !element_size_ ||
        index > ((std::numeric_limits<size_t>::max)() - data_offset_) /
                    element_size_) {
      return false;
    }
    return value.Init(buffer_, data_offset_ + index * element_size_,
                      element_size_);
  }

 private:
  bool Init(const BufferView& buffer, size_t vector_offset,
            size_t serialized_element_size) {
    static_assert(std::is_integral<SizeT>::value &&
                      std::is_unsigned<SizeT>::value &&
                      (sizeof(SizeT) == sizeof(uoffset_t) ||
                       sizeof(SizeT) == sizeof(uoffset64_t)),
                  "Bounded struct vectors require 32-bit or 64-bit sizes");
    SizeT count;
    if (!serialized_element_size || !buffer.Read(vector_offset, count) ||
        vector_offset > (std::numeric_limits<size_t>::max)() - sizeof(SizeT)) {
      return false;
    }
    const size_t data_offset = vector_offset + sizeof(SizeT);
    if (data_offset > buffer.size() ||
        count > (buffer.size() - data_offset) / serialized_element_size) {
      return false;
    }
    buffer_ = buffer;
    data_offset_ = data_offset;
    length_ = static_cast<size_t>(count);
    element_size_ = serialized_element_size;
    return true;
  }

  BufferView buffer_;
  size_t data_offset_;
  size_t length_;
  size_t element_size_;

  friend class TableView;
};

template <typename SizeT>
bool TableView::GetStructVector(voffset_t field, size_t serialized_element_size,
                                StructVectorView<SizeT>& value) const {
  size_t target;
  bool present;
  return GetOffsetTarget(field, target, present) && present &&
         value.Init(buffer_, target, serialized_element_size);
}

template <typename OffsetT>
bool TableView::GetTableVector(
    voffset_t field, OffsetVectorView<TableView, OffsetT>& value) const {
  size_t target;
  bool present;
  return GetOffsetTarget(field, target, present) && present &&
         value.Init(buffer_, target);
}

template <typename OffsetT>
bool TableView::GetStringVector(
    voffset_t field, OffsetVectorView<StringView, OffsetT>& value) const {
  size_t target;
  bool present;
  return GetOffsetTarget(field, target, present) && present &&
         value.Init(buffer_, target);
}

inline bool UnionView::AsTable(TableView& value) const {
  return valid_ && has_value_ && buffer_.GetTableAt(target_, value);
}

inline bool UnionView::AsString(StringView& value) const {
  return valid_ && has_value_ && buffer_.GetStringAt(target_, value);
}

template <typename EnumT, typename OffsetT>
bool TableView::GetUnion(voffset_t type_field, voffset_t value_field,
                         UnionView& value) const {
  static_assert(std::is_enum<EnumT>::value,
                "Bounded union tags must be schema enum types");
  static_assert(
      std::is_unsigned<typename std::underlying_type<EnumT>::type>::value,
      "Bounded union tags must use an unsigned representation");
  static_assert(sizeof(EnumT) == sizeof(uint8_t) ||
                    sizeof(EnumT) == sizeof(uint16_t) ||
                    sizeof(EnumT) == sizeof(uint32_t) ||
                    sizeof(EnumT) == sizeof(uint64_t),
                "Unsupported union tag width");
  EnumT tag = static_cast<EnumT>(0);
  bool type_present;
  if (!GetScalarIfPresent(type_field, tag, type_present)) return false;
  size_t field_offset;
  bool value_present;
  if (!GetFieldOffset(value_field, field_offset, value_present)) return false;
  if (!type_present && !value_present) return value.InitNone(buffer_);
  if (!type_present) return false;
  if (static_cast<uint64_t>(tag) == 0) {
    return !value_present && value.InitNone(buffer_);
  }
  if (!value_present) return false;
  size_t target;
  bool present;
  if (!GetOffsetTarget<OffsetT>(value_field, target, present) || !present)
    return false;
  return value.InitValue(buffer_, target, static_cast<uint64_t>(tag));
}

template <typename EnumT, typename SizeT, typename OffsetT,
          typename TagFieldOffsetT, typename ValueFieldOffsetT>
bool TableView::GetUnionVector(
    voffset_t type_field, voffset_t value_field,
    UnionVectorView<EnumT, SizeT, OffsetT>& value) const {
  size_t tags_target;
  size_t values_target;
  bool tags_present;
  bool values_present;
  if (!GetOffsetTarget<TagFieldOffsetT>(type_field, tags_target,
                                        tags_present) ||
      !GetOffsetTarget<ValueFieldOffsetT>(value_field, values_target,
                                          values_present) ||
      !tags_present || !values_present) {
    return false;
  }
  return value.Init(buffer_, tags_target, values_target);
}

inline bool BufferView::GetRoot(TableView& root, bool size_prefixed) const {
  // Never leave a view from a previous buffer usable after root validation
  // fails. Callers commonly reuse output parameters across messages.
  root = TableView();
  if (size_prefixed) {
    uoffset_t declared_size;
    if (!Read(0, declared_size) ||
        static_cast<size_t>(declared_size) > size() - sizeof(uoffset_t)) {
      return false;
    }
    BufferView payload(
        std::next(data_, static_cast<ptrdiff_t>(sizeof(uoffset_t))),
        static_cast<size_t>(declared_size));
    uoffset_t relative;
    if (!payload.Read(0, relative) || relative == 0 ||
        static_cast<size_t>(relative) > payload.size()) {
      return false;
    }
    return root.Init(payload, static_cast<size_t>(relative));
  }

  uoffset_t relative;
  if (!Read(0, relative) || relative == 0 ||
      static_cast<size_t>(relative) > size()) {
    return false;
  }
  return root.Init(*this, static_cast<size_t>(relative));
}

}  // namespace bounded
}  // namespace flatbuffers

#endif  // FLATBUFFERS_BOUNDED_ACCESS_H_
