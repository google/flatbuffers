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

#ifndef FLATBUFFERS_BOUNDED_FLEXBUFFERS_VIEW_H_
#define FLATBUFFERS_BOUNDED_FLEXBUFFERS_VIEW_H_

#include <cstddef>
#include <limits>
#include <string>
#include <vector>

#include "flatbuffers/bounded_access.h"
#include "flatbuffers/bounded_numeric.h"
#include "flatbuffers/flexbuffers_types.h"
#ifndef FLATBUFFERS_PREFER_PRINTF
#include "flatbuffers/number_format.h"
#else
#include <cmath>
#include <iomanip>
#include <ostream>
#include <streambuf>
#endif

namespace flatbuffers {
namespace bounded {

class FlexBufferView;
class FlexVectorView;
class FlexTypedVectorView;

inline bool ReadFlexUnsigned(const BufferView& buffer, size_t offset,
                             uint8_t width, uint64_t& value) {
  switch (width) {
    case 1: {
      uint8_t result;
      if (!buffer.Read(offset, result)) return false;
      value = result;
      return true;
    }
    case 2: {
      uint16_t result;
      if (!buffer.Read(offset, result)) return false;
      value = result;
      return true;
    }
    case 4: {
      uint32_t result;
      if (!buffer.Read(offset, result)) return false;
      value = result;
      return true;
    }
    case 8:
      return buffer.Read(offset, value);
    default:
      return false;
  }
}

inline bool ReadFlexSigned(const BufferView& buffer, size_t offset,
                           uint8_t width, int64_t& value) {
  switch (width) {
    case 1: {
      int8_t result;
      if (!buffer.Read(offset, result)) return false;
      value = result;
      return true;
    }
    case 2: {
      int16_t result;
      if (!buffer.Read(offset, result)) return false;
      value = result;
      return true;
    }
    case 4: {
      int32_t result;
      if (!buffer.Read(offset, result)) return false;
      value = result;
      return true;
    }
    case 8:
      return buffer.Read(offset, value);
    default:
      return false;
  }
}

inline bool ReadFlexFloating(const BufferView& buffer, size_t offset,
                             uint8_t width, double& value) {
  if (width == 1) {
    int8_t result;
    if (!buffer.Read(offset, result)) return false;
    value = result;
    return true;
  }
  if (width == 2) {
    int16_t result;
    if (!buffer.Read(offset, result)) return false;
    value = result;
    return true;
  }
  if (width == 4) {
    float result;
    if (!buffer.Read(offset, result)) return false;
    value = result;
    return true;
  }
  if (width == 8) return buffer.Read(offset, value);
  return false;
}

// A verified value slot within a bounded FlexBuffers container.
class FlexValueView {
 public:
  FlexValueView()
      : buffer_(),
        slot_offset_(0),
        parent_width_(0),
        packed_type_(0),
        valid_(false) {}

  bool GetInt(int64_t& value) const {
    size_t offset;
    uint8_t width;
    int64_t result;
    if (!GetValueRange(flexbuffers::FBT_INT, flexbuffers::FBT_INDIRECT_INT,
                       offset, width) ||
        !ReadValidatedSigned(offset, width, result)) {
      return false;
    }
    value = result;
    return true;
  }

  // Parses this serialized string within its verified extent.
  bool GetIntFromString(int64_t& value, int base = 10) const {
    StringView string;
    const char* data;
    size_t length;
    int64_t result;
    if (!GetString(string) || !string.GetSpan(data, length) ||
        !bounded::ParseInteger(span<const char>(data, length), &result, base)) {
      return false;
    }
    value = result;
    return true;
  }

  bool GetUIntFromString(uint64_t& value, int base = 10) const {
    StringView string;
    const char* data;
    size_t length;
    uint64_t result;
    if (!GetString(string) || !string.GetSpan(data, length) ||
        !bounded::ParseInteger(span<const char>(data, length), &result, base)) {
      return false;
    }
    value = result;
    return true;
  }

  bool GetUInt(uint64_t& value) const {
    size_t offset;
    uint8_t width;
    uint64_t result;
    if (!GetValueRange(flexbuffers::FBT_UINT, flexbuffers::FBT_INDIRECT_UINT,
                       offset, width) ||
        !ReadValidatedUnsigned(offset, width, result)) {
      return false;
    }
    value = result;
    return true;
  }

  bool GetBool(bool& value) const {
    size_t offset;
    uint8_t width;
    uint64_t result;
    if (!GetValueRange(flexbuffers::FBT_BOOL, flexbuffers::FBT_BOOL, offset,
                       width) ||
        !ReadValidatedUnsigned(offset, width, result)) {
      return false;
    }
    value = result != 0;
    return true;
  }

  bool GetDouble(double& value) const {
    size_t offset;
    uint8_t width;
    double result;
    if (!GetValueRange(flexbuffers::FBT_FLOAT, flexbuffers::FBT_INDIRECT_FLOAT,
                       offset, width) ||
        !ReadValidatedFloating(offset, width, result)) {
      return false;
    }
    value = result;
    return true;
  }

  bool GetString(StringView& value) const {
    value = StringView();
    size_t offset;
    uint8_t width;
    if (!GetValueRange(flexbuffers::FBT_STRING, flexbuffers::FBT_STRING, offset,
                       width) ||
        offset < width) {
      return false;
    }
    uint64_t encoded_length;
    if (!ReadFlexUnsigned(buffer_, offset - width, width, encoded_length) ||
        encoded_length >=
            static_cast<uint64_t>((std::numeric_limits<uoffset_t>::max)())) {
      return false;
    }
    const size_t length = static_cast<size_t>(encoded_length);
    if (length == (std::numeric_limits<size_t>::max)() ||
        !buffer_.Contains(offset, length + 1) ||
        !value.InitBytes(buffer_, offset, length, false)) {
      return false;
    }
    return true;
  }

  flexbuffers::Type type() const {
    return valid_ ? GetType() : flexbuffers::FBT_NULL;
  }

  bool GetKey(StringView& value) const {
    value = StringView();
    size_t offset;
    uint8_t width;
    if (!GetValueRange(flexbuffers::FBT_KEY, flexbuffers::FBT_KEY, offset,
                       width)) {
      return false;
    }
    size_t length = 0;
    for (;;) {
      if (length >=
              static_cast<size_t>((std::numeric_limits<uoffset_t>::max)()) ||
          offset > (std::numeric_limits<size_t>::max)() - length) {
        return false;
      }
      uint8_t character;
      if (!buffer_.GetByte(offset + length, character)) return false;
      if (!character) break;
      ++length;
    }
    value.buffer_ = buffer_;
    value.data_offset_ = offset;
    value.length_ = length;
    return true;
  }

  bool GetBlob(StringView& value) const {
    value = StringView();
    size_t offset;
    uint8_t width;
    if (!GetValueRange(flexbuffers::FBT_BLOB, flexbuffers::FBT_BLOB, offset,
                       width) ||
        offset < width) {
      return false;
    }
    uint64_t encoded_length;
    if (!ReadFlexUnsigned(buffer_, offset - width, width, encoded_length) ||
        encoded_length >
            static_cast<uint64_t>((std::numeric_limits<size_t>::max)())) {
      return false;
    }
    return value.InitBytes(buffer_, offset, static_cast<size_t>(encoded_length),
                           false);
  }

  bool IsMap() const { return valid_ && GetType() == flexbuffers::FBT_MAP; }
  bool IsVector() const {
    return valid_ && GetType() == flexbuffers::FBT_VECTOR;
  }
  bool IsTypedVector() const {
    return valid_ && (flexbuffers::IsTypedVector(GetType()) ||
                      flexbuffers::IsFixedTypedVector(GetType()));
  }
  bool IsNull() const { return valid_ && GetType() == flexbuffers::FBT_NULL; }
  bool GetMap(FlexMapView& value) const;
  bool GetVector(FlexVectorView& value) const;
  bool GetTypedVector(FlexTypedVectorView& value) const;

 private:
  flexbuffers::Type GetType() const {
    return static_cast<flexbuffers::Type>(packed_type_ >> 2);
  }

  // Called only after the containing vector has validated this complete slot
  // and its packed type byte against the immutable backing extent.
  bool InitValidated(const BufferView& buffer, size_t slot_offset,
                     uint8_t parent_width, uint8_t packed_type) {
    Reset();
    buffer_ = buffer;
    slot_offset_ = static_cast<uoffset_t>(slot_offset);
    parent_width_ = parent_width;
    packed_type_ = packed_type;
    valid_ = true;
    return true;
  }

  void Reset() {
    buffer_ = BufferView();
    slot_offset_ = 0;
    parent_width_ = 0;
    packed_type_ = 0;
    valid_ = false;
  }

  bool ReadValidatedUnsigned(size_t offset, uint8_t width,
                             uint64_t& value) const {
    switch (width) {
      case 1: {
        uint8_t result;
        if (!buffer_.ReadInValidatedRange(offset, result)) return false;
        value = result;
        return true;
      }
      case 2: {
        uint16_t result;
        if (!buffer_.ReadInValidatedRange(offset, result)) return false;
        value = result;
        return true;
      }
      case 4: {
        uint32_t result;
        if (!buffer_.ReadInValidatedRange(offset, result)) return false;
        value = result;
        return true;
      }
      case 8:
        return buffer_.ReadInValidatedRange(offset, value);
      default:
        return false;
    }
  }

  bool ReadValidatedSigned(size_t offset, uint8_t width, int64_t& value) const {
    switch (width) {
      case 1: {
        int8_t result;
        if (!buffer_.ReadInValidatedRange(offset, result)) return false;
        value = result;
        return true;
      }
      case 2: {
        int16_t result;
        if (!buffer_.ReadInValidatedRange(offset, result)) return false;
        value = result;
        return true;
      }
      case 4: {
        int32_t result;
        if (!buffer_.ReadInValidatedRange(offset, result)) return false;
        value = result;
        return true;
      }
      case 8:
        return buffer_.ReadInValidatedRange(offset, value);
      default:
        return false;
    }
  }

