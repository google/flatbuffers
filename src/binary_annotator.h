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

#ifndef FLATBUFFERS_BINARY_ANNOTATOR_H_
#define FLATBUFFERS_BINARY_ANNOTATOR_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <ios>
#include <limits>
#include <list>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "flatbuffers/base.h"
#include "flatbuffers/reflection.h"
#include "flatbuffers/reflection_generated.h"
#include "flatbuffers/stl_emulation.h"

namespace flatbuffers {

namespace binary_annotator_internal {

inline span<const uint8_t> MakeSafeSpan(const uint8_t* const data,
                                        const uint64_t length) {
  if (data == nullptr || length == 0 ||
      length > (std::numeric_limits<size_t>::max)()) {
    return span<const uint8_t>();
  }
  return span<const uint8_t>(data, static_cast<size_t>(length));
}

inline span<const uint8_t> MakeSafeSpan(const uint8_t* const data,
                                        const int64_t length) {
  if (length <= 0) {
    return span<const uint8_t>();
  }
  return MakeSafeSpan(data, static_cast<uint64_t>(length));
}

inline bool CheckedAdd(const uint64_t a, const uint64_t b, uint64_t* out) {
  if (a > (std::numeric_limits<uint64_t>::max)() - b) {
    return false;
  }
  *out = a + b;
  return true;
}

inline bool CheckedMul(const uint64_t a, const uint64_t b, uint64_t* out) {
  if (a != 0 && b > (std::numeric_limits<uint64_t>::max)() / a) {
    return false;
  }
  *out = a * b;
  return true;
}

inline bool IsValidRange(const span<const uint8_t> binary,
                         const uint64_t offset, const uint64_t length) {
  return offset <= binary.size() && length <= binary.size() - offset;
}

template <typename T>
inline Optional<T> ReadScalarFromSpan(const span<const uint8_t> binary,
                                      const uint64_t offset) {
  if (!IsValidRange(binary, offset, sizeof(T))) {
    return nullopt;
  }
  std::array<uint8_t, sizeof(T)> bytes;
  const size_t base = static_cast<size_t>(offset);
  for (size_t i = 0; i < sizeof(T); ++i) {
    bytes[i] = binary[base + i];
  }
  T val;
  std::memcpy(&val, bytes.data(), sizeof(T));
  return EndianScalar(val);
}

template <>
inline Optional<bool> ReadScalarFromSpan<bool>(const span<const uint8_t> binary,
                                               const uint64_t offset) {
  const auto byte = ReadScalarFromSpan<uint8_t>(binary, offset);
  if (!byte.has_value()) {
    return nullopt;
  }
  return byte.value() != 0;
}

inline uint64_t SafeGetTypeSize(const reflection::BaseType base_type) {
  if (base_type < reflection::None || base_type > reflection::MaxBaseType) {
    return 0;
  }
  return GetTypeSize(base_type);
}

}  // namespace binary_annotator_internal

enum class BinaryRegionType {
  Unknown = 0,
  UOffset = 1,
  SOffset = 2,
  VOffset = 3,
  Bool = 4,
  Byte = 5,
  Char = 6,
  Uint8 = 7,
  Int8 = 8,
  Uint16 = 9,
  Int16 = 10,
  Uint32 = 11,
  Int32 = 12,
  Uint64 = 13,
  Int64 = 14,
  Float = 15,
  Double = 16,
  UType = 17,
  UOffset64 = 18,
};

template <typename T>
static inline std::string ToHex(T i, size_t width = sizeof(T)) {
  std::stringstream stream;
  stream << std::hex << std::uppercase << std::setfill('0')
         << std::setw(static_cast<int>(width)) << i;
  return stream.str();
}

// Specialized version for uint8_t that don't work well with std::hex.
static inline std::string ToHex(uint8_t i) {
  return ToHex<int>(static_cast<int>(i), 2);
}

enum class BinaryRegionStatus {
  OK = 0,
  WARN = 100,
  WARN_NO_REFERENCES,
  WARN_CORRUPTED_PADDING,
  WARN_PADDING_LENGTH,
  ERROR = 200,
  // An offset is pointing outside the binary bounds.
  ERROR_OFFSET_OUT_OF_BINARY,
  // Expecting to read N bytes but not enough remain in the binary.
  ERROR_INCOMPLETE_BINARY,
  // When a length of a vtable/vector is longer than possible.
  ERROR_LENGTH_TOO_LONG,
  // When a length of a vtable/vector is shorter than possible.
  ERROR_LENGTH_TOO_SHORT,
  // A field mark required is not present in the vtable.
  ERROR_REQUIRED_FIELD_NOT_PRESENT,
  // A realized union type is not within the enum bounds.
  ERROR_INVALID_UNION_TYPE,
  // Occurs when there is a cycle in offsets.
  ERROR_CYCLE_DETECTED,
};

enum class BinaryRegionCommentType {
  Unknown = 0,
  SizePrefix,
  // The offset to the root table.
  RootTableOffset,
  // The optional 4-char file identifier.
  FileIdentifier,
  // Generic 0-filled padding
  Padding,
  // The size of the vtable.
  VTableSize,
  // The size of the referring table.
  VTableRefferingTableLength,
  // Offsets to vtable fields.
  VTableFieldOffset,
  // Offsets to unknown vtable fields.
  VTableUnknownFieldOffset,
  // The vtable offset of a table.
  TableVTableOffset,
  // A "inline" table field value.
  TableField,
  // A table field that is unknown.
  TableUnknownField,
  // A table field value that points to another section.
  TableOffsetField,
  // A struct field value.
  StructField,
  // A array field value.
  ArrayField,
  // The length of the string.
  StringLength,
  // The string contents.
  StringValue,
  // The explicit string terminator.
  StringTerminator,
  // The length of the vector (# of items).
  VectorLength,
  // A "inline" value of a vector.
  VectorValue,
  // A vector value that points to another section.
  VectorTableValue,
  VectorStringValue,
  VectorUnionValue,
};

struct BinaryRegionComment {
  BinaryRegionStatus status = BinaryRegionStatus::OK;

