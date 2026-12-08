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

#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <ios>
#include <limits>
#include <list>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "bfbs_view.h"
#include "flatbuffers/base.h"
#include "flatbuffers/bounded_access.h"
#include "flatbuffers/reflection.h"
#include "flatbuffers/reflection_generated.h"
#include "flatbuffers/stl_emulation.h"

namespace flatbuffers {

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
      : bfbs_(bfbs),
        bfbs_length_(bfbs_length),
        schema_(nullptr),
        bfbs_view_(),
        schema_access_valid_(true),
        root_table_(""),
        binary_(binary),
        binary_length_(binary_length),
        is_size_prefixed_(is_size_prefixed) {}

  // Extent-aware counterpart to the legacy reflection::Schema* constructor.
  // Keeping the BFBS extent allows root-table name lookup to stay bounded.
  BinaryAnnotator(const uint8_t* const bfbs, const uint64_t bfbs_length,
                  const std::string& root_table, const uint8_t* const binary,
                  const uint64_t binary_length, const bool is_size_prefixed)
      : bfbs_(bfbs),
        bfbs_length_(bfbs_length),
        schema_(nullptr),
        bfbs_view_(),
        schema_access_valid_(true),
        root_table_(root_table),
        binary_(binary),
        binary_length_(binary_length),
        is_size_prefixed_(is_size_prefixed) {}

