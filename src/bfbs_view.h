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

#ifndef FLATBUFFERS_SRC_BFBS_VIEW_H_
#define FLATBUFFERS_SRC_BFBS_VIEW_H_

#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <vector>

#include "flatbuffers/bounded_access.h"
#include "flatbuffers/reflection.h"
#include "flatbuffers/reflection_generated.h"
#include "flatbuffers/verifier.h"

namespace flatbuffers {

// Internal zero-copy access to a structurally verified binary schema. It is
// intentionally kept under src/ so its implementation can evolve without
// changing installed headers or public ABI.
class BfbsView {
 public:
  BfbsView()
      : buffer_(),
        root_(),
        schema_(nullptr),
        objects_(),
        enums_(),
        valid_(false) {}

  static bool Create(const uint8_t* data, size_t size, BfbsView& result) {
    result = BfbsView();
    if (!data || size < FLATBUFFERS_MIN_BUFFER_SIZE) return false;

    Verifier verifier(data, size);
    if (!reflection::VerifySchemaBuffer(verifier)) return false;

    BfbsView candidate;
    candidate.buffer_ = bounded::BufferView(data, size);
    size_t root_offset;
    const uint8_t* root_address;
    if (!candidate.buffer_.GetRoot(candidate.root_) ||
        !candidate.root_.GetTableOffset(root_offset) ||
        !candidate.buffer_.GetSpan(root_offset, sizeof(soffset_t),
                                   root_address) ||
        !candidate.root_.GetTableVector(reflection::Schema::VT_OBJECTS,
                                        candidate.objects_) ||
        !candidate.root_.GetTableVector(reflection::Schema::VT_ENUMS,
                                        candidate.enums_)) {
      return false;
    }
    candidate.schema_ =
        reinterpret_cast<const reflection::Schema*>(root_address);
    candidate.valid_ = true;
    if (!candidate.ValidateTypeIndices() ||
        !candidate.ValidateRootObjectMembership()) {
      return false;
    }
    result = candidate;
    return true;
  }

  bool valid() const { return valid_; }

  const reflection::Schema* schema() const {
    return valid_ ? schema_ : nullptr;
  }

  bool GetAdvancedFeatures(uint64_t& value) const {
    return valid_ && root_.GetScalar(reflection::Schema::VT_ADVANCED_FEATURES,
                                     uint64_t{0}, value);
  }

  bool GetSchemaStringField(voffset_t field, std::string& value) const {
    return valid_ && GetStringField(schema_, field, value);
  }

  bool GetObjectByIndex(int32_t index,
                        const reflection::Object*& object) const {
    const uint8_t* address;
    if (!valid_ || index < 0 ||
        !GetTableAddress(objects_, static_cast<size_t>(index), address)) {
      object = nullptr;
      return false;
    }
    object = reinterpret_cast<const reflection::Object*>(address);
    return true;
  }

  bool GetEnumByIndex(int32_t index, const reflection::Enum*& enum_def) const {
    const uint8_t* address;
    if (!valid_ || index < 0 ||
        !GetTableAddress(enums_, static_cast<size_t>(index), address)) {
      enum_def = nullptr;
      return false;
    }
    enum_def = reinterpret_cast<const reflection::Enum*>(address);
    return true;
  }

  // Resolve service and RPC-call names through the verified BFBS extent rather
  // than the generated pointer-only KeyCompareWithValue methods.
  bool FindServiceByName(const std::string& name,
                         bounded::TableView& service) const {
    service = bounded::TableView();
    if (!valid_) return false;
    bool present = false;
    if (!root_.HasField(reflection::Schema::VT_SERVICES, present)) return false;
    if (!present) return true;
    bounded::OffsetVectorView<bounded::TableView> services;
    return root_.GetTableVector(reflection::Schema::VT_SERVICES, services) &&
           FindNamedTable(services, reflection::Service::VT_NAME, name,
                          service);
  }

  bool FindRpcCallByName(const std::string& service_name,
                         const std::string& call_name,
                         bounded::TableView& call) const {
    call = bounded::TableView();
    bounded::TableView service_view;
    if (!FindServiceByName(service_name, service_view)) return false;
    if (!service_view.valid()) return true;

    bool calls_present = false;
    bounded::OffsetVectorView<bounded::TableView> calls;
    if (!service_view.HasField(reflection::Service::VT_CALLS, calls_present)) {
      return false;
    }
    if (!calls_present) return true;
    return service_view.GetTableVector(reflection::Service::VT_CALLS, calls) &&
           FindNamedTable(calls, reflection::RPCCall::VT_NAME, call_name, call);
  }