  // If status is non OK, this may be filled in with additional details.
  std::string status_message;

  BinaryRegionCommentType type = BinaryRegionCommentType::Unknown;

  std::string name;

  std::string default_value;

  size_t index = 0;
};

struct BinaryRegion {
  // Offset into the binary where this region begins.
  uint64_t offset = 0;

  // The length of this region in bytes.
  uint64_t length = 0;

  // The underlying datatype of this region
  BinaryRegionType type = BinaryRegionType::Unknown;

  // If `type` is an array/vector, this is the number of those types this region
  // encompasses.
  uint64_t array_length = 0;

  // If the is an offset to some other region, this is what it points to. The
  // offset is relative to overall binary, not to this region.
  uint64_t points_to_offset = 0;

  // The comment on the region.
  BinaryRegionComment comment;
};

enum class BinarySectionType {
  Unknown = 0,
  Header = 1,
  Table = 2,
  RootTable = 3,
  VTable = 4,
  Struct = 5,
  String = 6,
  Vector = 7,
  Union = 8,
  Padding = 9,
  Vector64 = 10,
};

// A section of the binary that is grouped together in some logical manner, and
// often is pointed too by some other offset BinaryRegion. Sections include
// `tables`, `vtables`, `strings`, `vectors`, etc..
struct BinarySection {
  // User-specified name of the section, if applicable.
  std::string name;

  // The type of this section.
  BinarySectionType type = BinarySectionType::Unknown;