  bool ReadValidatedFloating(size_t offset, uint8_t width,
                             double& value) const {
    if (width == 1) {
      int8_t result;
      if (!buffer_.ReadInValidatedRange(offset, result)) return false;
      value = result;
      return true;
    }
    if (width == 2) {
      int16_t result;
      if (!buffer_.ReadInValidatedRange(offset, result)) return false;
      value = result;
      return true;
    }
    if (width == 4) {
      float result;
      if (!buffer_.ReadInValidatedRange(offset, result)) return false;
      value = result;
      return true;
    }
    if (width == 8) return buffer_.ReadInValidatedRange(offset, value);
    return false;
  }

  bool GetValueRange(flexbuffers::Type direct_type,
                     flexbuffers::Type indirect_type, size_t& offset,
                     uint8_t& width) const {
    if (!valid_) return false;
    const flexbuffers::Type type = GetType();
    if (type == direct_type && (direct_type != indirect_type ||
                                direct_type == flexbuffers::FBT_BOOL)) {
      offset = static_cast<size_t>(slot_offset_);
      width = parent_width_;
      return true;
    }
    if (type != indirect_type) return false;

    uint64_t relative_offset;
    if (!ReadValidatedUnsigned(static_cast<size_t>(slot_offset_), parent_width_,
                               relative_offset) ||
        relative_offset > slot_offset_) {
      return false;
    }
    offset = static_cast<size_t>(slot_offset_) -
             static_cast<size_t>(relative_offset);
    width = static_cast<uint8_t>(1U << (packed_type_ & 3));
    // Containers may legally be empty: their offset identifies a prefix
    // immediately before the payload, and a full element-width range need not
    // exist when the element count is zero. Their validators check each
    // prefix and non-empty payload range before reading it.
    const bool is_container = indirect_type == flexbuffers::FBT_VECTOR ||
                              indirect_type == flexbuffers::FBT_MAP ||
                              flexbuffers::IsTypedVector(indirect_type) ||
                              flexbuffers::IsFixedTypedVector(indirect_type);
    return indirect_type == flexbuffers::FBT_KEY ||
           indirect_type == flexbuffers::FBT_STRING || is_container ||
           buffer_.Contains(offset, width);
  }

  BufferView buffer_;
  uoffset_t slot_offset_;
  uint8_t parent_width_;
  uint8_t packed_type_;
  bool valid_;

  friend class FlexMapView;
  friend class FlexVectorView;
  friend class FlexTypedVectorView;
  friend class FlexBufferView;
  friend class MutableFlexBufferView;
};

inline bool IsFlexByteWidth(uint64_t width) {
  return width == 1 || width == 2 || width == 4 || width == 8;
}

// A non-owning map view that retains the checked locations of its key and
// value vectors instead of calling the pointer-only legacy Map accessors.
class FlexMapView {
 public:
  FlexMapView()
      : buffer_(),
        keys_offset_(0),
        values_offset_(0),
        length_(0),
        keys_width_(0),
        values_width_(0),
        valid_(false),
#if defined(__LP64__) || defined(_WIN64)
        packed_types_offset_(0),
        keys_end_offset_(0)
#endif
  {
  }

  size_t size() const { return valid_ ? length_ : 0; }
  bool empty() const { return size() == 0; }

  bool GetInt(const std::string& key, int64_t& value) const;
  bool GetUInt(const std::string& key, uint64_t& value) const;
  bool GetBool(const std::string& key, bool& value) const;
  bool GetDouble(const std::string& key, double& value) const;
  bool GetString(const std::string& key, StringView& value) const;

  bool GetVectorInt(const std::string& key, size_t index, int64_t& value) const;
  bool GetVector(const std::string& key, FlexVectorView& value) const;
  bool GetMap(const std::string& key, FlexMapView& value) const;

  // Look up a key using its carried byte extent. This supports a query that
  // is itself a view into serialized data without creating a C string or a
  // temporary std::string.
  bool GetValue(const StringView& key, FlexValueView& value) const;

  // Iterate the serialized map in its stored key order without copying data.
  bool GetKey(size_t index, StringView& key) const;
  bool GetValue(size_t index, FlexValueView& value) const;

 private:
  void Reset() {
    buffer_ = BufferView();
    keys_offset_ = 0;
    values_offset_ = 0;
    length_ = 0;
    keys_width_ = 0;
    values_width_ = 0;
#if defined(__LP64__) || defined(_WIN64)
    packed_types_offset_ = 0;
    keys_end_offset_ = 0;
#endif
    valid_ = false;
  }

  bool Init(const FlexValueView& value) {
    if (!value.IsMap()) {
      Reset();
      return false;
    }
    return InitRange(value.buffer_, static_cast<size_t>(value.slot_offset_),
                     value.parent_width_,
                     static_cast<uint8_t>(1U << (value.packed_type_ & 3)));
  }

  bool InitRange(const BufferView& buffer, size_t slot_offset,
                 uint8_t parent_width, uint8_t values_width) {
    Reset();
    uint64_t relative_offset;
    if (!IsFlexByteWidth(values_width) ||
        !ReadFlexUnsigned(buffer, slot_offset, parent_width, relative_offset) ||
        relative_offset > slot_offset) {
      return false;
    }
    const size_t values_offset =
        slot_offset - static_cast<size_t>(relative_offset);
    if (values_offset < static_cast<size_t>(values_width) * 3) return false;
    const size_t keys_slot =
        values_offset - static_cast<size_t>(values_width) * 3;
    uint64_t relative_keys_offset;
    uint64_t encoded_keys_width;
    uint64_t encoded_values_length;
    if (!ReadFlexUnsigned(buffer, keys_slot, values_width,
                          relative_keys_offset) ||
        !ReadFlexUnsigned(buffer, keys_slot + values_width, values_width,
                          encoded_keys_width) ||
        !ReadFlexUnsigned(buffer, values_offset - values_width, values_width,
                          encoded_values_length) ||
        relative_keys_offset > keys_slot ||
        !IsFlexByteWidth(encoded_keys_width) ||
        encoded_values_length >=
            static_cast<uint64_t>((std::numeric_limits<uoffset_t>::max)())) {
      return false;
    }
    const size_t keys_offset =
        keys_slot - static_cast<size_t>(relative_keys_offset);
    const uint8_t keys_width = static_cast<uint8_t>(encoded_keys_width);
    if (keys_offset < keys_width) return false;
    uint64_t encoded_keys_length;
    if (!ReadFlexUnsigned(buffer, keys_offset - keys_width, keys_width,
                          encoded_keys_length) ||
        encoded_keys_length != encoded_values_length ||
        !buffer.Contains(values_offset, 0) ||
        !buffer.Contains(keys_offset, 0)) {
      return false;
    }
    const size_t length = static_cast<size_t>(encoded_values_length);
    const size_t remaining_values = buffer.size() - values_offset;
    if (length > remaining_values / values_width) return false;
    const size_t value_bytes = length * values_width;
    const size_t packed_types_offset = values_offset + value_bytes;
    if (!buffer.Contains(packed_types_offset, length)) return false;
    const size_t remaining_keys = buffer.size() - keys_offset;
    if (length > remaining_keys / keys_width) return false;
    const size_t keys_end_offset = keys_offset + length * keys_width;
    buffer_ = buffer;
    keys_offset_ = static_cast<uoffset_t>(keys_offset);
    values_offset_ = static_cast<uoffset_t>(values_offset);
    length_ = static_cast<uoffset_t>(length);
    keys_width_ = keys_width;
    values_width_ = values_width;
#if defined(__LP64__) || defined(_WIN64)
    packed_types_offset_ = packed_types_offset;
    keys_end_offset_ = keys_end_offset;
#endif
    valid_ = true;
    return true;
  }

  bool CompareKey(size_t index, const char* key, size_t key_length,
                  int& comparison) const {
#if defined(__LP64__) || defined(_WIN64)
    const size_t slot_offset =
        static_cast<size_t>(keys_end_offset_) -
        (static_cast<size_t>(length_) - index) * keys_width_;
#else
    const size_t slot_offset =
        static_cast<size_t>(keys_offset_) + index * keys_width_;
#endif
    uint64_t relative_offset;
    switch (keys_width_) {
      case 1:
        relative_offset = buffer_.GetByteInValidatedRange(slot_offset);
        break;
      case 2: {
        uint16_t encoded;
        if (!buffer_.ReadInValidatedRange(slot_offset, encoded)) return false;
        relative_offset = encoded;
        break;
      }
      case 4: {
        uint32_t encoded;
        if (!buffer_.ReadInValidatedRange(slot_offset, encoded)) return false;
        relative_offset = encoded;
        break;
      }
      case 8:
        if (!buffer_.ReadInValidatedRange(slot_offset, relative_offset)) {
          return false;
        }
        break;
      default:
        return false;
    }
    if (relative_offset > slot_offset ||
        key_length >
            static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)())) {
      return false;
    }
    const size_t key_offset =
        slot_offset - static_cast<size_t>(relative_offset);
    const size_t remaining = buffer_.size() - key_offset;
    size_t stored_length = 0;
    uint8_t stored_character = 0;
    for (; stored_length < remaining; ++stored_length) {
      if (!buffer_.GetByte(key_offset + stored_length, stored_character)) {
        return false;
      }
      if (stored_character == 0) break;
    }
    if (stored_length == remaining) return false;

    const size_t compare_length = (std::min)(key_length, stored_length);
    const uint8_t* stored_key = nullptr;
    if (!buffer_.GetSpan(key_offset, stored_length, stored_key)) return false;
    const int result = compare_length
                           ? std::char_traits<char>::compare(
                                 key, reinterpret_cast<const char*>(stored_key),
                                 compare_length)
                           : 0;
    if (result) {
      comparison = result < 0 ? 1 : -1;
      return true;
    }
    comparison = key_length == stored_length  ? 0
                 : key_length < stored_length ? 1
                                              : -1;
    return true;
  }

  bool FindKey(const std::string& key, size_t& index) const {
    if (!valid_) return false;
    const size_t terminator = key.find('\0');
    const size_t key_length =
        terminator == std::string::npos ? key.size() : terminator;
    return FindKey(key.data(), key_length, index);
  }