  // Resolves a union enum value by its numeric key using checked views into
  // the verified BFBS buffer. EnumVal vectors are serialized in key order.
  bool FindEnumValueByValue(const reflection::Enum* enum_def, int64_t value,
                            const reflection::EnumVal*& enum_value) const {
    enum_value = nullptr;
    if (!valid_ || !enum_def) return false;

    size_t enum_offset;
    bounded::TableView enum_view;
    bounded::OffsetVectorView<bounded::TableView> values;
    if (!buffer_.OffsetOf(reinterpret_cast<const uint8_t*>(enum_def),
                          sizeof(soffset_t), enum_offset) ||
        !buffer_.GetTableAt(enum_offset, enum_view) ||
        !enum_view.GetTableVector(reflection::Enum::VT_VALUES, values)) {
      return false;
    }

    size_t first = 0;
    size_t last = values.size();
    while (first < last) {
      const size_t middle = first + (last - first) / 2;
      bounded::TableView candidate;
      int64_t candidate_value = 0;
      if (!values.Get(middle, candidate) ||
          !candidate.GetScalar(reflection::EnumVal::VT_VALUE, int64_t{0},
                               candidate_value)) {
        return false;
      }
      if (candidate_value < value) {
        first = middle + 1;
      } else if (candidate_value > value) {
        last = middle;
      } else {
        size_t value_offset;
        const uint8_t* address;
        if (!candidate.GetTableOffset(value_offset) ||
            !buffer_.GetSpan(value_offset, sizeof(soffset_t), address)) {
          return false;
        }
        enum_value = reinterpret_cast<const reflection::EnumVal*>(address);
        return true;
      }
    }
    return true;
  }

  bool GetRootTable(const reflection::Object*& object) const {
    object = nullptr;
    if (!valid_) return false;
    bool present;
    if (!root_.HasField(reflection::Schema::VT_ROOT_TABLE, present)) {
      return false;
    }
    if (!present) return true;
    bounded::TableView root_table_view;
    size_t offset;
    const uint8_t* address;
    if (!root_.GetTable(reflection::Schema::VT_ROOT_TABLE, root_table_view) ||
        !root_table_view.GetTableOffset(offset) ||
        !buffer_.GetSpan(offset, sizeof(soffset_t), address)) {
      return false;
    }
    object = reinterpret_cast<const reflection::Object*>(address);
    return true;
  }

  // Finds an object field by name using the verified BFBS extent. This is
  // used by extent-aware reflection operations instead of generated
  // KeyCompareWithValue, which has no owning-buffer extent.
  bool FindFieldByName(const reflection::Object* owner, const std::string& name,
                       const reflection::Field*& field) const {
    field = nullptr;
    if (!valid_ || !owner) return false;

    size_t owner_offset;
    bounded::TableView owner_view;
    bounded::OffsetVectorView<bounded::TableView> fields;
    if (!buffer_.OffsetOf(reinterpret_cast<const uint8_t*>(owner),
                          sizeof(soffset_t), owner_offset) ||
        !buffer_.GetTableAt(owner_offset, owner_view) ||
        !owner_view.GetTableVector(reflection::Object::VT_FIELDS, fields)) {
      return false;
    }

    size_t query_length = 0;
    while (query_length < name.size() && name[query_length] != '\0') {
      ++query_length;
    }
    size_t first = 0;
    size_t last = fields.size();
    while (first < last) {
      const size_t middle = first + (last - first) / 2;
      bounded::TableView candidate;
      bounded::StringView candidate_name;
      if (!fields.Get(middle, candidate) ||
          !candidate.GetString(reflection::Field::VT_NAME, candidate_name)) {
        return false;
      }
      size_t i = 0;
      const size_t common_length = query_length < candidate_name.size()
                                       ? query_length
                                       : candidate_name.size();
      int comparison = 0;
      for (; i < common_length; ++i) {
        char byte;
        if (!candidate_name.Get(i, byte)) return false;
        if (byte == '\0') break;
        const unsigned char left = static_cast<unsigned char>(byte);
        const unsigned char right = static_cast<unsigned char>(name[i]);
        if (left != right) {
          comparison = left < right ? -1 : 1;
          break;
        }
      }
      if (comparison == 0) {
        if (i < query_length) {
          comparison = -1;
        } else if (i < candidate_name.size()) {
          char byte;
          if (!candidate_name.Get(i, byte)) return false;
          comparison = byte == '\0' ? 0 : 1;
        }
      }
      if (comparison < 0) {
        first = middle + 1;
      } else if (comparison > 0) {
        last = middle;
      } else {
        size_t field_offset;
        const uint8_t* address;
        if (!candidate.GetTableOffset(field_offset) ||
            !buffer_.GetSpan(field_offset, sizeof(soffset_t), address)) {
          return false;
        }
        field = reinterpret_cast<const reflection::Field*>(address);
        return true;
      }
    }
    return true;
  }