  // The binary regions that make up this section, in order of their offsets.
  std::vector<BinaryRegion> regions;
};

inline static BinaryRegionType GetRegionType(reflection::BaseType base_type) {
  switch (base_type) {
    case reflection::UType:
      return BinaryRegionType::UType;
    case reflection::Bool:
      return BinaryRegionType::Uint8;
    case reflection::Byte:
      return BinaryRegionType::Uint8;
    case reflection::UByte:
      return BinaryRegionType::Uint8;
    case reflection::Short:
      return BinaryRegionType::Int16;
    case reflection::UShort:
      return BinaryRegionType::Uint16;
    case reflection::Int:
      return BinaryRegionType::Uint32;
    case reflection::UInt:
      return BinaryRegionType::Uint32;
    case reflection::Long:
      return BinaryRegionType::Int64;
    case reflection::ULong:
      return BinaryRegionType::Uint64;
    case reflection::Float:
      return BinaryRegionType::Float;
    case reflection::Double:
      return BinaryRegionType::Double;
    default:
      return BinaryRegionType::Unknown;
  }
}

inline static std::string ToString(const BinaryRegionType type) {
  switch (type) {
    case BinaryRegionType::UOffset:
      return "UOffset32";
    case BinaryRegionType::UOffset64:
      return "UOffset64";
    case BinaryRegionType::SOffset:
      return "SOffset32";
    case BinaryRegionType::VOffset:
      return "VOffset16";
    case BinaryRegionType::Bool:
      return "bool";
    case BinaryRegionType::Char:
      return "char";
    case BinaryRegionType::Byte:
      return "int8_t";
    case BinaryRegionType::Uint8:
      return "uint8_t";
    case BinaryRegionType::Uint16:
      return "uint16_t";
    case BinaryRegionType::Uint32:
      return "uint32_t";
    case BinaryRegionType::Uint64:
      return "uint64_t";
    case BinaryRegionType::Int8:
      return "int8_t";
    case BinaryRegionType::Int16:
      return "int16_t";
    case BinaryRegionType::Int32:
      return "int32_t";
    case BinaryRegionType::Int64:
      return "int64_t";
    case BinaryRegionType::Double:
      return "double";
    case BinaryRegionType::Float:
      return "float";
    case BinaryRegionType::UType:
      return "UType8";
    case BinaryRegionType::Unknown:
      return "?uint8_t";
    default:
      return "todo";
  }
}

class BinaryAnnotator {
 public:
  explicit BinaryAnnotator(const uint8_t* const bfbs,
                           const uint64_t bfbs_length,
                           const uint8_t* const binary,
                           const uint64_t binary_length,
                           const bool is_size_prefixed)
      : bfbs_(binary_annotator_internal::MakeSafeSpan(bfbs, bfbs_length)),
        has_bfbs_(true),
        schema_(nullptr),
        root_table_(""),
        binary_(binary_annotator_internal::MakeSafeSpan(binary, binary_length)),
        is_size_prefixed_(is_size_prefixed) {}

  BinaryAnnotator(const reflection::Schema* schema,
                  const std::string& root_table, const uint8_t* binary,
                  uint64_t binary_length, bool is_size_prefixed)
      : bfbs_(),
        has_bfbs_(false),
        schema_(schema),
        root_table_(root_table),
        binary_(binary_annotator_internal::MakeSafeSpan(binary, binary_length)),
        is_size_prefixed_(is_size_prefixed) {}

  std::map<uint64_t, BinarySection> Annotate();

 private:
  struct VTable {
    struct Entry {
      const reflection::Field* field = nullptr;
      uint16_t offset_from_table = 0;
    };

    const reflection::Object* referring_table = nullptr;

    // Field ID -> {field def, offset from table}
    std::map<uint16_t, Entry> fields;

    uint16_t vtable_size = 0;
    uint16_t table_size = 0;
  };

  uint64_t BuildHeader(uint64_t offset);

  // VTables can be shared across instances or even across objects. This
  // attempts to get an existing vtable given the offset and table type,
  // otherwise it will built the vtable, memorize it, and return the built
  // VTable. Returns nullptr if building the VTable fails.
  VTable* GetOrBuildVTable(uint64_t offset, const reflection::Object* table,
                           uint64_t offset_of_referring_table);

  void BuildTable(uint64_t offset, const BinarySectionType type,
                  const reflection::Object* table);

  uint64_t BuildStruct(uint64_t offset, std::vector<BinaryRegion>& regions,
                       const std::string& referring_field_name,
                       const reflection::Object* structure);

  void BuildString(uint64_t offset, const reflection::Object* table,
                   const reflection::Field* field);

  void BuildVector(uint64_t offset, const reflection::Object* table,
                   const reflection::Field* field, uint64_t parent_table_offset,
                   const std::map<uint16_t, VTable::Entry>& vtable_fields);

  std::string BuildUnion(uint64_t offset, uint8_t realized_type,
                         const reflection::Field* field);

  void FixMissingRegions();
  void FixMissingSections();

  inline bool IsValidOffset(const uint64_t offset) const {
    return offset < binary_.size();
  }

  inline bool IsValidRange(const uint64_t offset, const uint64_t length) const {
    return binary_annotator_internal::IsValidRange(binary_, offset, length);
  }

  // Determines if performing a GetScalar request for `T` at `offset` would read
  // past the end of the binary.
  template <typename T>
  inline bool IsValidRead(const uint64_t offset) const {
    return IsValidRead(offset, sizeof(T));
  }

  inline bool IsValidRead(const uint64_t offset, const uint64_t length) const {
    return length > 0 && IsValidRange(offset, length);
  }