  bool FindKey(const char* key, size_t key_length, size_t& index) const {
    if (!valid_ || (!key && key_length)) return false;
    size_t first = 0;
    size_t last = length_;
    while (first < last) {
      const size_t middle = first + (last - first) / 2;
      int comparison;
      if (!CompareKey(middle, key, key_length, comparison)) return false;
      if (comparison < 0) {
        first = middle + 1;
      } else if (comparison > 0) {
        last = middle;
      } else {
        index = middle;
        return true;
      }
    }
    return false;
  }

  bool GetValueAt(size_t index, FlexValueView& value) const {
    if (!valid_ || index >= length_) return false;
    const size_t values_offset = static_cast<size_t>(values_offset_);
    const size_t slot_offset = values_offset + index * values_width_;
#if defined(__LP64__) || defined(_WIN64)
    const size_t packed_types_offset =
        static_cast<size_t>(packed_types_offset_);
#else
    const size_t packed_types_offset =
        values_offset + static_cast<size_t>(length_) * values_width_;
#endif
    const uint8_t packed_type =
        buffer_.GetByteInValidatedRange(packed_types_offset + index);
    return value.InitValidated(buffer_, slot_offset, values_width_,
                               packed_type);
  }

  BufferView buffer_;
  uoffset_t keys_offset_;
  uoffset_t values_offset_;
  uoffset_t length_;
  uint8_t keys_width_;
  uint8_t values_width_;
  bool valid_;
#if defined(__LP64__) || defined(_WIN64)
  // Cache validated table boundaries while retaining the view's 48-byte size.
  size_t packed_types_offset_;
  size_t keys_end_offset_;
#endif

  friend class FlexBufferView;
  friend class FlexVectorView;
  friend class FlexValueView;
};

// A verified, non-owning view of an untyped FlexBuffers vector. It carries the
// same backing extent as its root/map view and performs checked, typed access
// without copying vector elements.
class FlexVectorView {
 public:
  FlexVectorView()
      : buffer_(), data_offset_(0), length_(0), byte_width_(0), valid_(false) {}

  size_t size() const { return valid_ ? length_ : 0; }
  bool empty() const { return size() == 0; }

  bool GetInt(size_t index, int64_t& value) const {
    size_t offset;
    uint8_t width;
    int64_t result;
    if (!GetElementValueRange(index, flexbuffers::FBT_INT,
                              flexbuffers::FBT_INDIRECT_INT, offset, width) ||
        !ReadVectorSigned(offset, width, result)) {
      return false;
    }
    value = result;
    return true;
  }

  bool GetUInt(size_t index, uint64_t& value) const {
    size_t offset;
    uint8_t width;
    uint64_t result;
    if (!GetElementValueRange(index, flexbuffers::FBT_UINT,
                              flexbuffers::FBT_INDIRECT_UINT, offset, width) ||
        !ReadVectorUnsigned(offset, width, result)) {
      return false;
    }
    value = result;
    return true;
  }

  bool GetBool(size_t index, bool& value) const {
    size_t offset;
    uint8_t width;
    uint64_t result;
    if (!GetElementValueRange(index, flexbuffers::FBT_BOOL,
                              flexbuffers::FBT_BOOL, offset, width) ||
        !ReadVectorUnsigned(offset, width, result)) {
      return false;
    }
    value = result != 0;
    return true;
  }

  bool GetDouble(size_t index, double& value) const {
    size_t offset;
    uint8_t width;
    double result;
    if (!GetElementValueRange(index, flexbuffers::FBT_FLOAT,
                              flexbuffers::FBT_INDIRECT_FLOAT, offset, width) ||
        !ReadVectorFloating(offset, width, result)) {
      return false;
    }
    value = result;
    return true;
  }

  bool GetString(size_t index, StringView& value) const {
    value = StringView();
    size_t offset;
    uint8_t width;
    if (!GetElementValueRange(index, flexbuffers::FBT_STRING,
                              flexbuffers::FBT_STRING, offset, width) ||
        offset < width) {
      return false;
    }
    uint64_t encoded_length;
    if (!ReadFlexUnsigned(buffer_, offset - width, width, encoded_length) ||
        encoded_length >=
            static_cast<uint64_t>((std::numeric_limits<uoffset_t>::max)())) {
      return false;
    }
    const size_t length = static_cast<size_t>(encoded_length);
    if (length == (std::numeric_limits<size_t>::max)() ||
        !buffer_.Contains(offset, length + 1)) {
      return false;
    }
    value.buffer_ = buffer_;
    value.data_offset_ = static_cast<uoffset_t>(offset);
    value.length_ = static_cast<uoffset_t>(length);
    return true;
  }

  bool GetMap(size_t index, FlexMapView& value) const;
  bool GetVector(size_t index, FlexVectorView& value) const;
  bool GetValue(size_t index, FlexValueView& value) const;

 private:
  void Reset() {
    buffer_ = BufferView();
    data_offset_ = 0;
    length_ = 0;
    byte_width_ = 0;
    valid_ = false;
  }

  bool Init(const FlexValueView& value) {
    if (!value.IsVector()) {
      Reset();
      return false;
    }
    return InitRange(value.buffer_, static_cast<size_t>(value.slot_offset_),
                     value.parent_width_,
                     static_cast<uint8_t>(1U << (value.packed_type_ & 3)));
  }

  bool InitRange(const BufferView& buffer, size_t slot_offset,
                 uint8_t parent_width, uint8_t byte_width) {
    Reset();
    uint64_t relative_offset;
    if (!IsFlexByteWidth(byte_width) ||
        !ReadFlexUnsigned(buffer, slot_offset, parent_width, relative_offset) ||
        relative_offset > slot_offset) {
      return false;
    }
    const size_t data_offset =
        slot_offset - static_cast<size_t>(relative_offset);
    if (data_offset < byte_width) return false;
    uint64_t encoded_length;
    if (!ReadFlexUnsigned(buffer, data_offset - byte_width, byte_width,
                          encoded_length) ||
        encoded_length >=
            static_cast<uint64_t>((std::numeric_limits<uoffset_t>::max)()) ||
        !buffer.Contains(data_offset, 0)) {
      return false;
    }
    const size_t length = static_cast<size_t>(encoded_length);
    const size_t remaining = buffer.size() - data_offset;
    if (length > remaining / byte_width) return false;
    const size_t element_bytes = length * byte_width;
    const size_t packed_types_offset = data_offset + element_bytes;
    if (!buffer.Contains(packed_types_offset, length)) return false;
    buffer_ = buffer;
    data_offset_ = static_cast<uoffset_t>(data_offset);
    length_ = static_cast<uoffset_t>(length);
    byte_width_ = byte_width;
    valid_ = true;
    return true;
  }

  bool GetElementSlot(size_t index, size_t& slot_offset,
                      uint8_t& packed_type) const {
    if (!valid_ || index >= length_) return false;
    const size_t data_offset = static_cast<size_t>(data_offset_);
    const size_t length = static_cast<size_t>(length_);
    const size_t element_bytes = length * byte_width_;
    const size_t packed_types_offset = data_offset + element_bytes;
    slot_offset = data_offset + index * byte_width_;
    return buffer_.ReadInValidatedRange(packed_types_offset + index,
                                        packed_type);
  }

  bool GetElementValueRange(size_t index, flexbuffers::Type direct_type,
                            flexbuffers::Type indirect_type, size_t& offset,
                            uint8_t& width) const {
    size_t slot_offset;
    uint8_t packed_type;
    if (!GetElementSlot(index, slot_offset, packed_type)) return false;
    const flexbuffers::Type type =
        static_cast<flexbuffers::Type>(packed_type >> 2);
    if (type == direct_type && (direct_type != indirect_type ||
                                direct_type == flexbuffers::FBT_BOOL)) {
      offset = slot_offset;
      width = byte_width_;
      return true;
    }
    if (type != indirect_type) return false;

    uint64_t relative_offset;
    if (!ReadVectorUnsigned(slot_offset, byte_width_, relative_offset) ||
        relative_offset > slot_offset) {
      return false;
    }
    offset = slot_offset - static_cast<size_t>(relative_offset);
    width = static_cast<uint8_t>(1U << (packed_type & 3));
    // Containers may legally be empty: their offset identifies a prefix
    // immediately before the payload, and a full element-width range need not
    // exist when the element count is zero. Their validators check each
    // prefix and non-empty payload range before reading it.
    const bool is_container = indirect_type == flexbuffers::FBT_VECTOR ||
                              indirect_type == flexbuffers::FBT_MAP ||
                              flexbuffers::IsTypedVector(indirect_type) ||
                              flexbuffers::IsFixedTypedVector(indirect_type);
    return indirect_type == flexbuffers::FBT_KEY ||
           indirect_type == flexbuffers::FBT_STRING || is_container ||
           buffer_.Contains(offset, width);
  }

  bool ReadVectorUnsigned(size_t offset, uint8_t width, uint64_t& value) const {
    switch (width) {
      case 1: {
        uint8_t result;
        if (!buffer_.ReadInValidatedRange(offset, result)) return false;
        value = result;
        return true;
      }
      case 2: {
        uint16_t result;
        if (!buffer_.ReadInValidatedRange(offset, result)) return false;
        value = result;
        return true;
      }
      case 4: {
        uint32_t result;
        if (!buffer_.ReadInValidatedRange(offset, result)) return false;
        value = result;
        return true;
      }
      case 8:
        return buffer_.ReadInValidatedRange(offset, value);
      default:
        return false;
    }
  }

  bool ReadVectorSigned(size_t offset, uint8_t width, int64_t& value) const {
    switch (width) {
      case 1: {
        int8_t result;
        if (!buffer_.ReadInValidatedRange(offset, result)) return false;
        value = result;
        return true;
      }
      case 2: {
        int16_t result;
        if (!buffer_.ReadInValidatedRange(offset, result)) return false;
        value = result;
        return true;
      }
      case 4: {
        int32_t result;
        if (!buffer_.ReadInValidatedRange(offset, result)) return false;
        value = result;
        return true;
      }
      case 8:
        return buffer_.ReadInValidatedRange(offset, value);
      default:
        return false;
    }
  }