  // Finds a schema object by name without using generated KeyCompareWithValue,
  // whose legacy table API has no way to validate the serialized string extent.
  // The object vector is sorted by key, so this retains LookupByKey's
  // logarithmic search while reading every candidate name through bounded
  // views. The comparison treats a serialized key as a C string, matching the
  // generated reflection lookup for valid schema names.
  bool FindObjectByName(const std::string& name,
                        const reflection::Object*& object) const {
    object = nullptr;
    if (!valid_) return false;

    size_t first = 0;
    size_t last = objects_.size();
    while (first < last) {
      const size_t middle = first + (last - first) / 2;
      bounded::TableView candidate;
      bounded::StringView candidate_name;
      if (!objects_.Get(middle, candidate) ||
          !candidate.GetString(reflection::Object::VT_NAME, candidate_name)) {
        return false;
      }

      int comparison = 0;
      size_t i = 0;
      const size_t common_length = name.size() < candidate_name.size()
                                       ? name.size()
                                       : candidate_name.size();
      for (; i < common_length; ++i) {
        char candidate_byte;
        if (!candidate_name.Get(i, candidate_byte)) return false;
        if (candidate_byte == '\0') break;
        const unsigned char left = static_cast<unsigned char>(candidate_byte);
        const unsigned char right = static_cast<unsigned char>(name[i]);
        if (left != right) {
          comparison = left < right ? -1 : 1;
          break;
        }
      }
      if (comparison == 0) {
        if (i < name.size()) {
          // The serialized key ended before the query (by length or NUL).
          comparison = -1;
        } else if (i < candidate_name.size()) {
          char next_byte;
          if (!candidate_name.Get(i, next_byte)) return false;
          comparison = next_byte == '\0' ? 0 : 1;
        }
      }

      if (comparison < 0) {
        first = middle + 1;
      } else if (comparison > 0) {
        last = middle;
      } else {
        const uint8_t* address;
        if (!GetTableAddress(objects_, middle, address)) return false;
        object = reinterpret_cast<const reflection::Object*>(address);
        return true;
      }
    }
    return true;
  }

  bool ForAllObjects(
      std::function<void(const reflection::Object*)> func) const {
    return ForAllTables(objects_, func);
  }

  bool ForAllEnums(std::function<void(const reflection::Enum*)> func) const {
    return ForAllTables(enums_, func);
  }

  bool ForAllFields(const reflection::Object* object, bool reverse,
                    std::function<void(const reflection::Field*)> func) const {
    if (!valid_ || !object) return false;

    size_t object_offset;
    bounded::TableView object_view;
    bounded::OffsetVectorView<bounded::TableView> fields;
    if (!buffer_.OffsetOf(reinterpret_cast<const uint8_t*>(object),
                          sizeof(soffset_t), object_offset) ||
        !buffer_.GetTableAt(object_offset, object_view) ||
        !object_view.GetTableVector(reflection::Object::VT_FIELDS, fields)) {
      return false;
    }

    const uint32_t invalid_index = (std::numeric_limits<uint32_t>::max)();
    if (fields.size() > static_cast<size_t>(invalid_index)) return false;
    std::vector<uint32_t> field_index_by_id(fields.size(), invalid_index);
    for (size_t i = 0; i < fields.size(); ++i) {
      bounded::TableView field;
      uint16_t id = 0;
      if (!fields.Get(i, field) ||
          !field.GetScalar(reflection::Field::VT_ID, uint16_t{0}, id) ||
          static_cast<size_t>(id) >= field_index_by_id.size() ||
          field_index_by_id[id] != invalid_index) {
        return false;
      }
      field_index_by_id[id] = static_cast<uint32_t>(i);
    }
    for (size_t i = 0; i < field_index_by_id.size(); ++i) {
      if (field_index_by_id[i] == invalid_index) return false;
    }

    for (size_t i = 0; i < field_index_by_id.size(); ++i) {
      const size_t ordered_position =
          reverse ? field_index_by_id.size() - (i + 1) : i;
      const uint8_t* address;
      if (!GetTableAddress(fields, field_index_by_id[ordered_position],
                           address)) {
        return false;
      }
      func(reinterpret_cast<const reflection::Field*>(address));
    }
    return true;
  }

