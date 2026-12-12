// Copyright 2015 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include <stddef.h>
#include <stdint.h>

#include "flatbuffers/bounded_flexbuffers.h"

namespace {

using flatbuffers::bounded::FlexBufferView;
using flatbuffers::bounded::FlexMapView;
using flatbuffers::bounded::FlexValueView;
using flatbuffers::bounded::FlexTypedVectorView;
using flatbuffers::bounded::FlexVectorView;
using flatbuffers::bounded::StringView;

static bool LegacyFlexBufferViewCreateAccepts(const uint8_t* data,
                                              size_t size) {
  if (!data || size < 3 ||
      size >= static_cast<size_t>(FLATBUFFERS_MAX_BUFFER_SIZE) ||
      !flexbuffers::VerifyBuffer(data, size)) {
    return false;
  }
  const flatbuffers::bounded::BufferView buffer(data, size);
  uint8_t byte_width;
  uint8_t packed_type;
  if (!buffer.GetByte(size - 1, byte_width) ||
      !buffer.GetByte(size - 2, packed_type) ||
      !flatbuffers::bounded::IsFlexByteWidth(byte_width) ||
      byte_width > size - 2) {
    return false;
  }
  const flexbuffers::Type type =
      static_cast<flexbuffers::Type>(packed_type >> 2);
  if (type != flexbuffers::FBT_INDIRECT_INT &&
      type != flexbuffers::FBT_INDIRECT_UINT &&
      type != flexbuffers::FBT_INDIRECT_FLOAT &&
      type != flexbuffers::FBT_STRING) {
    return true;
  }
  const size_t slot_offset = size - 2 - byte_width;
  uint64_t relative_offset;
  if (!flatbuffers::bounded::ReadFlexUnsigned(
          buffer, slot_offset, byte_width, relative_offset) ||
      relative_offset > slot_offset) {
    return false;
  }
  const size_t payload_offset =
      slot_offset - static_cast<size_t>(relative_offset);
  const uint8_t payload_width =
      static_cast<uint8_t>(1U << (packed_type & 3));
  if (type == flexbuffers::FBT_INDIRECT_INT) {
    int64_t value;
    return flatbuffers::bounded::ReadFlexSigned(
        buffer, payload_offset, payload_width, value);
  }
  if (type == flexbuffers::FBT_INDIRECT_UINT) {
    uint64_t value;
    return flatbuffers::bounded::ReadFlexUnsigned(
        buffer, payload_offset, payload_width, value);
  }
  if (type == flexbuffers::FBT_INDIRECT_FLOAT) {
    double value;
    return flatbuffers::bounded::ReadFlexFloating(
        buffer, payload_offset, payload_width, value);
  }
  if (type == flexbuffers::FBT_STRING) {
    if (payload_offset < payload_width) return false;
    uint64_t encoded_length;
    if (!flatbuffers::bounded::ReadFlexUnsigned(
            buffer, payload_offset - payload_width, payload_width,
            encoded_length) ||
        encoded_length >= static_cast<uint64_t>(
                              (std::numeric_limits<flatbuffers::uoffset_t>::max)())) {
      return false;
    }
    const size_t length = static_cast<size_t>(encoded_length);
    uint8_t terminator;
    return buffer.Contains(payload_offset, length + 1) &&
           buffer.GetByte(payload_offset + length, terminator) &&
           terminator == 0;
  }
  return true;
}

static void ExploreValue(const FlexValueView& value, size_t depth);

static void ExploreTypedVector(const FlexTypedVectorView& vector,
                               size_t depth) {
  if (depth >= 16) return;
  const size_t count = vector.size() < 1024 ? vector.size() : 1024;
  for (size_t index = 0; index < count; ++index) {
    StringView key;
    if (vector.GetKey(index, key)) {
      const char* key_data = nullptr;
      size_t key_length = 0;
      if (!key.GetSpan(key_data, key_length)) return;
      (void)key_data;
      (void)key_length;
      continue;
    }
    FlexValueView child;
    if (!vector.GetValue(index, child)) return;
    ExploreValue(child, depth + 1);
  }
}

static void ExploreMap(const FlexMapView& map, size_t depth) {
  if (depth >= 16) return;
  const size_t count = map.size() < 1024 ? map.size() : 1024;
  for (size_t index = 0; index < count; ++index) {
    StringView key;
    FlexValueView child;
    if (!map.GetKey(index, key) || !map.GetValue(index, child)) return;
    const char* key_data = nullptr;
    size_t key_length = 0;
    if (!key.GetSpan(key_data, key_length)) return;
    (void)key_data;
    (void)key_length;
    ExploreValue(child, depth + 1);
  }
}

static void ExploreVector(const FlexVectorView& vector, size_t depth) {
  if (depth >= 16) return;
  const size_t count = vector.size() < 1024 ? vector.size() : 1024;
  for (size_t index = 0; index < count; ++index) {
    FlexValueView child;
    if (!vector.GetValue(index, child)) return;
    ExploreValue(child, depth + 1);
  }
}

static void ExploreValue(const FlexValueView& value, size_t depth) {
  if (depth >= 16) return;
  if (value.IsMap()) {
    FlexMapView map;
    if (value.GetMap(map)) ExploreMap(map, depth + 1);
    return;
  }
  if (value.IsTypedVector()) {
    FlexTypedVectorView vector;
    if (value.GetTypedVector(vector)) {
      ExploreTypedVector(vector, depth + 1);
    }
    return;
  }
  if (value.IsVector()) {
    FlexVectorView vector;
    if (value.GetVector(vector)) ExploreVector(vector, depth + 1);
    return;
  }
  int64_t signed_value = 0;
  uint64_t unsigned_value = 0;
  bool bool_value = false;
  double floating_value = 0.0;
  StringView string_value;
  value.GetInt(signed_value);
  value.GetUInt(unsigned_value);
  value.GetBool(bool_value);
  value.GetDouble(floating_value);
  value.GetString(string_value);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  // Enter through the bounded view so the fuzzer covers malformed,
  // truncated, and valid buffers. The independently reconstructed legacy
  // creation predicate serves as an exact acceptance oracle.
  FlexBufferView root;
  const bool bounded_accepts = FlexBufferView::Create(data, size, root);
  const bool legacy_accepts = LegacyFlexBufferViewCreateAccepts(data, size);
  if (bounded_accepts != legacy_accepts) {
    __builtin_trap();
  }
  if (!bounded_accepts) return 0;
  FlexMapView map;
  if (root.GetMap(map)) ExploreMap(map, 0);
  FlexVectorView vector;
  if (root.GetVector(vector)) ExploreVector(vector, 0);
  FlexTypedVectorView typed_vector;
  if (root.GetTypedVector(typed_vector)) {
    ExploreTypedVector(typed_vector, 0);
  }
  return 0;
}