  bool ReadVectorFloating(size_t offset, uint8_t width, double& value) const {
    if (width == 1) {
      int8_t result;
      if (!buffer_.ReadInValidatedRange(offset, result)) return false;
      value = result;
      return true;
    }
    if (width == 2) {
      int16_t result;
      if (!buffer_.ReadInValidatedRange(offset, result)) return false;
      value = result;
      return true;
    }
    if (width == 4) {
      float result;
      if (!buffer_.ReadInValidatedRange(offset, result)) return false;
      value = result;
      return true;
    }
    if (width == 8) return buffer_.ReadInValidatedRange(offset, value);
    return false;
  }

  bool GetElementValue(size_t index, FlexValueView& value) const {
    size_t slot_offset;
    uint8_t packed_type;
    return GetElementSlot(index, slot_offset, packed_type) &&
           value.InitValidated(buffer_, slot_offset, byte_width_, packed_type);
  }

  BufferView buffer_;
  uoffset_t data_offset_;
  uoffset_t length_;
  uint8_t byte_width_;
  bool valid_;

  friend class FlexBufferView;
  friend class FlexMapView;
  friend class FlexValueView;
};

// A non-owning bounded view of numeric and NUL-terminated key typed vectors,
// including fixed numeric tuples. Deprecated string vectors use legacy key
// semantics and are exposed as bounded keys.
class FlexTypedVectorView {
 public:
  FlexTypedVectorView()
      : buffer_(),
        data_offset_(0),
        length_(0),
        byte_width_(0),
        element_type_(flexbuffers::FBT_NULL),
        valid_(false) {}

  size_t size() const { return valid_ ? length_ : 0; }
  bool empty() const { return size() == 0; }

  bool GetValue(size_t index, FlexValueView& value) const {
    if (!valid_ || element_type_ == flexbuffers::FBT_KEY || index >= length_) {
      return false;
    }
    const size_t offset =
        static_cast<size_t>(data_offset_) + index * byte_width_;
    const uint8_t packed_type =
        static_cast<uint8_t>(static_cast<uint8_t>(element_type_) << 2);
    return value.InitValidated(buffer_, offset, byte_width_, packed_type);
  }

  bool GetKey(size_t index, StringView& key) const {
    key = StringView();
    if (!valid_ || element_type_ != flexbuffers::FBT_KEY || index >= length_) {
      return false;
    }
    const size_t slot_offset =
        static_cast<size_t>(data_offset_) + index * byte_width_;
    uint64_t relative_offset;
    if (!ReadFlexUnsigned(buffer_, slot_offset, byte_width_, relative_offset) ||
        relative_offset > slot_offset) {
      return false;
    }
    const size_t key_offset =
        slot_offset - static_cast<size_t>(relative_offset);
    size_t key_length = 0;
    for (;;) {
      if (key_length >=
              static_cast<size_t>((std::numeric_limits<uoffset_t>::max)()) ||
          key_offset > (std::numeric_limits<size_t>::max)() - key_length) {
        return false;
      }
      uint8_t character;
      if (!buffer_.GetByte(key_offset + key_length, character)) return false;
      if (character == 0) break;
      ++key_length;
    }
    key.buffer_ = buffer_;
    key.data_offset_ = key_offset;
    key.length_ = key_length;
    return true;
  }

  bool GetInt(size_t index, int64_t& value) const {
    FlexValueView element;
    return GetValue(index, element) && element.GetInt(value);
  }
  bool GetUInt(size_t index, uint64_t& value) const {
    FlexValueView element;
    return GetValue(index, element) && element.GetUInt(value);
  }
  bool GetBool(size_t index, bool& value) const {
    FlexValueView element;
    return GetValue(index, element) && element.GetBool(value);
  }
  bool GetDouble(size_t index, double& value) const {
    FlexValueView element;
    return GetValue(index, element) && element.GetDouble(value);
  }

 private:
  void Reset() {
    buffer_ = BufferView();
    data_offset_ = 0;
    length_ = 0;
    byte_width_ = 0;
    element_type_ = flexbuffers::FBT_NULL;
    valid_ = false;
  }

  bool Init(const FlexValueView& value) {
    Reset();
    if (!value.IsTypedVector()) return false;
    const flexbuffers::Type vector_type = value.GetType();
    flexbuffers::Type element_type;
    size_t length = 0;
    const bool fixed = flexbuffers::IsFixedTypedVector(vector_type);
    if (fixed) {
      uint8_t fixed_length = 0;
      element_type = flexbuffers::ToFixedTypedVectorElementType(vector_type,
                                                                &fixed_length);
      length = fixed_length;
    } else {
      element_type = flexbuffers::ToTypedVectorElementType(vector_type);
      if (vector_type == flexbuffers::FBT_VECTOR_STRING_DEPRECATED) {
        element_type = flexbuffers::FBT_KEY;
      }
    }
    if (element_type != flexbuffers::FBT_KEY &&
        element_type != flexbuffers::FBT_INT &&
        element_type != flexbuffers::FBT_UINT &&
        element_type != flexbuffers::FBT_FLOAT &&
        element_type != flexbuffers::FBT_BOOL) {
      return false;
    }

    const size_t slot_offset = static_cast<size_t>(value.slot_offset_);
    const uint8_t byte_width =
        static_cast<uint8_t>(1U << (value.packed_type_ & 3));
    uint64_t relative_offset;
    if (!IsFlexByteWidth(byte_width) ||
        !ReadFlexUnsigned(value.buffer_, slot_offset, value.parent_width_,
                          relative_offset) ||
        relative_offset > slot_offset) {
      return false;
    }
    const size_t data_offset =
        slot_offset - static_cast<size_t>(relative_offset);
    if (!fixed) {
      if (data_offset < byte_width) return false;
      uint64_t encoded_length;
      if (!ReadFlexUnsigned(value.buffer_, data_offset - byte_width, byte_width,
                            encoded_length) ||
          encoded_length >=
              static_cast<uint64_t>((std::numeric_limits<uoffset_t>::max)())) {
        return false;
      }
      length = static_cast<size_t>(encoded_length);
    }
    if (!value.buffer_.Contains(data_offset, 0) ||
        length > (value.buffer_.size() - data_offset) / byte_width) {
      return false;
    }
    buffer_ = value.buffer_;
    data_offset_ = static_cast<uoffset_t>(data_offset);
    length_ = static_cast<uoffset_t>(length);
    byte_width_ = byte_width;
    element_type_ = element_type;
    valid_ = true;
    return true;
  }

  BufferView buffer_;
  uoffset_t data_offset_;
  uoffset_t length_;
  uint8_t byte_width_;
  flexbuffers::Type element_type_;
  bool valid_;

  friend class FlexValueView;
  friend class FlexBufferView;
};

inline bool FlexValueView::GetMap(FlexMapView& value) const {
  return value.Init(*this);
}

inline bool FlexValueView::GetVector(FlexVectorView& value) const {
  return value.Init(*this);
}

inline bool FlexValueView::GetTypedVector(FlexTypedVectorView& value) const {
  return value.Init(*this);
}

inline bool FlexVectorView::GetMap(size_t index, FlexMapView& value) const {
  value.Reset();
  FlexValueView element;
  return GetElementValue(index, element) && element.GetMap(value);
}

inline bool FlexVectorView::GetVector(size_t index,
                                      FlexVectorView& value) const {
  value.Reset();
  FlexValueView element;
  return GetElementValue(index, element) && element.GetVector(value);
}

inline bool FlexMapView::GetKey(size_t index, StringView& key) const {
  key = StringView();
  if (!valid_ || index >= length_) return false;

#if defined(__LP64__) || defined(_WIN64)
  const size_t slot_offset =
      static_cast<size_t>(keys_end_offset_) -
      (static_cast<size_t>(length_ - index) * keys_width_);
#else
  const size_t keys_offset = static_cast<size_t>(keys_offset_);
  if (index >
      ((std::numeric_limits<size_t>::max)() - keys_offset) / keys_width_) {
    return false;
  }
  const size_t slot_offset = keys_offset + index * keys_width_;
#endif
  uint64_t relative_offset = 0;
  switch (keys_width_) {
    case 1: {
      uint8_t encoded;
      if (!buffer_.ReadInValidatedRange(slot_offset, encoded)) return false;
      relative_offset = encoded;
      break;
    }
    case 2: {
      uint16_t encoded;
      if (!buffer_.ReadInValidatedRange(slot_offset, encoded)) return false;
      relative_offset = encoded;
      break;
    }
    case 4: {
      uint32_t encoded;
      if (!buffer_.ReadInValidatedRange(slot_offset, encoded)) return false;
      relative_offset = encoded;
      break;
    }
    case 8:
      if (!buffer_.ReadInValidatedRange(slot_offset, relative_offset))
        return false;
      break;
    default:
      return false;
  }
  if (relative_offset > slot_offset) return false;
  const size_t key_offset = slot_offset - static_cast<size_t>(relative_offset);
  size_t key_length = 0;
  for (;;) {
    if (key_length >= (std::numeric_limits<uoffset_t>::max)() ||
        key_offset > (std::numeric_limits<size_t>::max)() - key_length) {
      return false;
    }
    uint8_t character = 0;
    if (!buffer_.GetByte(key_offset + key_length, character)) return false;
    if (!character) break;
    ++key_length;
  }
  key.buffer_ = buffer_;
  key.data_offset_ = static_cast<uoffset_t>(key_offset);
  key.length_ = static_cast<uoffset_t>(key_length);
  return true;
}

inline bool FlexMapView::GetValue(size_t index, FlexValueView& value) const {
  return GetValueAt(index, value);
}

inline bool FlexVectorView::GetValue(size_t index, FlexValueView& value) const {
  return GetElementValue(index, value);
}

inline bool FlexMapView::GetInt(const std::string& key, int64_t& value) const {
  size_t index;
  FlexValueView element;
  return FindKey(key, index) && GetValueAt(index, element) &&
         element.GetInt(value);
}

