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

#ifndef FLATBUFFERS_BFBS_GEN_H_
#define FLATBUFFERS_BFBS_GEN_H_

#include <cstdint>
#include <limits>

#include "bfbs_view.h"
#include "flatbuffers/code_generator.h"
#include "flatbuffers/reflection_generated.h"

namespace flatbuffers {

namespace {

static bool IsStructOrTable(const reflection::BaseType base_type) {
  return base_type == reflection::Obj;
}

static bool IsFloatingPoint(const reflection::BaseType base_type) {
  return base_type == reflection::Float || base_type == reflection::Double;
}

static bool IsBool(const reflection::BaseType base_type) {
  return base_type == reflection::Bool;
}

static bool IsSingleByte(const reflection::BaseType base_type) {
  return base_type >= reflection::UType && base_type <= reflection::UByte;
}

static bool IsVector(const reflection::BaseType base_type) {
  return base_type == reflection::Vector;
}

}  // namespace

// A concrete base Flatbuffer Generator that specific language generators can
// derive from.
class BaseBfbsGenerator : public CodeGenerator {
 public:
  virtual ~BaseBfbsGenerator() {}
  BaseBfbsGenerator() : schema_view_(), schema_access_valid_(true) {}

  virtual Status GenerateFromBfbsView(const BfbsView& schema_view,
                                      const CodeGenOptions& options) = 0;

  virtual uint64_t SupportedAdvancedFeatures() const = 0;

  // Override of the Generator::GenerateCode method that does the initial
  // deserialization and verification steps.
  Status GenerateCode(const uint8_t* buffer, int64_t length,
                      const CodeGenOptions& options) FLATBUFFERS_OVERRIDE {
    if (!buffer || length < static_cast<int64_t>(FLATBUFFERS_MIN_BUFFER_SIZE) ||
        static_cast<uint64_t>(length) >
            static_cast<uint64_t>((std::numeric_limits<size_t>::max)())) {
      return FAILED_VERIFICATION;
    }
    BfbsView schema_view;
    if (!BfbsView::Create(buffer, static_cast<size_t>(length), schema_view)) {
      return FAILED_VERIFICATION;
    }
    uint64_t advance_features = 0;
    if (!schema_view.GetAdvancedFeatures(advance_features) ||
        advance_features > SupportedAdvancedFeatures()) {
      return FAILED_VERIFICATION;
    }

    schema_view_ = schema_view;
    schema_access_valid_ = true;
    Status status = GenerateFromBfbsView(schema_view_, options);
    if (!schema_access_valid_) status = FAILED_VERIFICATION;
    schema_view_ = BfbsView();
    schema_access_valid_ = true;
    return status;
  }

 protected:
  reflection::BaseType GetSchemaTypeBaseType(const reflection::Type* type,
                                             bool use_element = false) const {
    int8_t value = 0;
    const voffset_t field = use_element ? reflection::Type::VT_ELEMENT
                                        : reflection::Type::VT_BASE_TYPE;
    if (!GetSchemaScalarField(type, field, int8_t{0}, value) || value < 0 ||
        value >= static_cast<int8_t>(reflection::MaxBaseType)) {
      schema_access_valid_ = false;
      return reflection::None;
    }
    return static_cast<reflection::BaseType>(value);
  }

  int32_t GetSchemaTypeIndex(const reflection::Type* type) const {
    int32_t index = -1;
    if (!GetSchemaScalarField(type, reflection::Type::VT_INDEX, int32_t{-1},
                              index) ||
        index < -1) {
      schema_access_valid_ = false;
      return -1;
    }
    return index;
  }

  reflection::BaseType GetSchemaEnumUnderlyingType(
      const reflection::Enum* enum_def) const {
    const reflection::Type* underlying_type = nullptr;
    if (!schema_view_.GetEnumUnderlyingType(enum_def, underlying_type)) {
      schema_access_valid_ = false;
      return reflection::None;
    }
    return GetSchemaTypeBaseType(underlying_type);
  }

  uint32_t GetSchemaTypeElementSize(const reflection::Type* type) const {
    uint32_t element_size = 0;
    if (!GetSchemaScalarField(type, reflection::Type::VT_ELEMENT_SIZE,
                              uint32_t{0}, element_size)) {
      schema_access_valid_ = false;
      return 0;
    }
    return element_size;
  }

  // GetObject returns the underlying object struct of the given type
  // if element_type is true and GetObject is a list of objects then
  // GetObject will correctly return the object struct of the vector's elements
  const reflection::Object* GetObject(const reflection::Type* type,
                                      bool element_type = false) const {
    const reflection::BaseType selected_type =
        GetSchemaTypeBaseType(type, element_type);
    const int32_t index = GetSchemaTypeIndex(type);
    if (index >= 0 && IsStructOrTable(selected_type)) {
      return GetObjectByIndex(index);
    }
    return nullptr;
  }

  // GetEnum returns the underlying enum struct of the given type
  // if element_type is true and GetEnum is a list of enums then
  // GetEnum will correctly return the enum struct of the vector's elements
  const reflection::Enum* GetEnum(const reflection::Type* type,
                                  bool element_type = false) const {
    const reflection::BaseType selected_type =
        GetSchemaTypeBaseType(type, element_type);
    const int32_t index = GetSchemaTypeIndex(type);
    // TODO(derekbailey): it would be better to have an explicit list of
    // allowed base types, instead of negating object types.
    if (index >= 0 && !IsStructOrTable(selected_type)) {
      return GetEnumByIndex(index);
    }
    return nullptr;
  }