  BinaryAnnotator(const reflection::Schema* schema,
                  const std::string& root_table, const uint8_t* binary,
                  uint64_t binary_length, bool is_size_prefixed)
      : bfbs_(nullptr),
        bfbs_length_(0),
        schema_(schema),
        bfbs_view_(),
        schema_access_valid_(true),
        root_table_(root_table),
        binary_(binary),
        binary_length_(binary_length),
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
                       const std::string referring_field_name,
                       const reflection::Object* structure);

  void BuildString(uint64_t offset, const reflection::Object* table,
                   const reflection::Field* field);

  void BuildVector(uint64_t offset, const reflection::Object* table,
                   const reflection::Field* field, uint64_t parent_table_offset,
                   const std::map<uint16_t, VTable::Entry> vtable_fields);

  std::string BuildUnion(uint64_t offset, uint8_t realized_type,
                         const reflection::Field* field);

  void FixMissingRegions();
  void FixMissingSections();

  inline bool IsValidOffset(const uint64_t offset) const {
    return offset < binary_length_;
  }

  // Determines if performing a GetScalar request for `T` at `offset` would read
  // passed the end of the binary.
  template <typename T>
  inline bool IsValidRead(const uint64_t offset) const {
    return IsValidRead(offset, sizeof(T));
  }

  inline bool IsValidRead(const uint64_t offset, const uint64_t length) const {
    const uint64_t max_offset =
        static_cast<uint64_t>((std::numeric_limits<ptrdiff_t>::max)());
    return offset <= binary_length_ && length <= binary_length_ - offset &&
           offset <= max_offset && length <= max_offset - offset;
  }

  // Calculate the number of bytes remaining from the given offset. If offset is
  // > binary_length, 0 is returned.
  uint64_t RemainingBytes(const uint64_t offset) const {
    return IsValidOffset(offset) ? binary_length_ - offset : 0;
  }

  template <typename T>
  flatbuffers::Optional<T> ReadScalar(const uint64_t offset) const {
    if (!binary_ ||
        binary_length_ >
            static_cast<uint64_t>((std::numeric_limits<size_t>::max)()) ||
        offset > static_cast<uint64_t>((std::numeric_limits<size_t>::max)())) {
      return flatbuffers::nullopt;
    }

    const bounded::BufferView buffer(binary_,
                                     static_cast<size_t>(binary_length_));
    T value;
    if (!buffer.Read(static_cast<size_t>(offset), value)) {
      return flatbuffers::nullopt;
    }
    return value;
  }

  // Adds the provided `section` keyed by the `offset` it occurs at. If a
  // section is already added at that offset, it doesn't replace the existing
  // one.
  void AddSection(const uint64_t offset, const BinarySection& section) {
    sections_.insert(std::make_pair(offset, section));
  }

  const reflection::Type* GetSchemaFieldType(
      const reflection::Field* const field) {
    if (!bfbs_view_.valid()) return field->type();
    const reflection::Type* type = nullptr;
    if (!field || !bfbs_view_.GetFieldType(field, type) || !type) {
      schema_access_valid_ = false;
      return nullptr;
    }
    return type;
  }

  bool GetSchemaObjectIsStruct(const reflection::Object* object);
  uint64_t GetSchemaObjectByteSize(const reflection::Object* object);

  std::string GetSchemaObjectName(const reflection::Object* const object) {
    if (!bfbs_view_.valid()) return object->name()->str();
    std::string value;
    if (!object || !bfbs_view_.GetStringField(
                       object, reflection::Object::VT_NAME, value)) {
      schema_access_valid_ = false;
      return std::string();
    }
    return value;
  }

  std::string GetSchemaFieldName(const reflection::Field* const field) {
    if (!bfbs_view_.valid()) return field->name()->str();
    std::string value;
    if (!field ||
        !bfbs_view_.GetStringField(field, reflection::Field::VT_NAME, value)) {
      schema_access_valid_ = false;
      return std::string();
    }
    return value;
  }

  uint16_t GetSchemaFieldId(const reflection::Field* const field) {
    if (!bfbs_view_.valid()) return field->id();
    uint16_t value = 0;
    if (!field || !bfbs_view_.GetScalarField(field, reflection::Field::VT_ID,
                                             uint16_t{0}, value)) {
      schema_access_valid_ = false;
      return 0;
    }
    return value;
  }

  uint16_t GetSchemaFieldPadding(const reflection::Field* const field) {
    if (!bfbs_view_.valid()) return field->padding();
    uint16_t value = 0;
    if (!field ||
        !bfbs_view_.GetScalarField(field, reflection::Field::VT_PADDING,
                                   uint16_t{0}, value)) {
      schema_access_valid_ = false;
      return 0;
    }
    return value;
  }

  bool GetSchemaFieldRequired(const reflection::Field* const field) {
    if (!bfbs_view_.valid()) return field->required();
    uint8_t value = 0;
    if (!field ||
        !bfbs_view_.GetScalarField(field, reflection::Field::VT_REQUIRED,
                                   uint8_t{0}, value)) {
      schema_access_valid_ = false;
      return false;
    }
    return value != 0;
  }

  bool GetSchemaFieldOffset64(const reflection::Field* const field) {
    if (!bfbs_view_.valid()) return field->offset64();
    uint8_t value = 0;
    if (!field ||
        !bfbs_view_.GetScalarField(field, reflection::Field::VT_OFFSET64,
                                   uint8_t{0}, value)) {
      schema_access_valid_ = false;
      return false;
    }
    return value != 0;
  }

  int64_t GetSchemaFieldDefaultInteger(const reflection::Field* const field) {
    if (!bfbs_view_.valid()) return field->default_integer();
    int64_t value = 0;
    if (!field ||
        !bfbs_view_.GetScalarField(field, reflection::Field::VT_DEFAULT_INTEGER,
                                   int64_t{0}, value)) {
      schema_access_valid_ = false;
      return 0;
    }
    return value;
  }

  double GetSchemaFieldDefaultReal(const reflection::Field* const field) {
    if (!bfbs_view_.valid()) return field->default_real();
    double value = 0;
    if (!field ||
        !bfbs_view_.GetScalarField(field, reflection::Field::VT_DEFAULT_REAL,
                                   double{0}, value)) {
      schema_access_valid_ = false;
      return 0;
    }
    return value;
  }

  reflection::BaseType GetSchemaTypeBaseType(const reflection::Type* const type,
                                             bool use_element = false) {
    if (bfbs_view_.valid()) {
      int8_t value = 0;
      const voffset_t field = use_element ? reflection::Type::VT_ELEMENT
                                          : reflection::Type::VT_BASE_TYPE;
      if (!type || !bfbs_view_.GetScalarField(type, field, int8_t{0}, value) ||
          value < 0 || value >= static_cast<int8_t>(reflection::MaxBaseType)) {
        schema_access_valid_ = false;
        return reflection::None;
      }
      return static_cast<reflection::BaseType>(value);
    }
    return use_element ? type->element() : type->base_type();
  }

  int32_t GetSchemaTypeIndex(const reflection::Type* const type) {
    if (!bfbs_view_.valid()) return type->index();
    int32_t value = -1;
    if (!type ||
        !bfbs_view_.GetScalarField(type, reflection::Type::VT_INDEX,
                                   int32_t{-1}, value) ||
        value < -1) {
      schema_access_valid_ = false;
      return -1;
    }
    return value;
  }

  uint16_t GetSchemaTypeFixedLength(const reflection::Type* const type) {
    if (!bfbs_view_.valid()) return type->fixed_length();
    uint16_t value = 0;
    if (!type ||
        !bfbs_view_.GetScalarField(type, reflection::Type::VT_FIXED_LENGTH,
                                   uint16_t{0}, value)) {
      schema_access_valid_ = false;
      return 0;
    }
    return value;
  }

  bool IsInlineField(const reflection::Field* const field) {
    const reflection::Type* const type = GetSchemaFieldType(field);
    const reflection::BaseType base_type = GetSchemaTypeBaseType(type);
    if (base_type == reflection::BaseType::Obj) {
      const auto* object = GetObjectByIndex(GetSchemaTypeIndex(type));
      return object && GetSchemaObjectIsStruct(object);
    }
    return IsScalar(base_type);
  }

  bool IsUnionType(const reflection::BaseType type) {
    return (type == reflection::BaseType::UType ||
            type == reflection::BaseType::Union);
  }

  bool IsUnionType(const reflection::Field* const field) {
    const reflection::Type* const type = GetSchemaFieldType(field);
    return IsUnionType(GetSchemaTypeBaseType(type)) &&
           GetSchemaTypeIndex(type) >= 0;
  }

  bool IsValidUnionValue(const reflection::Field* const field,
                         const uint8_t value) {
    const reflection::Type* const type = GetSchemaFieldType(field);
    const int32_t enum_index = GetSchemaTypeIndex(type);
    return IsUnionType(GetSchemaTypeBaseType(type)) && enum_index >= 0 &&
           IsValidUnionValue(static_cast<uint32_t>(enum_index), value);
  }

  bool IsValidUnionValue(const uint32_t enum_id, const uint8_t value) {
    if (enum_id >
        static_cast<uint32_t>((std::numeric_limits<int32_t>::max)())) {
      return false;
    }

    const reflection::Enum* enum_def =
        GetEnumByIndex(static_cast<int32_t>(enum_id));
    if (enum_def == nullptr) return false;

    if (bfbs_view_.valid()) {
      size_t value_count = 0;
      if (!bfbs_view_.GetTableVectorSize(enum_def, reflection::Enum::VT_VALUES,
                                         value_count)) {
        schema_access_valid_ = false;
        return false;
      }
      return static_cast<size_t>(value) < value_count;
    }
    return value < enum_def->values()->size();
  }

  uint64_t GetElementSize(const reflection::Field* const field) {
    if (bfbs_view_.valid()) {
      const reflection::Type* type = nullptr;
      uint8_t element = 0;
      if (!bfbs_view_.GetFieldType(field, type) || !type ||
          !bfbs_view_.GetScalarField(type, reflection::Type::VT_ELEMENT,
                                     uint8_t{0}, element) ||
          element >= static_cast<uint8_t>(reflection::MaxBaseType)) {
        schema_access_valid_ = false;
        return 0;
      }
      const auto element_type = static_cast<reflection::BaseType>(element);
      if (IsScalar(element_type)) return GetTypeSize(element_type);
      if (element_type == reflection::BaseType::Obj) {
        int32_t type_index = -1;
        if (!bfbs_view_.GetScalarField(type, reflection::Type::VT_INDEX,
                                       int32_t{-1}, type_index)) {
          schema_access_valid_ = false;
          return 0;
        }
        const auto* object = GetObjectByIndex(type_index);
        if (!object) {
          schema_access_valid_ = false;
          return 0;
        }
        if (!GetSchemaObjectIsStruct(object)) return sizeof(uint32_t);
        return GetSchemaObjectByteSize(object);
      }
      return sizeof(uint32_t);
    }

    const reflection::Type* const field_type = GetSchemaFieldType(field);
    const reflection::BaseType element_type =
        GetSchemaTypeBaseType(field_type, true);
    if (IsScalar(element_type)) return GetTypeSize(element_type);

    switch (element_type) {
      case reflection::BaseType::Obj: {
        const auto* object = GetObjectByIndex(GetSchemaTypeIndex(field_type));
        if (!object) return 0;
        return GetSchemaObjectIsStruct(object) ? GetSchemaObjectByteSize(object)
                                               : sizeof(uint32_t);
      }
      default:
        return sizeof(uint32_t);
    }
  }

  bool ContainsSection(const uint64_t offset);

  const reflection::Object* RootTable() const;
  const reflection::Object* GetObjectByIndex(int32_t index) const;
  const reflection::Enum* GetEnumByIndex(int32_t index) const;
  void ForAllFields(const reflection::Object* object, bool reverse,
                    std::function<void(const reflection::Field*)> func);

  // The schema for the binary file
  const uint8_t* bfbs_;
  const uint64_t bfbs_length_;
  const reflection::Schema* schema_;
  BfbsView bfbs_view_;
  mutable bool schema_access_valid_;
  const std::string root_table_;

  // The binary data itself.
  const uint8_t* binary_;
  const uint64_t binary_length_;
  const bool is_size_prefixed_;

  // Map of binary offset to vtables, to dedupe vtables.
  std::map<uint64_t, std::list<VTable>> vtables_;

  // The annotated binary sections, index by their absolute offset.
  std::map<uint64_t, BinarySection> sections_;
};

}  // namespace flatbuffers

#endif  // FLATBUFFERS_BINARY_ANNOTATOR_H_