inline bool FlexMapView::GetUInt(const std::string& key,
                                 uint64_t& value) const {
  size_t index;
  FlexValueView element;
  return FindKey(key, index) && GetValueAt(index, element) &&
         element.GetUInt(value);
}

inline bool FlexMapView::GetBool(const std::string& key, bool& value) const {
  size_t index;
  FlexValueView element;
  return FindKey(key, index) && GetValueAt(index, element) &&
         element.GetBool(value);
}

inline bool FlexMapView::GetDouble(const std::string& key,
                                   double& value) const {
  size_t index;
  FlexValueView element;
  return FindKey(key, index) && GetValueAt(index, element) &&
         element.GetDouble(value);
}

inline bool FlexMapView::GetString(const std::string& key,
                                   StringView& value) const {
  value = StringView();
  size_t index;
  FlexValueView element;
  return FindKey(key, index) && GetValueAt(index, element) &&
         element.GetString(value);
}

inline bool FlexMapView::GetValue(const StringView& key,
                                  FlexValueView& value) const {
  value = FlexValueView();
  const char* data = nullptr;
  size_t length = 0;
  size_t index = 0;
  if (!key.GetSpan(data, length)) return false;
  // FlexBuffers keys are NUL-terminated and cannot contain embedded NULs.
  // Reject a string view that would otherwise be ambiguous as a map key.
  for (size_t i = 0; i < length; ++i) {
    char character = 0;
    if (!key.Get(i, character) || character == '\0') return false;
  }
  return FindKey(data, length, index) && GetValueAt(index, value);
}

inline bool FlexMapView::GetVector(const std::string& key,
                                   FlexVectorView& value) const {
  value.Reset();
  size_t index;
  FlexValueView element;
  return FindKey(key, index) && GetValueAt(index, element) &&
         element.GetVector(value);
}

inline bool FlexMapView::GetVectorInt(const std::string& key, size_t index,
                                      int64_t& value) const {
  FlexVectorView vector;
  return GetVector(key, vector) && vector.GetInt(index, value);
}

inline bool FlexMapView::GetMap(const std::string& key,
                                FlexMapView& value) const {
  value.Reset();
  size_t index;
  FlexValueView element;
  return FindKey(key, index) && GetValueAt(index, element) &&
         element.GetMap(value);
}

// A verified, non-owning FlexBuffer view. Creation validates the complete
// buffer once. The serialized bytes must remain alive and immutable for the
// lifetime of this view.
class FlexBufferView {
 public:
  FlexBufferView()
      : buffer_(),
        root_slot_offset_(0),
        root_packed_type_(0),
        root_byte_width_(0) {}

  static bool Create(const uint8_t* data, size_t size, FlexBufferView& output) {
    return Create(data, size, output,
                  static_cast<std::vector<uint8_t>*>(nullptr));
  }

  static bool Create(const uint8_t* data, size_t size, FlexBufferView& output,
                     std::vector<uint8_t>* reuse_tracker) {
    output.Reset();
    if (!data || size < 3 ||
        size >= static_cast<size_t>(FLATBUFFERS_MAX_BUFFER_SIZE)) {
      return false;
    }
    BufferView buffer(data, size);
    if (reuse_tracker) {
      reuse_tracker->clear();
      reuse_tracker->resize(size, 0);
    }

    uint8_t byte_width;
    uint8_t packed_type;
    if (!buffer.GetByte(size - 1, byte_width) ||
        !buffer.GetByte(size - 2, packed_type) ||
        !IsFlexByteWidth(byte_width) || byte_width > size - 2) {
      return false;
    }
    const size_t root_offset = size - 2 - byte_width;
    const uint8_t* root_data;
    if (!buffer.GetSpan(root_offset, byte_width, root_data)) return false;
    output.buffer_ = buffer;
    output.root_slot_offset_ = static_cast<uoffset_t>(root_offset);
    output.root_packed_type_ = packed_type;
    output.root_byte_width_ = byte_width;
    FlexValueView root_value;
    size_t vector_count = 0;
    const bool root_init = output.InitRootValue(root_value);
    const bool tree_valid =
        root_init &&
        output.ValidateTree(root_value, 0, vector_count, reuse_tracker);
    const bool payload_valid =
        tree_valid && output.ValidateRootPayload(root_value);
    if (!payload_valid) {
      output.Reset();
      return false;
    }
    return true;
  }

  static bool Create(const BufferView& buffer, FlexBufferView& output) {
    return Create(buffer.data_, buffer.size_, output);
  }

  static bool Create(const BufferView& buffer, FlexBufferView& output,
                     std::vector<uint8_t>* reuse_tracker) {
    return Create(buffer.data_, buffer.size_, output, reuse_tracker);
  }

  bool IsValid() const { return !buffer_.empty(); }
  bool IsNull() const {
    return buffer_.empty() ||
           static_cast<flexbuffers::Type>(root_packed_type_ >> 2) ==
               flexbuffers::FBT_NULL;
  }

  bool ToString(bool strings_quoted, bool keys_quoted,
                std::string& output) const {
    FlexValueView root_value;
    NumberOutput numbers(output);
    return InitRootValue(root_value) &&
           AppendValue(root_value, strings_quoted, keys_quoted, output, 0,
                       numbers);
  }

  bool GetInt(int64_t& value) const {
    FlexValueView root_value;
    return InitRootValue(root_value) && root_value.GetInt(value);
  }

  bool GetUInt(uint64_t& value) const {
    FlexValueView root_value;
    return InitRootValue(root_value) && root_value.GetUInt(value);
  }

  bool GetIntFromString(int64_t& value, int base = 10) const {
    FlexValueView root_value;
    return InitRootValue(root_value) &&
           root_value.GetIntFromString(value, base);
  }

  bool GetUIntFromString(uint64_t& value, int base = 10) const {
    FlexValueView root_value;
    return InitRootValue(root_value) &&
           root_value.GetUIntFromString(value, base);
  }

  bool GetBool(bool& value) const {
    FlexValueView root_value;
    return InitRootValue(root_value) && root_value.GetBool(value);
  }

  bool GetDouble(double& value) const {
    FlexValueView root_value;
    return InitRootValue(root_value) && root_value.GetDouble(value);
  }

  bool GetString(StringView& value) const {
    value = StringView();
    FlexValueView root_value;
    return InitRootValue(root_value) && root_value.GetString(value);
  }

  bool GetVectorSize(size_t& size) const {
    FlexVectorView vector;
    if (!GetVector(vector)) return false;
    size = vector.size();
    return true;
  }

  bool GetVectorInt(size_t index, int64_t& value) const {
    FlexVectorView vector;
    return GetVector(vector) && vector.GetInt(index, value);
  }

  bool GetVector(FlexVectorView& value) const {
    value.Reset();
    FlexValueView root_value;
    return InitRootValue(root_value) && root_value.GetVector(value);
  }

  bool GetTypedVector(FlexTypedVectorView& value) const {
    value.Reset();
    FlexValueView root_value;
    return InitRootValue(root_value) && root_value.GetTypedVector(value);
  }

  bool GetMap(FlexMapView& value) const {
    value.Reset();
    FlexValueView root_value;
    return InitRootValue(root_value) && root_value.GetMap(value);
  }

 private:
  static char HexDigit(uint32_t digit) {
    switch (digit) {
      case 0:
        return '0';
      case 1:
        return '1';
      case 2:
        return '2';
      case 3:
        return '3';
      case 4:
        return '4';
      case 5:
        return '5';
      case 6:
        return '6';
      case 7:
        return '7';
      case 8:
        return '8';
      case 9:
        return '9';
      case 10:
        return 'A';
      case 11:
        return 'B';
      case 12:
        return 'C';
      case 13:
        return 'D';
      case 14:
        return 'E';
      default:
        return 'F';
    }
  }

  static void AppendHexEscape(const char* prefix, uint32_t value,
                              uint32_t digits, std::string& output) {
    output += prefix;
    for (int shift = static_cast<int>((digits - 1) * 4); shift >= 0;
         shift -= 4) {
      output += HexDigit((value >> shift) & 0x0f);
    }
  }

  static bool DecodeUtf8(const StringView& value, size_t offset,
                         uint32_t& code_point, size_t& byte_count) {
    char raw_first;
    if (offset >= value.size() || !value.Get(offset, raw_first)) return false;
    const uint8_t first = static_cast<uint8_t>(raw_first);
    if (first < 0x80) {
      code_point = first;
      byte_count = 1;
      return true;
    }
    uint8_t length = 0;
    for (uint8_t mask = 0x80; mask >= 0x04; mask >>= 1) {
      if (first & mask) {
        ++length;
      } else {
        break;
      }
    }
    if (length < 2 || length > 4 ||
        static_cast<size_t>(length) > value.size() - offset) {
      return false;
    }
    uint32_t decoded = first & ((1U << (7 - length)) - 1U);
    for (uint8_t i = 1; i < length; ++i) {
      char raw_next;
      if (!value.Get(offset + i, raw_next)) return false;
      const uint8_t next = static_cast<uint8_t>(raw_next);
      if ((next & 0xC0) != 0x80) return false;
      decoded = (decoded << 6) | (next & 0x3f);
    }
    if ((length == 2 && (decoded < 0x80 || decoded > 0x7ff)) ||
        (length == 3 && (decoded < 0x800 || decoded > 0xffff)) ||
        (length == 4 && (decoded < 0x10000 || decoded > 0x10ffff)) ||
        (decoded >= 0xd800 && decoded <= 0xdfff)) {
      return false;
    }
    code_point = decoded;
    byte_count = length;
    return true;
  }