  bool GetEnumValueByIndex(const reflection::Enum* enum_def, size_t index,
                           const reflection::EnumVal*& enum_value) const {
    enum_value = nullptr;
    if (!valid_ || !enum_def) return false;

    size_t enum_offset;
    bounded::TableView enum_view;
    bounded::OffsetVectorView<bounded::TableView> values;
    const uint8_t* address;
    if (!buffer_.OffsetOf(reinterpret_cast<const uint8_t*>(enum_def),
                          sizeof(soffset_t), enum_offset) ||
        !buffer_.GetTableAt(enum_offset, enum_view) ||
        !enum_view.GetTableVector(reflection::Enum::VT_VALUES, values) ||
        !GetTableAddress(values, index, address)) {
      return false;
    }
    enum_value = reinterpret_cast<const reflection::EnumVal*>(address);
    return true;
  }

  bool GetEnumValueUnionType(const reflection::EnumVal* enum_value,
                             const reflection::Type*& type) const {
    type = nullptr;
    if (!valid_ || !enum_value) return false;

    size_t value_offset;
    size_t type_offset;
    bounded::TableView value_view;
    bounded::TableView type_view;
    const uint8_t* address;
    if (!buffer_.OffsetOf(reinterpret_cast<const uint8_t*>(enum_value),
                          sizeof(soffset_t), value_offset) ||
        !buffer_.GetTableAt(value_offset, value_view) ||
        !value_view.GetTable(reflection::EnumVal::VT_UNION_TYPE, type_view) ||
        !type_view.GetTableOffset(type_offset) ||
        !buffer_.GetSpan(type_offset, sizeof(soffset_t), address)) {
      return false;
    }
    type = reinterpret_cast<const reflection::Type*>(address);
    return true;
  }

  bool ForAllEnumValues(
      const reflection::Enum* enum_def,
      std::function<void(const reflection::EnumVal*)> func) const {
    if (!valid_ || !enum_def) return false;

    size_t enum_offset;
    bounded::TableView enum_view;
    bounded::OffsetVectorView<bounded::TableView> values;
    if (!buffer_.OffsetOf(reinterpret_cast<const uint8_t*>(enum_def),
                          sizeof(soffset_t), enum_offset) ||
        !buffer_.GetTableAt(enum_offset, enum_view) ||
        !enum_view.GetTableVector(reflection::Enum::VT_VALUES, values)) {
      return false;
    }
    for (size_t i = 0; i < values.size(); ++i) {
      const uint8_t* address;
      if (!GetTableAddress(values, i, address)) return false;
      func(reinterpret_cast<const reflection::EnumVal*>(address));
    }
    return true;
  }

  bool ForAllDocumentation(
      const flatbuffers::Vector<flatbuffers::Offset<flatbuffers::String>>*
          documentation,
      std::function<void(const std::string&)> func) const {
    if (!valid_) return false;
    if (!documentation) return true;

    size_t vector_offset;
    bounded::OffsetVectorView<bounded::StringView> strings;
    if (!buffer_.OffsetOf(reinterpret_cast<const uint8_t*>(documentation),
                          sizeof(uoffset_t), vector_offset) ||
        !bounded::OffsetVectorView<bounded::StringView>::Create(
            buffer_, vector_offset, strings)) {
      return false;
    }
    for (size_t i = 0; i < strings.size(); ++i) {
      bounded::StringView view;
      const char* data;
      size_t length;
      if (!strings.Get(i, view) || !view.GetSpan(data, length)) return false;
      func(std::string(data, length));
    }
    return true;
  }