  // Calculate the number of bytes remaining from the given offset. If offset is
  // >= binary_.size(), 0 is returned.
  uint64_t RemainingBytes(const uint64_t offset) const {
    return IsValidOffset(offset) ? binary_.size() - offset : 0;
  }

  template <typename T>
  flatbuffers::Optional<T> ReadScalar(const uint64_t offset) const {
    return binary_annotator_internal::ReadScalarFromSpan<T>(binary_, offset);
  }

  // Adds the provided `section` keyed by the `offset` it occurs at. If a
  // section is already added at that offset, it doesn't replace the existing
  // one.
  void AddSection(const uint64_t offset, const BinarySection& section) {
    sections_.insert(std::make_pair(offset, section));
  }

  const reflection::Object* GetObject(const int32_t index) const {
    if (schema_ == nullptr || schema_->objects() == nullptr || index < 0 ||
        static_cast<uoffset_t>(index) >= schema_->objects()->size()) {
      return nullptr;
    }
    return schema_->objects()->Get(static_cast<uoffset_t>(index));
  }

  const reflection::Enum* GetEnum(const int32_t index) const {
    if (schema_ == nullptr || schema_->enums() == nullptr || index < 0 ||
        static_cast<uoffset_t>(index) >= schema_->enums()->size()) {
      return nullptr;
    }
    return schema_->enums()->Get(static_cast<uoffset_t>(index));
  }

  bool IsInlineField(const reflection::Field* const field) const {
    if (field == nullptr || field->type() == nullptr) {
      return false;
    }
    if (field->type()->base_type() == reflection::BaseType::Obj) {
      const reflection::Object* const obj = GetObject(field->type()->index());
      return obj != nullptr && obj->is_struct();
    }
    return IsScalar(field->type()->base_type());
  }

  bool IsUnionType(const reflection::BaseType type) const {
    return (type == reflection::BaseType::UType ||
            type == reflection::BaseType::Union);
  }

  bool IsUnionType(const reflection::Field* const field) const {
    return field != nullptr && field->type() != nullptr &&
           IsUnionType(field->type()->base_type()) &&
           field->type()->index() >= 0;
  }

  bool IsValidUnionValue(const reflection::Field* const field,
                         const uint8_t value) const {
    return IsUnionType(field) &&
           IsValidUnionValue(field->type()->index(), value);
  }

  bool IsValidUnionValue(const int32_t enum_id, const uint8_t value) const {
    const reflection::Enum* const enum_def = GetEnum(enum_id);
    if (enum_def == nullptr || enum_def->values() == nullptr) {
      return false;
    }

    return value < enum_def->values()->size();
  }

  uint64_t GetElementSize(const reflection::Field* const field) const {
    if (field == nullptr || field->type() == nullptr) {
      return 0;
    }
    if (IsScalar(field->type()->element())) {
      return binary_annotator_internal::SafeGetTypeSize(
          field->type()->element());
    }

    switch (field->type()->element()) {
      case reflection::BaseType::Obj: {
        const reflection::Object* const obj = GetObject(field->type()->index());
        if (obj == nullptr) {
          return 0;
        }
        if (obj->is_struct()) {
          return obj->bytesize() > 0 ? static_cast<uint64_t>(obj->bytesize())
                                     : 0;
        }
        return sizeof(uint32_t);
      }
      default:
        return sizeof(uint32_t);
    }
  }

  bool ContainsSection(const uint64_t offset) const;

  const reflection::Object* RootTable() const;

  // The schema for the binary file
  const span<const uint8_t> bfbs_;
  const bool has_bfbs_;
  const reflection::Schema* schema_;
  const std::string root_table_;

  // The binary data itself.
  const span<const uint8_t> binary_;
  const bool is_size_prefixed_;

  // Map of binary offset to vtables, to dedupe vtables.
  std::map<uint64_t, std::list<VTable>> vtables_;

  // The annotated binary sections, indexed by their absolute offset.
  std::map<uint64_t, BinarySection> sections_;

  // Active table/struct stacks and recursion depth to guard against cyclic
  // graphs and malformed schemas.
  std::set<uint64_t> active_tables_;
  std::set<const reflection::Object*> active_structs_;
  size_t recursion_depth_ = 0;
};

}  // namespace flatbuffers

#endif  // FLATBUFFERS_BINARY_ANNOTATOR_H_