  static bool AppendString(const StringView& value, bool quoted,
                           std::string& output) {
    if (!quoted) {
      const char* data;
      size_t length;
      if (!value.GetSpan(data, length)) return false;
      output.append(data, length);
      return true;
    }
    output += "\"";
    for (size_t i = 0; i < value.size();) {
      char raw;
      if (!value.Get(i, raw)) return false;
      switch (raw) {
        case '\n':
          output += "\\n";
          ++i;
          continue;
        case '\t':
          output += "\\t";
          ++i;
          continue;
        case '\r':
          output += "\\r";
          ++i;
          continue;
        case '\b':
          output += "\\b";
          ++i;
          continue;
        case '\f':
          output += "\\f";
          ++i;
          continue;
        case '"':
          output += "\\\"";
          ++i;
          continue;
        case '\\':
          output += "\\\\";
          ++i;
          continue;
        default:
          break;
      }
      const uint8_t byte = static_cast<uint8_t>(raw);
      if (byte >= ' ' && byte <= '~') {
        output += raw;
        ++i;
        continue;
      }
      uint32_t code_point = 0;
      size_t byte_count = 0;
      if (!DecodeUtf8(value, i, code_point, byte_count)) {
        AppendHexEscape("\\x", byte, 2, output);
        ++i;
        continue;
      }
      if (code_point <= 0xffff) {
        AppendHexEscape("\\u", code_point, 4, output);
      } else {
        const uint32_t supplementary = code_point - 0x10000;
        const uint32_t high = 0xd800 + (supplementary >> 10);
        const uint32_t low = 0xdc00 + (supplementary & 0x3ff);
        AppendHexEscape("\\u", high, 4, output);
        AppendHexEscape("\\u", low, 4, output);
      }
      i += byte_count;
    }
    output += '\"';
    return true;
  }

  static bool IsAsciiAlpha(char character) {
    return (character >= 'A' && character <= 'Z') ||
           (character >= 'a' && character <= 'z');
  }

  static bool IsAsciiAlnum(char character) {
    return IsAsciiAlpha(character) || (character >= '0' && character <= '9');
  }

  static bool IsIdentifier(const StringView& key) {
    if (key.empty()) return false;
    char character;
    if (!key.Get(0, character) ||
        (!IsAsciiAlpha(character) && character != '_')) {
      return false;
    }
    for (size_t i = 1; i < key.size(); ++i) {
      if (!key.Get(i, character) ||
          (!IsAsciiAlnum(character) && character != '_')) {
        return false;
      }
    }
    return true;
  }

  static bool AppendMapKey(const StringView& key, bool keys_quoted,
                           std::string& output) {
    return AppendString(key, keys_quoted || !IsIdentifier(key), output);
  }

  class NumberOutput {
   public:
    explicit NumberOutput(std::string& output)
        : output_(output)
#ifdef FLATBUFFERS_PREFER_PRINTF
          ,
          buffer_(output),
          stream_(&buffer_)
#endif
    {
    }

    void Append(int64_t value) {
#ifdef FLATBUFFERS_PREFER_PRINTF
      AppendInteger(static_cast<long long>(value));
#else
      output_ += flatbuffers::NumToString(value);
#endif
    }

    void Append(uint64_t value) {
#ifdef FLATBUFFERS_PREFER_PRINTF
      // Match the legacy formatter's conversion through signed long long.
      AppendInteger(static_cast<long long>(value));
#else
      output_ += flatbuffers::NumToString(value);
#endif
    }

    void Append(double value) {
#ifdef FLATBUFFERS_PREFER_PRINTF
      AppendFloat(value);
#else
      output_ += flatbuffers::NumToString(value);
#endif
    }

   private:
    std::string& output_;
#ifdef FLATBUFFERS_PREFER_PRINTF
    class StringAppendBuffer : public std::streambuf {
     public:
      explicit StringAppendBuffer(std::string& output) : output_(output) {}

     protected:
      std::streamsize xsputn(const char* data, std::streamsize count) override {
        if (count <= 0) return 0;
        output_.append(data, static_cast<size_t>(count));
        return count;
      }

      int_type overflow(int_type character) override {
        if (traits_type::eq_int_type(character, traits_type::eof())) {
          return traits_type::not_eof(character);
        }
        output_.push_back(traits_type::to_char_type(character));
        return character;
      }

     private:
      std::string& output_;
    };

    StringAppendBuffer buffer_;
    std::ostream stream_;

    template <typename T>
    static size_t DigitCount(T value) {
      size_t digits = 0;
      if (value < 0) ++digits;
      if (-1 < value && value < 1) ++digits;
      const T epsilon = std::numeric_limits<T>::epsilon();
      while (value <= (-1 + epsilon) || (1 - epsilon) <= value) {
        value /= 10;
        ++digits;
      }
      return digits;
    }

    template <typename T>
    static size_t FormatWidth(T value, int precision) {
      return DigitCount(value) +
             (precision ? static_cast<size_t>(precision + 1) : 0);
    }

    void AppendInteger(long long value) {
      const size_t width = FormatWidth(value, 0);
      if (width == 0) return;
      const size_t start = output_.size();
      const size_t field_width = width + (value < 0 ? 1 : 0);
      stream_ << std::internal << std::setfill('0')
              << std::setw(static_cast<int>(field_width)) << value
              << std::setfill(' ') << std::right;
      if (output_.size() > start + width) output_.resize(start + width);
    }

    void AppendFloat(double value) {
      if (!std::isfinite(value)) {
        stream_ << value;
        return;
      }
      const size_t width = FormatWidth(value, 12);
      const size_t start = output_.size();
      stream_ << std::fixed << std::setprecision(static_cast<int>(width))
              << value;
      if (output_.size() > start + width) output_.resize(start + width);
      size_t end = output_.size();
      while (end > start && output_[end - 1] == '0') --end;
      if (end > start && output_[end - 1] == '.') {
        if (end < output_.size()) ++end;
      }
      output_.resize(end);
    }
#endif
  };

  static bool AppendVector(const FlexValueView& value, bool keys_quoted,
                           std::string& output, size_t depth,
                           NumberOutput& numbers) {
    if (depth >= 64) return false;
    output += "[ ";
    if (value.IsTypedVector() ||
        flexbuffers::IsFixedTypedVector(value.type())) {
      FlexTypedVectorView vector;
      if (!value.GetTypedVector(vector)) return false;
      for (size_t i = 0; i < vector.size(); ++i) {
        if (i) output += ", ";
        if (vector.element_type_ == flexbuffers::FBT_KEY) {
          StringView key;
          if (!vector.GetKey(i, key) ||
              !AppendString(key, keys_quoted, output)) {
            return false;
          }
        } else {
          FlexValueView child;
          if (!vector.GetValue(i, child) ||
              !AppendValue(child, true, keys_quoted, output, depth + 1,
                           numbers)) {
            return false;
          }
        }
      }
    } else {
      FlexVectorView vector;
      if (!value.GetVector(vector)) return false;
      for (size_t i = 0; i < vector.size(); ++i) {
        if (i) output += ", ";
        FlexValueView child;
        if (!vector.GetValue(i, child) ||
            !AppendValue(child, true, keys_quoted, output, depth + 1,
                         numbers)) {
          return false;
        }
      }
    }
    output += " ]";
    return true;
  }

  static bool AppendMap(const FlexValueView& value, bool keys_quoted,
                        std::string& output, size_t depth,
                        NumberOutput& numbers) {
    if (depth >= 64) return false;
    FlexMapView map;
    if (!value.GetMap(map)) return false;
    output += "{ ";
    for (size_t i = 0; i < map.size(); ++i) {
      if (i) output += ", ";
      StringView key;
      FlexValueView child;
      if (!map.GetKey(i, key) || !AppendMapKey(key, keys_quoted, output)) {
        return false;
      }
      output += ": ";
      if (!map.GetValue(i, child) ||
          !AppendValue(child, true, keys_quoted, output, depth + 1, numbers)) {
        return false;
      }
    }
    output += " }";
    return true;
  }

  static bool AppendValue(const FlexValueView& value, bool strings_quoted,
                          bool keys_quoted, std::string& output, size_t depth,
                          NumberOutput& numbers) {
    if (!value.valid_) return false;
    const flexbuffers::Type type = value.type();
    switch (type) {
      case flexbuffers::FBT_NULL:
        output += "null";
        return true;
      case flexbuffers::FBT_INT:
      case flexbuffers::FBT_INDIRECT_INT: {
        int64_t result;
        if (!value.GetInt(result)) return false;
        numbers.Append(result);
        return true;
      }
      case flexbuffers::FBT_UINT:
      case flexbuffers::FBT_INDIRECT_UINT: {
        uint64_t result;
        if (!value.GetUInt(result)) return false;
        numbers.Append(result);
        return true;
      }
      case flexbuffers::FBT_FLOAT:
      case flexbuffers::FBT_INDIRECT_FLOAT: {
        double result;
        if (!value.GetDouble(result)) return false;
        numbers.Append(result);
        return true;
      }
      case flexbuffers::FBT_BOOL: {
        bool result;
        if (!value.GetBool(result)) return false;
        output += result ? "true" : "false";
        return true;
      }
      case flexbuffers::FBT_STRING: {
        StringView result;
        return value.GetString(result) &&
               AppendString(result, strings_quoted, output);
      }
      case flexbuffers::FBT_KEY: {
        StringView result;
        return value.GetKey(result) &&
               AppendString(result, keys_quoted, output);
      }
      case flexbuffers::FBT_BLOB: {
        StringView result;
        return value.GetBlob(result) && AppendString(result, true, output);
      }
      case flexbuffers::FBT_MAP:
        return AppendMap(value, keys_quoted, output, depth, numbers);
      case flexbuffers::FBT_VECTOR:
        return AppendVector(value, keys_quoted, output, depth, numbers);
      default:
        if (flexbuffers::IsTypedVector(type) ||
            flexbuffers::IsFixedTypedVector(type)) {
          return AppendVector(value, keys_quoted, output, depth, numbers);
        }
        output += "(?)";
        return true;
    }
  }

  bool VerifyCompatibleRange(size_t offset, size_t length) const {
    // Match FlexBuffers::Verifier's conservative VerifyFrom boundary while
    // checking the range through BufferView's extent-carrying interface.
    return length < buffer_.size() && buffer_.Contains(offset, length);
  }

  static uint8_t PackVerifiedType(uint8_t byte_width, flexbuffers::Type type) {
    uint8_t width_bits = 0;
    while (byte_width > 1) {
      byte_width = static_cast<uint8_t>(byte_width >> 1);
      ++width_bits;
    }
    return static_cast<uint8_t>((static_cast<uint8_t>(type) << 2) | width_bits);
  }