  // Read a documentation vector directly from its owning BFBS table field.
  // This lets internal generators use the verified buffer extent instead of
  // extracting a legacy Vector pointer from a generated reflection object.
  bool ForAllDocumentationField(
      const void* owner_table, voffset_t field,
      std::function<void(const std::string&)> func) const {
    if (!valid_ || !owner_table) return false;

    size_t owner_offset;
    bounded::TableView owner;
    bool present;
    if (!buffer_.OffsetOf(static_cast<const uint8_t*>(owner_table),
                          sizeof(soffset_t), owner_offset) ||
        !buffer_.GetTableAt(owner_offset, owner) ||
        !owner.HasField(field, present)) {
      return false;
    }
    if (!present) return true;

    bounded::OffsetVectorView<bounded::StringView> strings;
    if (!owner.GetStringVector(field, strings)) return false;
    for (size_t i = 0; i < strings.size(); ++i) {
      bounded::StringView view;
      const char* data;
      size_t length;
      if (!strings.Get(i, view) || !view.GetSpan(data, length)) return false;
      func(std::string(data, length));
    }
    return true;
  }

  bool GetFieldType(const reflection::Field* field,
                    const reflection::Type*& type) const {
    type = nullptr;
    if (!valid_ || !field) return false;

    size_t field_offset;
    size_t type_offset;
    bounded::TableView field_view;
    bounded::TableView type_view;
    const uint8_t* address;
    if (!buffer_.OffsetOf(reinterpret_cast<const uint8_t*>(field),
                          sizeof(soffset_t), field_offset) ||
        !buffer_.GetTableAt(field_offset, field_view) ||
        !field_view.GetTable(reflection::Field::VT_TYPE, type_view) ||
        !type_view.GetTableOffset(type_offset) ||
        !buffer_.GetSpan(type_offset, sizeof(soffset_t), address)) {
      return false;
    }
    type = reinterpret_cast<const reflection::Type*>(address);
    return true;
  }

  bool GetFieldTypeMetadata(const reflection::Field* field,
                            voffset_t& field_offset, bool& field_offset64,
                            reflection::BaseType& base_type,
                            reflection::BaseType& element_type,
                            int32_t& index) const {
    field_offset = 0;
    field_offset64 = false;
    base_type = reflection::None;
    element_type = reflection::None;
    index = -1;
    const reflection::Type* type = nullptr;
    uint16_t raw_field_offset = 0;
    uint8_t raw_field_offset64 = 0;
    uint8_t raw_base_type = 0;
    uint8_t raw_element_type = 0;
    if (!GetScalarField(field, reflection::Field::VT_OFFSET, uint16_t{0},
                        raw_field_offset) ||
        !GetScalarField(field, reflection::Field::VT_OFFSET64, uint8_t{0},
                        raw_field_offset64) ||
        !GetFieldType(field, type) ||
        !GetScalarField(type, reflection::Type::VT_BASE_TYPE, uint8_t{0},
                        raw_base_type) ||
        !GetScalarField(type, reflection::Type::VT_ELEMENT, uint8_t{0},
                        raw_element_type) ||
        !GetScalarField(type, reflection::Type::VT_INDEX, int32_t{-1}, index) ||
        raw_base_type >= static_cast<uint8_t>(reflection::MaxBaseType) ||
        raw_element_type >= static_cast<uint8_t>(reflection::MaxBaseType) ||
        index < -1) {
      return false;
    }
    field_offset = raw_field_offset;
    field_offset64 = raw_field_offset64 != 0;
    base_type = static_cast<reflection::BaseType>(raw_base_type);
    element_type = static_cast<reflection::BaseType>(raw_element_type);
    return true;
  }

  bool GetEnumUnderlyingType(const reflection::Enum* enum_def,
                             const reflection::Type*& type) const {
    type = nullptr;
    if (!valid_ || !enum_def) return false;

    size_t enum_offset;
    size_t type_offset;
    bounded::TableView enum_view;
    bounded::TableView type_view;
    const uint8_t* address;
    if (!buffer_.OffsetOf(reinterpret_cast<const uint8_t*>(enum_def),
                          sizeof(soffset_t), enum_offset) ||
        !buffer_.GetTableAt(enum_offset, enum_view) ||
        !enum_view.GetTable(reflection::Enum::VT_UNDERLYING_TYPE, type_view) ||
        !type_view.GetTableOffset(type_offset) ||
        !buffer_.GetSpan(type_offset, sizeof(soffset_t), address)) {
      return false;
    }
    type = reinterpret_cast<const reflection::Type*>(address);
    return true;
  }