  // Used to get a object that is reference by index. (e.g.
  // reflection::Type::index). Returns nullptr if no object is available.
  const reflection::Object* GetObjectByIndex(int32_t index) const {
    const reflection::Object* object = nullptr;
    if (!schema_view_.valid() || !schema_view_.GetObjectByIndex(index, object))
      return nullptr;
    return object;
  }

  // Used to get a enum that is reference by index. (e.g.
  // reflection::Type::index). Returns nullptr if no enum is available.
  const reflection::Enum* GetEnumByIndex(int32_t index) const {
    const reflection::Enum* enum_def = nullptr;
    if (!schema_view_.valid() || !schema_view_.GetEnumByIndex(index, enum_def))
      return nullptr;
    return enum_def;
  }

  bool GetSchemaRootTable(const reflection::Object*& object) const {
    if (!schema_view_.valid() || !schema_view_.GetRootTable(object)) {
      schema_access_valid_ = false;
      object = nullptr;
      return false;
    }
    return true;
  }

  void ForAllFields(const reflection::Object* object, bool reverse,
                    std::function<void(const reflection::Field*)> func) const {
    if (!schema_view_.ForAllFields(object, reverse, func)) {
      schema_access_valid_ = false;
    }
  }

  void ForAllSchemaDocumentation(
      const flatbuffers::Vector<flatbuffers::Offset<flatbuffers::String>>*
          documentation,
      std::function<void(const std::string&)> func) const {
    if (!schema_view_.ForAllDocumentation(documentation, func)) {
      schema_access_valid_ = false;
    }
  }

  void ForAllSchemaDocumentationField(
      const void* owner_table, voffset_t field,
      std::function<void(const std::string&)> func) const {
    if (!schema_view_.ForAllDocumentationField(owner_table, field, func)) {
      schema_access_valid_ = false;
    }
  }

  const reflection::Type* GetSchemaFieldType(
      const reflection::Field* field) const {
    const reflection::Type* type = nullptr;
    if (!schema_view_.GetFieldType(field, type)) {
      schema_access_valid_ = false;
      return nullptr;
    }
    return type;
  }

  bool GetSchemaStringField(const void* owner_table, voffset_t field,
                            std::string& value) const {
    if (!schema_view_.GetStringField(owner_table, field, value)) {
      schema_access_valid_ = false;
      return false;
    }
    return true;
  }

  std::string ReadSchemaStringField(const void* owner_table,
                                    voffset_t field) const {
    std::string value;
    GetSchemaStringField(owner_table, field, value);
    return value;
  }

  std::string ReadSchemaFieldName(const reflection::Field* field) const {
    return ReadSchemaStringField(field, reflection::Field::VT_NAME);
  }

  std::string ReadSchemaObjectName(const reflection::Object* object) const {
    return ReadSchemaStringField(object, reflection::Object::VT_NAME);
  }

  std::string ReadSchemaEnumName(const reflection::Enum* enum_def) const {
    return ReadSchemaStringField(enum_def, reflection::Enum::VT_NAME);
  }

  bool IsSchemaObjectStruct(const reflection::Object* object) const {
    uint8_t is_struct = 0;
    if (!GetSchemaScalarField(object, reflection::Object::VT_IS_STRUCT,
                              uint8_t{0}, is_struct)) {
      schema_access_valid_ = false;
      return false;
    }
    return is_struct != 0;
  }

  size_t GetSchemaObjectFieldCount(const reflection::Object* object) const {
    size_t count = 0;
    if (!schema_view_.GetTableVectorSize(object, reflection::Object::VT_FIELDS,
                                         count)) {
      schema_access_valid_ = false;
      return 0;
    }
    return count;
  }

  template <typename T>
  bool GetSchemaScalarField(const void* owner_table, voffset_t field,
                            T default_value, T& value) const {
    if (!schema_view_.GetScalarField(owner_table, field, default_value,
                                     value)) {
      schema_access_valid_ = false;
      return false;
    }
    return true;
  }

  void ForAllSchemaEnumValues(
      const reflection::Enum* enum_def,
      std::function<void(const reflection::EnumVal*)> func) const {
    if (!schema_view_.ForAllEnumValues(enum_def, func)) {
      schema_access_valid_ = false;
    }
  }

  template <typename T>
  T ReadSchemaScalarField(const void* owner_table, voffset_t field,
                          T default_value) const {
    T value = default_value;
    GetSchemaScalarField(owner_table, field, default_value, value);
    return value;
  }

  bool IsTable(const reflection::Type* type, bool use_element = false) const {
    return !IsStruct(type, use_element);
  }

  bool IsStruct(const reflection::Type* type, bool use_element = false) const {
    const reflection::BaseType selected_type =
        GetSchemaTypeBaseType(type, use_element);
    const int32_t index = GetSchemaTypeIndex(type);
    if (!IsStructOrTable(selected_type) || index < 0) return false;
    const reflection::Object* object = GetObjectByIndex(index);
    uint8_t is_struct_value = 0;
    if (!object ||
        !GetSchemaScalarField(object, reflection::Object::VT_IS_STRUCT,
                              uint8_t{0}, is_struct_value)) {
      schema_access_valid_ = false;
      return false;
    }
    return is_struct_value != 0;
  }

  bool ForAllSchemaEnums(
      std::function<void(const reflection::Enum*)> func) const {
    return schema_view_.ForAllEnums(func);
  }

  bool ForAllSchemaObjects(
      std::function<void(const reflection::Object*)> func) const {
    return schema_view_.ForAllObjects(func);
  }

  BfbsView schema_view_;
  mutable bool schema_access_valid_;
};

}  // namespace flatbuffers

#endif  // FLATBUFFERS_BFBS_GEN_H_