  bool CountVerifiedVector(size_t& vector_count) const {
    if (vector_count >= buffer_.size()) return false;
    ++vector_count;
    return true;
  }

  bool MarkVerified(size_t offset, uint8_t packed_type,
                    std::vector<uint8_t>* reuse_tracker,
                    bool& already_verified) const {
    already_verified = false;
    if (!reuse_tracker) return true;
    if (offset >= reuse_tracker->size()) return false;
    uint8_t& existing = (*reuse_tracker)[offset];
    if (existing == packed_type) {
      already_verified = true;
      return true;
    }
    if (existing != 0) return false;
    existing = packed_type;
    return true;
  }

  bool ValidateKeyAtSlot(const BufferView& buffer, size_t slot_offset,
                         uint8_t slot_width,
                         std::vector<uint8_t>* reuse_tracker) const {
    uint64_t relative_offset;
    if (!ReadFlexUnsigned(buffer, slot_offset, slot_width, relative_offset) ||
        relative_offset > slot_offset) {
      return false;
    }
    return ValidateKey(buffer,
                       slot_offset - static_cast<size_t>(relative_offset),
                       reuse_tracker);
  }

  bool ValidateKey(const BufferView& buffer, size_t offset,
                   std::vector<uint8_t>* reuse_tracker) const {
    bool already_verified;
    if (!MarkVerified(offset, PackVerifiedType(1, flexbuffers::FBT_KEY),
                      reuse_tracker, already_verified)) {
      return false;
    }
    if (already_verified) return true;
    for (size_t cursor = offset; cursor < buffer.size(); ++cursor) {
      uint8_t character;
      if (!buffer.GetByte(cursor, character)) return false;
      if (!character) return true;
    }
    return false;
  }

  // The caller has already validated the complete value and packed-type
  // spans. Inline values need only a valid type tag; avoid materializing a
  // FlexValueView and recursing once for every scalar in a large vector.
  bool ValidateValueSlots(const BufferView& buffer, size_t values_offset,
                          size_t values_length, uint8_t values_width,
                          size_t packed_types_offset, size_t depth,
                          size_t& vector_count,
                          std::vector<uint8_t>* reuse_tracker) const {
    for (size_t i = 0; i < values_length; ++i) {
      const size_t slot_offset = values_offset + i * values_width;
      const uint8_t packed_type =
          buffer.GetByteInValidatedRange(packed_types_offset + i);
      const uint8_t type_value = static_cast<uint8_t>(packed_type >> 2);
      if (type_value >= flexbuffers::FBT_MAX_TYPE) return false;
      const flexbuffers::Type type = static_cast<flexbuffers::Type>(type_value);
      if (type == flexbuffers::FBT_NULL || flexbuffers::IsInline(type)) {
        continue;
      }
      FlexValueView child;
      if (!child.InitValidated(buffer, slot_offset, values_width,
                               packed_type) ||
          !ValidateTree(child, depth + 1, vector_count, reuse_tracker)) {
        return false;
      }
    }
    return true;
  }

  bool ValidateMap(const FlexValueView& value, size_t values_offset,
                   uint8_t values_width, size_t depth, size_t& vector_count,
                   std::vector<uint8_t>* reuse_tracker) const {
    const size_t prefix_size = static_cast<size_t>(values_width) * 3;
    if (values_offset < prefix_size || values_offset < values_width) {
      return false;
    }
    const size_t keys_slot = values_offset - prefix_size;
    uint64_t relative_keys_offset;
    uint64_t encoded_keys_width;
    uint64_t encoded_values_length;
    if (!ReadFlexUnsigned(value.buffer_, keys_slot, values_width,
                          relative_keys_offset) ||
        !ReadFlexUnsigned(value.buffer_, keys_slot + values_width, values_width,
                          encoded_keys_width) ||
        !ReadFlexUnsigned(value.buffer_, values_offset - values_width,
                          values_width, encoded_values_length) ||
        relative_keys_offset > keys_slot ||
        !IsFlexByteWidth(encoded_keys_width) ||
        encoded_values_length >
            static_cast<uint64_t>((std::numeric_limits<size_t>::max)())) {
      return false;
    }
    const size_t keys_offset =
        keys_slot - static_cast<size_t>(relative_keys_offset);
    const uint8_t keys_width = static_cast<uint8_t>(encoded_keys_width);
    if (keys_offset < keys_width) return false;
    uint64_t encoded_keys_length;
    if (!ReadFlexUnsigned(value.buffer_, keys_offset - keys_width, keys_width,
                          encoded_keys_length) ||
        encoded_keys_length >
            static_cast<uint64_t>((std::numeric_limits<size_t>::max)())) {
      return false;
    }

    const size_t values_length = static_cast<size_t>(encoded_values_length);
    const size_t keys_length = static_cast<size_t>(encoded_keys_length);
    const size_t max_values =
        (std::numeric_limits<size_t>::max)() / values_width;
    const size_t max_keys = (std::numeric_limits<size_t>::max)() / keys_width;
    if (values_length >= max_values || keys_length >= max_keys) {
      return false;
    }
    const size_t values_bytes = values_length * values_width;
    const size_t keys_bytes = keys_length * keys_width;
    if (!value.buffer_.Contains(values_offset, values_bytes)) return false;
    const size_t packed_types_offset = values_offset + values_bytes;
    if (!VerifyCompatibleRange(values_offset, values_bytes) ||
        !VerifyCompatibleRange(packed_types_offset, values_length) ||
        !VerifyCompatibleRange(keys_offset, keys_bytes)) {
      return false;
    }

    const size_t values_prefix = values_offset - values_width;
    bool values_already_verified;
    if (!CountVerifiedVector(vector_count) ||
        !MarkVerified(values_prefix,
                      PackVerifiedType(values_width, flexbuffers::FBT_MAP),
                      reuse_tracker, values_already_verified)) {
      return false;
    }
    if (!values_already_verified) {
      if (!ValidateValueSlots(value.buffer_, values_offset, values_length,
                              values_width, packed_types_offset, depth,
                              vector_count, reuse_tracker)) {
        return false;
      }
    }

    const size_t keys_prefix = keys_offset - keys_width;
    bool keys_already_verified;
    if (!CountVerifiedVector(vector_count) ||
        !MarkVerified(keys_prefix,
                      PackVerifiedType(keys_width, flexbuffers::FBT_VECTOR_KEY),
                      reuse_tracker, keys_already_verified)) {
      return false;
    }
    if (!keys_already_verified) {
      for (size_t i = 0; i < keys_length; ++i) {
        const size_t key_slot = keys_offset + i * keys_width;
        if (!ValidateKeyAtSlot(value.buffer_, key_slot, keys_width,
                               reuse_tracker)) {
          return false;
        }
      }
    }
    return true;
  }

  bool ValidateTree(const FlexValueView& value, size_t depth,
                    size_t& vector_count,
                    std::vector<uint8_t>* reuse_tracker) const {
    if (!value.valid_) return false;
    const flexbuffers::Type type = value.GetType();
    if (static_cast<uint8_t>(type) >= flexbuffers::FBT_MAX_TYPE) return false;

    if (type == flexbuffers::FBT_NULL) return true;
    if (flexbuffers::IsInline(type)) return true;

    size_t payload_offset;
    uint8_t payload_width;
    if (!value.GetValueRange(type, type, payload_offset, payload_width) ||
        !IsFlexByteWidth(payload_width) ||
        !value.buffer_.IsAligned(payload_offset, payload_width)) {
      return false;
    }

    if (type == flexbuffers::FBT_INDIRECT_INT ||
        type == flexbuffers::FBT_INDIRECT_UINT ||
        type == flexbuffers::FBT_INDIRECT_FLOAT) {
      return VerifyCompatibleRange(payload_offset, payload_width);
    }
    if (type == flexbuffers::FBT_KEY) {
      return ValidateKey(value.buffer_, payload_offset, reuse_tracker);
    }
    if (type == flexbuffers::FBT_STRING || type == flexbuffers::FBT_BLOB) {
      if (payload_offset < payload_width) return false;
      uint64_t encoded_length;
      if (!ReadFlexUnsigned(value.buffer_, payload_offset - payload_width,
                            payload_width, encoded_length) ||
          encoded_length >
              static_cast<uint64_t>((std::numeric_limits<size_t>::max)())) {
        return false;
      }
      const size_t length = static_cast<size_t>(encoded_length);
      bool already_verified = false;
      if (!MarkVerified(payload_offset - payload_width,
                        PackVerifiedType(payload_width, type), reuse_tracker,
                        already_verified)) {
        return false;
      }
      if (already_verified && type == flexbuffers::FBT_BLOB) return true;
      if (type == flexbuffers::FBT_STRING) {
        if (length == (std::numeric_limits<size_t>::max)() ||
            !VerifyCompatibleRange(payload_offset, length) ||
            !VerifyCompatibleRange(payload_offset, length + 1)) {
          return false;
        }
      } else if (!VerifyCompatibleRange(payload_offset, length)) {
        return false;
      }
      return true;
    }

    if (type == flexbuffers::FBT_MAP) {
      if (depth >= 64) return false;
      return ValidateMap(value, payload_offset, payload_width, depth,
                         vector_count, reuse_tracker);
    }

    if (type == flexbuffers::FBT_VECTOR) {
      if (depth >= 64) return false;
      FlexVectorView vector;
      if (!value.GetVector(vector)) return false;
      const size_t vector_bytes = vector.size() * vector.byte_width_;
      const size_t packed_types_offset =
          static_cast<size_t>(vector.data_offset_) + vector_bytes;
      if (!VerifyCompatibleRange(vector.data_offset_, vector_bytes) ||
          !VerifyCompatibleRange(packed_types_offset, vector.size())) {
        return false;
      }
      const size_t prefix =
          static_cast<size_t>(vector.data_offset_) - vector.byte_width_;
      bool already_verified;
      if (!CountVerifiedVector(vector_count) ||
          !MarkVerified(prefix, PackVerifiedType(vector.byte_width_, type),
                        reuse_tracker, already_verified)) {
        return false;
      }
      if (already_verified) return true;
      return ValidateValueSlots(
          value.buffer_, static_cast<size_t>(vector.data_offset_),
          vector.size(), vector.byte_width_, packed_types_offset, depth,
          vector_count, reuse_tracker);
    }

    if (flexbuffers::IsTypedVector(type) ||
        flexbuffers::IsFixedTypedVector(type)) {
      FlexTypedVectorView vector;
      if (!value.GetTypedVector(vector)) return false;
      size_t prefix = 0;
      uint8_t size_width = payload_width;
      if (!flexbuffers::IsFixedTypedVector(type)) {
        if (payload_offset < payload_width) return false;
        prefix = payload_offset - payload_width;
      } else {
        prefix = payload_offset;
      }
      bool already_verified = false;
      const size_t typed_bytes = vector.size() * vector.byte_width_;
      if (!VerifyCompatibleRange(vector.data_offset_, typed_bytes)) {
        return false;
      }
      if (flexbuffers::IsFixedTypedVector(type)) return true;
      if (depth >= 64 || !CountVerifiedVector(vector_count) ||
          !MarkVerified(prefix, PackVerifiedType(size_width, type),
                        reuse_tracker, already_verified)) {
        return false;
      }
      if (already_verified) return true;
      if (vector.element_type_ != flexbuffers::FBT_KEY) return true;
      for (size_t i = 0; i < vector.size(); ++i) {
        const size_t key_slot =
            static_cast<size_t>(vector.data_offset_) + i * vector.byte_width_;
        if (!ValidateKeyAtSlot(value.buffer_, key_slot, vector.byte_width_,
                               reuse_tracker)) {
          return false;
        }
      }
      return true;
    }

    return false;
  }