  bool GetStringField(const void* owner_table, voffset_t field,
                      std::string& value) const {
    if (!valid_ || !owner_table) return false;

    size_t owner_offset;
    bounded::TableView owner;
    bounded::StringView string;
    const char* data;
    size_t length;
    if (!buffer_.OffsetOf(static_cast<const uint8_t*>(owner_table),
                          sizeof(soffset_t), owner_offset) ||
        !buffer_.GetTableAt(owner_offset, owner) ||
        !owner.GetString(field, string) || !string.GetSpan(data, length)) {
      return false;
    }
    std::string candidate(data, length);
    value.swap(candidate);
    return true;
  }

  template <typename T>
  bool GetScalarField(const void* owner_table, voffset_t field, T default_value,
                      T& value) const {
    if (!valid_ || !owner_table) return false;

    size_t owner_offset;
    bounded::TableView owner;
    T candidate;
    if (!buffer_.OffsetOf(static_cast<const uint8_t*>(owner_table),
                          sizeof(soffset_t), owner_offset) ||
        !buffer_.GetTableAt(owner_offset, owner) ||
        !owner.GetScalar(field, default_value, candidate)) {
      return false;
    }
    value = candidate;
    return true;
  }

  bool GetTableVectorSize(const void* owner_table, voffset_t field,
                          size_t& size) const {
    if (!valid_ || !owner_table) return false;

    size_t owner_offset;
    bounded::TableView owner;
    bounded::OffsetVectorView<bounded::TableView> vector;
    if (!buffer_.OffsetOf(static_cast<const uint8_t*>(owner_table),
                          sizeof(soffset_t), owner_offset) ||
        !buffer_.GetTableAt(owner_offset, owner) ||
        !owner.GetTableVector(field, vector)) {
      return false;
    }
    size = vector.size();
    return true;
  }

  bool GetObjectFieldByIndex(const reflection::Object* object, size_t index,
                             const reflection::Field*& field) const {
    field = nullptr;
    if (!valid_ || !object) return false;

    size_t object_offset;
    bounded::TableView object_view;
    bounded::OffsetVectorView<bounded::TableView> fields;
    const uint8_t* address;
    if (!buffer_.OffsetOf(reinterpret_cast<const uint8_t*>(object),
                          sizeof(soffset_t), object_offset) ||
        !buffer_.GetTableAt(object_offset, object_view) ||
        !object_view.GetTableVector(reflection::Object::VT_FIELDS, fields) ||
        !GetTableAddress(fields, index, address)) {
      return false;
    }
    field = reinterpret_cast<const reflection::Field*>(address);
    return true;
  }

 private:
  bool FindNamedTable(
      const bounded::OffsetVectorView<bounded::TableView>& entries,
      voffset_t name_field, const std::string& name,
      bounded::TableView& result) const {
    result = bounded::TableView();
    const size_t terminator = name.find('\0');
    const size_t query_length =
        terminator == std::string::npos ? name.size() : terminator;
    size_t first = 0;
    size_t last = entries.size();
    while (first < last) {
      const size_t middle = first + (last - first) / 2;
      bounded::TableView candidate;
      bounded::StringView candidate_name;
      const char* candidate_data = nullptr;
      size_t candidate_length = 0;
      if (!entries.Get(middle, candidate) ||
          !candidate.GetString(name_field, candidate_name) ||
          !candidate_name.GetSpan(candidate_data, candidate_length)) {
        return false;
      }
      const int comparison =
          name.compare(0, query_length, candidate_data, candidate_length);
      if (comparison < 0) {
        last = middle;
      } else if (comparison > 0) {
        first = middle + 1;
      } else {
        result = candidate;
        return true;
      }
    }
    return true;
  }

  bool GetTableAddress(
      const bounded::OffsetVectorView<bounded::TableView>& entries,
      size_t index, const uint8_t*& address) const {
    size_t offset;
    return valid_ && index < entries.size() &&
           entries.GetTargetOffset(index, offset) &&
           buffer_.GetSpan(offset, sizeof(soffset_t), address);
  }

  template <typename GeneratedTable>
  bool ForAllTables(
      const bounded::OffsetVectorView<bounded::TableView>& entries,
      std::function<void(const GeneratedTable*)> func) const {
    if (!valid_) return false;
    for (size_t i = 0; i < entries.size(); ++i) {
      const uint8_t* address;
      if (!GetTableAddress(entries, i, address)) return false;
      func(reinterpret_cast<const GeneratedTable*>(address));
    }
    return true;
  }

  bool ValidateTypeIndex(const bounded::TableView& type) const {
    uint8_t base_type_value;
    uint8_t element_type_value;
    int32_t index;
    if (!type.GetScalar(reflection::Type::VT_BASE_TYPE, uint8_t{0},
                        base_type_value) ||
        !type.GetScalar(reflection::Type::VT_ELEMENT, uint8_t{0},
                        element_type_value) ||
        !type.GetScalar(reflection::Type::VT_INDEX, int32_t{-1}, index) ||
        index < -1) {
      return false;
    }
    if (base_type_value >= static_cast<uint8_t>(reflection::MaxBaseType) ||
        element_type_value >= static_cast<uint8_t>(reflection::MaxBaseType)) {
      return false;
    }
    const reflection::BaseType base_type =
        static_cast<reflection::BaseType>(base_type_value);
    const reflection::BaseType element_type =
        static_cast<reflection::BaseType>(element_type_value);
    const bool object_reference =
        base_type == reflection::Obj ||
        (base_type == reflection::Vector && element_type == reflection::Obj);
    const bool index_required = object_reference ||
                                base_type == reflection::Union ||
                                base_type == reflection::UType ||
                                (base_type == reflection::Vector &&
                                 (element_type == reflection::Union ||
                                  element_type == reflection::UType));
    if (index_required && index < 0) return false;
    if (index >= 0) {
      const size_t reference_count =
          object_reference ? objects_.size() : enums_.size();
      if (static_cast<size_t>(index) >= reference_count) return false;
    }
    return true;
  }

  bool ValidateTypeIndices() const {
    for (size_t i = 0; i < objects_.size(); ++i) {
      bounded::TableView object;
      bounded::OffsetVectorView<bounded::TableView> fields;
      if (!objects_.Get(i, object) ||
          !object.GetTableVector(reflection::Object::VT_FIELDS, fields)) {
        return false;
      }
      for (size_t j = 0; j < fields.size(); ++j) {
        bounded::TableView field;
        bounded::TableView type;
        if (!fields.Get(j, field) ||
            !field.GetTable(reflection::Field::VT_TYPE, type) ||
            !ValidateTypeIndex(type)) {
          return false;
        }
      }
    }

    // Union values carry another Type reference to their object/table
    // alternatives. Validate those indices before consumers follow them.
    for (size_t i = 0; i < enums_.size(); ++i) {
      bounded::TableView enum_def;
      bounded::OffsetVectorView<bounded::TableView> values;
      if (!enums_.Get(i, enum_def) ||
          !enum_def.GetTableVector(reflection::Enum::VT_VALUES, values)) {
        return false;
      }
      for (size_t j = 0; j < values.size(); ++j) {
        bounded::TableView value;
        bool has_union_type;
        if (!values.Get(j, value) ||
            !value.HasField(reflection::EnumVal::VT_UNION_TYPE,
                            has_union_type)) {
          return false;
        }
        if (has_union_type) {
          bounded::TableView union_type;
          if (!value.GetTable(reflection::EnumVal::VT_UNION_TYPE, union_type) ||
              !ValidateTypeIndex(union_type)) {
            return false;
          }
        }
      }
    }
    return true;
  }

  bool ValidateRootObjectMembership() const {
    const reflection::Object* root_table = nullptr;
    if (!GetRootTable(root_table)) return false;
    if (!root_table) return true;

    size_t root_offset;
    if (!buffer_.OffsetOf(reinterpret_cast<const uint8_t*>(root_table),
                          sizeof(soffset_t), root_offset)) {
      return false;
    }
    for (size_t i = 0; i < objects_.size(); ++i) {
      size_t object_offset;
      if (!objects_.GetTargetOffset(i, object_offset)) return false;
      if (root_offset == object_offset) return true;
    }
    return false;
  }

  bounded::BufferView buffer_;
  bounded::TableView root_;
  const reflection::Schema* schema_;
  bounded::OffsetVectorView<bounded::TableView> objects_;
  bounded::OffsetVectorView<bounded::TableView> enums_;
  bool valid_;
};

}  // namespace flatbuffers

#endif  // FLATBUFFERS_SRC_BFBS_VIEW_H_