  // The builder friend can skip the full-tree verification pass because its
  // bytes are produced by FlatBuffers itself. Each subsequent render read is
  // still range-checked against this BufferView extent.
  static bool CreateFromBuilderBuffer(const BufferView& buffer,
                                      FlexBufferView& output) {
    output.Reset();
    const size_t size = buffer.size();
    if (buffer.empty() || size < 3 ||
        size >= static_cast<size_t>(FLATBUFFERS_MAX_BUFFER_SIZE)) {
      return false;
    }
    uint8_t byte_width;
    uint8_t packed_type;
    if (!buffer.GetByte(size - 1, byte_width) ||
        !buffer.GetByte(size - 2, packed_type) ||
        !IsFlexByteWidth(byte_width) || byte_width > size - 2) {
      return false;
    }
    const size_t root_offset = size - 2 - byte_width;
    if (!buffer.Contains(root_offset, byte_width)) return false;
    output.buffer_ = buffer;
    output.root_slot_offset_ = static_cast<uoffset_t>(root_offset);
    output.root_packed_type_ = packed_type;
    output.root_byte_width_ = byte_width;
    FlexValueView root_value;
    if (!output.InitRootValue(root_value)) {
      output.Reset();
      return false;
    }
    return true;
  }

  friend struct FlexBufferBuilderViewAccess;
  friend class MutableFlexBufferView;

  bool InitRootValue(FlexValueView& value) const {
    return !buffer_.empty() &&
           value.InitValidated(buffer_, static_cast<size_t>(root_slot_offset_),
                               root_byte_width_, root_packed_type_);
  }

  bool ValidateRootPayload(const FlexValueView& value) const {
    switch (static_cast<flexbuffers::Type>(root_packed_type_ >> 2)) {
      case flexbuffers::FBT_INDIRECT_INT: {
        int64_t decoded;
        return value.GetInt(decoded);
      }
      case flexbuffers::FBT_INDIRECT_UINT: {
        uint64_t decoded;
        return value.GetUInt(decoded);
      }
      case flexbuffers::FBT_INDIRECT_FLOAT: {
        double decoded;
        return value.GetDouble(decoded);
      }
      case flexbuffers::FBT_STRING:
        // ValidateTree checks the encoded length and available trailing byte.
        // That byte may belong to a pooled longer string and need not be NUL.
        return true;
      default:
        return true;
    }
  }

  void Reset() {
    buffer_ = BufferView();
    root_slot_offset_ = 0;
    root_packed_type_ = 0;
    root_byte_width_ = 0;
  }

  BufferView buffer_;
  uoffset_t root_slot_offset_;
  uint8_t root_packed_type_;
  uint8_t root_byte_width_;
};

// A verified, mutable FlexBuffers view. String handles are obtained from the
// matching read-only view; writes are accepted only when the handle's complete
// byte range belongs to this same backing buffer.
class MutableFlexBufferView {
 public:
  MutableFlexBufferView() : buffer_(), owner_(), reader_() {}

  static bool Create(uint8_t* data, size_t size,
                     MutableFlexBufferView& output) {
    output = MutableFlexBufferView();
    FlexBufferView reader;
    if (!FlexBufferView::Create(data, size, reader)) return false;
    output.buffer_ = MutableBufferView(data, size);
    output.owner_ = BufferView(data, size);
    output.reader_ = reader;
    return true;
  }

  bool IsValid() const { return reader_.IsValid(); }
  const FlexBufferView& view() const { return reader_; }

  bool GetRootString(StringView& value) const {
    value = StringView();
    return reader_.GetString(value);
  }

  bool MutateRootString(const char* data, size_t size) {
    StringView value;
    return GetRootString(value) && MutateString(value, data, size);
  }

  bool MutateRootString(const std::string& value) {
    return MutateRootString(value.data(), value.size());
  }

  bool MutateRootInt(int64_t value) {
    FlexValueView root;
    size_t offset;
    uint8_t width;
    if (!reader_.InitRootValue(root) ||
        !root.GetValueRange(flexbuffers::FBT_INT, flexbuffers::FBT_INDIRECT_INT,
                            offset, width)) {
      return false;
    }
    return WriteScalarRange(offset, width, value, RequiredSignedWidth(value));
  }

  bool MutateRootUInt(uint64_t value) {
    FlexValueView root;
    size_t offset;
    uint8_t width;
    if (!reader_.InitRootValue(root) ||
        !root.GetValueRange(flexbuffers::FBT_UINT,
                            flexbuffers::FBT_INDIRECT_UINT, offset, width)) {
      return false;
    }
    return WriteScalarRange(offset, width, value, RequiredUnsignedWidth(value));
  }

  bool MutateRootBool(bool value) {
    FlexValueView root;
    size_t offset;
    uint8_t width;
    if (!reader_.InitRootValue(root) ||
        !root.GetValueRange(flexbuffers::FBT_BOOL, flexbuffers::FBT_BOOL,
                            offset, width)) {
      return false;
    }
    return width == 1 &&
           WriteScalarRange(offset, width, static_cast<uint8_t>(value),
                            flexbuffers::BIT_WIDTH_8);
  }

  bool MutateRootFloat(float value) { return MutateRootFloating(value); }

  bool MutateRootFloat(double value) { return MutateRootFloating(value); }

  bool MutateString(const StringView& target, const char* data, size_t size) {
    const char* destination = nullptr;
    size_t destination_size = 0;
    if (!IsValid() || !target.GetSpan(destination, destination_size) ||
        destination_size != size || (size && !data)) {
      return false;
    }
    size_t destination_offset;
    if (!owner_.OffsetOf(reinterpret_cast<const uint8_t*>(destination), size,
                         destination_offset)) {
      return false;
    }
    const BufferView source(reinterpret_cast<const uint8_t*>(data), size);
    return buffer_.CopyFrom(destination_offset, source, 0, size);
  }

  bool MutateString(const StringView& target, const std::string& value) {
    return MutateString(target, value.data(), value.size());
  }

 private:
  static flexbuffers::BitWidth RequiredUnsignedWidth(uint64_t value) {
    if (!(value & ~((1ULL << 8) - 1ULL))) return flexbuffers::BIT_WIDTH_8;
    if (!(value & ~((1ULL << 16) - 1ULL))) return flexbuffers::BIT_WIDTH_16;
    if (!(value & ~((1ULL << 32) - 1ULL))) return flexbuffers::BIT_WIDTH_32;
    return flexbuffers::BIT_WIDTH_64;
  }

  static flexbuffers::BitWidth RequiredSignedWidth(int64_t value) {
    const uint64_t shifted = static_cast<uint64_t>(value) << 1;
    return RequiredUnsignedWidth(value >= 0 ? shifted : ~shifted);
  }

  static flexbuffers::BitWidth RequiredFloatWidth(double value) {
    return static_cast<double>(static_cast<float>(value)) == value
               ? flexbuffers::BIT_WIDTH_32
               : flexbuffers::BIT_WIDTH_64;
  }

  template <typename T>
  bool WriteScalarRange(size_t offset, uint8_t width, T value,
                        flexbuffers::BitWidth required_width) {
    if ((static_cast<size_t>(1) << required_width) > width ||
        width > sizeof(T) || !buffer_.CanWrite(offset, width)) {
      return false;
    }
    const T encoded = EndianScalar(value);
    const BufferView source(reinterpret_cast<const uint8_t*>(&encoded),
                            sizeof(encoded));
    return buffer_.CopyFrom(offset, source, 0, width);
  }

  template <typename T>
  bool MutateRootFloating(T value) {
    FlexValueView root;
    size_t offset;
    uint8_t width;
    if (!reader_.InitRootValue(root) ||
        !root.GetValueRange(flexbuffers::FBT_FLOAT,
                            flexbuffers::FBT_INDIRECT_FLOAT, offset, width)) {
      return false;
    }
    if (width == sizeof(double)) {
      const double encoded_value = static_cast<double>(value);
      return WriteScalarRange(offset, width, encoded_value,
                              RequiredFloatWidth(encoded_value));
    }
    if (width == sizeof(float)) {
      const float encoded_value = static_cast<float>(value);
      return WriteScalarRange(offset, width, encoded_value,
                              RequiredFloatWidth(encoded_value));
    }
    return false;
  }

  MutableBufferView buffer_;
  BufferView owner_;
  FlexBufferView reader_;
};

}  // namespace bounded
}  // namespace flatbuffers

#endif  // FLATBUFFERS_BOUNDED_FLEXBUFFERS_H_
