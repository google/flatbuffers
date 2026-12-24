/*
 * Copyright 2015 Google Inc. All rights reserved.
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

#include "flatbuffers/reflection.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

#include "flatbuffers/util.h"

// Helper functionality for reflection.

namespace flatbuffers {

namespace {

constexpr uoffset_t kMaxReflectionDepth = 64;

inline bool CheckedAdd(size_t a, size_t b, size_t* out) {
  if (b > (std::numeric_limits<size_t>::max)() - a) return false;
  *out = a + b;
  return true;
}

inline bool CheckedMul(size_t a, size_t b, size_t* out) {
  if (a != 0 && b > (std::numeric_limits<size_t>::max)() / a) return false;
  *out = a * b;
  return true;
}

inline bool IsValidAlignment(int32_t align) {
  return align > 0 && (static_cast<uint32_t>(align) &
                       (static_cast<uint32_t>(align) - 1)) == 0;
}

inline bool IsValidVTableSlot(voffset_t slot) {
  return slot >= 4 && (slot & 1) == 0;
}

template <typename T>
inline bool ReadScalarFromSpan(flatbuffers::span<const uint8_t> buf,
                               size_t offset, T* out) {
  size_t end = 0;
  if (!CheckedAdd(offset, sizeof(T), &end) || end > buf.size()) return false;
  *out = ReadScalar<T>(&buf[offset]);
  return true;
}

template <typename T>
inline bool WriteScalarToSpan(flatbuffers::span<uint8_t> buf, size_t offset,
                              T val) {
  size_t end = 0;
  if (!CheckedAdd(offset, sizeof(T), &end) || end > buf.size()) return false;
  WriteScalar(&buf[offset], val);
  return true;
}

inline bool PointerOffsetInSpan(const void* ptr,
                                flatbuffers::span<const uint8_t> buf,
                                size_t* offset_out) {
  if (!ptr || buf.empty()) return false;
  const auto* base = buf.data();
  const auto* target = reinterpret_cast<const uint8_t*>(ptr);
  const auto* last = &buf[buf.size() - 1];
  std::less<const uint8_t*> less;
  if (less(target, base) || less(last, target)) return false;
  *offset_out = static_cast<size_t>(target - base);
  return true;
}

inline bool PointerOffsetInVector(const void* ptr,
                                  const std::vector<uint8_t>& buf,
                                  size_t* offset_out) {
  if (buf.empty()) return false;
  return PointerOffsetInSpan(
      ptr, flatbuffers::span<const uint8_t>(buf.data(), buf.size()),
      offset_out);
}

inline const uint8_t* FollowRelativeOffset(const uint8_t* data) {
  if (!data) return nullptr;
  const uoffset_t offset = ReadScalar<uoffset_t>(data);
  if (offset == 0) return nullptr;
  const size_t step = static_cast<size_t>(offset);
  if (step >= static_cast<size_t>(FLATBUFFERS_MAX_BUFFER_SIZE)) return nullptr;
  const flatbuffers::span<const uint8_t> view(data, step + 1);
  return &view[step];
}

// Convert floating-point values to int64_t without undefined behavior on NaN,
// infinities, or out-of-range magnitudes.
inline int64_t SafeFloatToInt64(double val) {
  if (std::isnan(val)) return 0;
  // -2^63 is exact in IEEE-754 double; +2^63 is exact and strictly above
  // INT64_MAX (2^63 - 1).
  constexpr double kMinInt64AsDouble = -9223372036854775808.0;
  constexpr double kMaxInt64ExclusiveAsDouble = 9223372036854775808.0;
  if (val < kMinInt64AsDouble) return (std::numeric_limits<int64_t>::min)();
  if (val >= kMaxInt64ExclusiveAsDouble) {
    return (std::numeric_limits<int64_t>::max)();
  }
  return static_cast<int64_t>(val);
}

inline const reflection::Object* GetSchemaObject(
    const reflection::Schema& schema, int32_t index) {
  auto* objects = schema.objects();
  if (!objects || index < 0 ||
      static_cast<uoffset_t>(index) >= objects->size()) {
    return nullptr;
  }
  return objects->Get(static_cast<uoffset_t>(index));
}

inline const reflection::Enum* GetSchemaEnum(const reflection::Schema& schema,
                                             int32_t index) {
  auto* enums = schema.enums();
  if (!enums || index < 0 || static_cast<uoffset_t>(index) >= enums->size()) {
    return nullptr;
  }
  return enums->Get(static_cast<uoffset_t>(index));
}

inline const reflection::Field* FindUnionTypeField(
    const reflection::Object& parent, const reflection::Field& union_field) {
  auto* fields = parent.fields();
  if (!fields || !union_field.name()) return nullptr;
  const std::string type_field_name =
      union_field.name()->str() + UnionTypeFieldSuffix();
  return fields->LookupByKey(type_field_name.c_str());
}

inline const reflection::Type* ResolveUnionMemberType(
    const reflection::Schema& schema, const reflection::Field& union_field,
    uint8_t utype) {
  if (!utype || !union_field.type()) return nullptr;
  auto* fb_enum = GetSchemaEnum(schema, union_field.type()->index());
  if (!fb_enum || !fb_enum->values()) return nullptr;
  auto* enum_val = fb_enum->values()->LookupByKey(utype);
  if (!enum_val) return nullptr;
  return enum_val->union_type();
}

static void CopyInline(FlatBufferBuilder& fbb,
                       const reflection::Field& fielddef, const Table& table,
                       size_t align, size_t size) {
  fbb.Align(align);
  fbb.PushBytes(table.GetStruct<const uint8_t*>(fielddef.offset()), size);
  fbb.TrackField(fielddef.offset(), fbb.GetSize());
}

static bool VerifyStruct(flatbuffers::Verifier& v,
                         const flatbuffers::Table& parent_table,
                         voffset_t field_offset, const reflection::Object& obj,
                         bool required) {
  if (!IsValidVTableSlot(field_offset) || !obj.is_struct() ||
      obj.bytesize() <= 0 || !IsValidAlignment(obj.minalign())) {
    return false;
  }
  auto offset = parent_table.GetOptionalFieldOffset(field_offset);
  if (required && !offset) {
    return false;
  }

  return !offset ||
         v.VerifyFieldStruct(reinterpret_cast<const uint8_t*>(&parent_table),
                             offset, static_cast<size_t>(obj.bytesize()),
                             static_cast<size_t>(obj.minalign()));
}

static bool VerifyVectorOfStructs(flatbuffers::Verifier& v,
                                  const flatbuffers::Table& parent_table,
                                  voffset_t field_offset,
                                  const reflection::Object& obj, bool required,
                                  bool offset64) {
  if (!IsValidVTableSlot(field_offset) || !obj.is_struct() ||
      obj.bytesize() <= 0 || !IsValidAlignment(obj.minalign())) {
    return false;
  }
  const bool offset_ok = offset64 ? parent_table.VerifyOffset64(v, field_offset)
                                  : parent_table.VerifyOffset(v, field_offset);
  if (!offset_ok) return false;
  auto p = offset64 ? parent_table.GetPointer64<const uint8_t*>(field_offset)
                    : parent_table.GetPointer<const uint8_t*>(field_offset);
  if (required && !p) {
    return false;
  }

  return !p || v.VerifyVectorOrString(p, static_cast<size_t>(obj.bytesize()));
}

// Forward declare to resolve cyclic deps between VerifyObject and VerifyVector.
static bool VerifyObject(flatbuffers::Verifier& v,
                         flatbuffers::span<const uint8_t> buf_span,
                         const reflection::Schema& schema,
                         const reflection::Object& obj,
                         const flatbuffers::Table* table, bool required);

static bool VerifyUnion(flatbuffers::Verifier& v,
                        flatbuffers::span<const uint8_t> buf_span,
                        const reflection::Schema& schema, uint8_t utype,
                        const uint8_t* elem,
                        const reflection::Field& union_field) {
  if (!utype) return true;  // Not present.
  if (!elem) return false;  // Non-NONE union discriminant requires a value.
  auto* elem_type = ResolveUnionMemberType(schema, union_field, utype);
  if (!elem_type) return false;
  switch (elem_type->base_type()) {
    case reflection::Obj: {
      auto* elem_obj = GetSchemaObject(schema, elem_type->index());
      if (!elem_obj) return false;
      if (elem_obj->is_struct()) {
        if (elem_obj->bytesize() <= 0 ||
            !IsValidAlignment(elem_obj->minalign())) {
          return false;
        }
        return v.VerifyFieldStruct(elem, 0,
                                   static_cast<size_t>(elem_obj->bytesize()),
                                   static_cast<size_t>(elem_obj->minalign()));
      } else {
        return VerifyObject(v, buf_span, schema, *elem_obj,
                            reinterpret_cast<const flatbuffers::Table*>(elem),
                            true);
      }
    }
    case reflection::String:
      return v.VerifyString(reinterpret_cast<const flatbuffers::String*>(elem));
    default:
      return false;
  }
}

static bool VerifyVector64(flatbuffers::Verifier& v,
                           const reflection::Schema& schema,
                           const flatbuffers::Table& table,
                           const reflection::Field& vec_field) {
  if (!vec_field.type() ||
      vec_field.type()->base_type() != reflection::Vector64 ||
      !IsValidVTableSlot(vec_field.offset())) {
    return false;
  }
  if (vec_field.required() && !table.CheckField(vec_field.offset())) {
    return false;
  }
  if (!table.VerifyOffset64(v, vec_field.offset())) return false;
  const uint8_t* p = table.GetPointer64<const uint8_t*>(vec_field.offset());
  if (!p) return !vec_field.required();

  const reflection::BaseType elem_type = vec_field.type()->element();
  switch (elem_type) {
    case reflection::UType:
    case reflection::Bool:
    case reflection::Byte:
    case reflection::UByte:
    case reflection::Short:
    case reflection::UShort:
    case reflection::Int:
    case reflection::UInt:
    case reflection::Long:
    case reflection::ULong:
    case reflection::Float:
    case reflection::Double: {
      const size_t elem_size = GetTypeSize(elem_type);
      if (elem_size == 0) return false;
      return v.VerifyVectorOrString<uoffset64_t>(p, elem_size);
    }
    case reflection::Obj: {
      auto* obj = GetSchemaObject(schema, vec_field.type()->index());
      if (!obj || !obj->is_struct() || obj->bytesize() <= 0 ||
          !IsValidAlignment(obj->minalign())) {
        return false;
      }
      return v.VerifyVectorOrString<uoffset64_t>(
          p, static_cast<size_t>(obj->bytesize()));
    }
    default:
      return false;
  }
}

static bool VerifyOffsetVectorHeader(flatbuffers::Verifier& v,
                                     flatbuffers::span<const uint8_t> buf_span,
                                     const uint8_t* raw_vec, uoffset_t* count,
                                     size_t* data_off) {
  if (!v.VerifyVectorOrString(raw_vec, sizeof(uoffset_t))) return false;
  size_t vec_off = 0;
  if (!PointerOffsetInSpan(raw_vec, buf_span, &vec_off) ||
      !ReadScalarFromSpan<uoffset_t>(buf_span, vec_off, count) ||
      !CheckedAdd(vec_off, sizeof(uoffset_t), data_off)) {
    return false;
  }
  return true;
}

static bool VerifyVectorElemTarget(flatbuffers::Verifier& v,
                                   flatbuffers::span<const uint8_t> buf_span,
                                   size_t data_off, uoffset_t index,
                                   size_t* target_off) {
  size_t elem_bytes = 0;
  size_t elem_off = 0;
  if (!CheckedMul(index, sizeof(uoffset_t), &elem_bytes) ||
      !CheckedAdd(data_off, elem_bytes, &elem_off)) {
    return false;
  }
  const size_t rel = v.VerifyOffset<uoffset_t>(elem_off);
  if (!rel) return false;
  return CheckedAdd(elem_off, rel, target_off) && *target_off < buf_span.size();
}

static bool VerifyVector(flatbuffers::Verifier& v,
                         flatbuffers::span<const uint8_t> buf_span,
                         const reflection::Schema& schema,
                         const reflection::Object& parent_obj,
                         const flatbuffers::Table& table,
                         const reflection::Field& vec_field) {
  if (!vec_field.type() ||
      vec_field.type()->base_type() != reflection::Vector ||
      !IsValidVTableSlot(vec_field.offset())) {
    return false;
  }
  if (vec_field.required() && !table.CheckField(vec_field.offset())) {
    return false;
  }
  const bool offset64 = vec_field.offset64();
  const bool offset_ok = offset64 ? table.VerifyOffset64(v, vec_field.offset())
                                  : table.VerifyOffset(v, vec_field.offset());
  if (!offset_ok) return false;

  const uint8_t* raw_vec =
      offset64 ? table.GetPointer64<const uint8_t*>(vec_field.offset())
               : table.GetPointer<const uint8_t*>(vec_field.offset());

  switch (vec_field.type()->element()) {
    case reflection::UType:
    case reflection::Bool:
    case reflection::Byte:
    case reflection::UByte:
      return !raw_vec || v.VerifyVectorOrString(raw_vec, sizeof(uint8_t));
    case reflection::Short:
    case reflection::UShort:
      return !raw_vec || v.VerifyVectorOrString(raw_vec, sizeof(int16_t));
    case reflection::Int:
    case reflection::UInt:
      return !raw_vec || v.VerifyVectorOrString(raw_vec, sizeof(int32_t));
    case reflection::Long:
    case reflection::ULong:
      return !raw_vec || v.VerifyVectorOrString(raw_vec, sizeof(int64_t));
    case reflection::Float:
      return !raw_vec || v.VerifyVectorOrString(raw_vec, sizeof(float));
    case reflection::Double:
      return !raw_vec || v.VerifyVectorOrString(raw_vec, sizeof(double));
    case reflection::String: {
      if (!raw_vec) return true;
      uoffset_t count = 0;
      size_t data_off = 0;
      if (!VerifyOffsetVectorHeader(v, buf_span, raw_vec, &count, &data_off)) {
        return false;
      }
      for (uoffset_t j = 0; j < count; j++) {
        size_t target_off = 0;
        if (!VerifyVectorElemTarget(v, buf_span, data_off, j, &target_off) ||
            !v.VerifyString(reinterpret_cast<const flatbuffers::String*>(
                &buf_span[target_off]))) {
          return false;
        }
      }
      return true;
    }
    case reflection::Obj: {
      auto* obj = GetSchemaObject(schema, vec_field.type()->index());
      if (!obj) return false;
      if (obj->is_struct()) {
        return VerifyVectorOfStructs(v, table, vec_field.offset(), *obj,
                                     vec_field.required(), offset64);
      }
      if (!raw_vec) return true;
      uoffset_t count = 0;
      size_t data_off = 0;
      if (!VerifyOffsetVectorHeader(v, buf_span, raw_vec, &count, &data_off)) {
        return false;
      }
      for (uoffset_t j = 0; j < count; j++) {
        size_t target_off = 0;
        if (!VerifyVectorElemTarget(v, buf_span, data_off, j, &target_off) ||
            !VerifyObject(v, buf_span, schema, *obj,
                          reinterpret_cast<const flatbuffers::Table*>(
                              &buf_span[target_off]),
                          true)) {
          return false;
        }
      }
      return true;
    }
    case reflection::Union: {
      auto* type_field = FindUnionTypeField(parent_obj, vec_field);
      if (!type_field || !type_field->type() ||
          type_field->type()->base_type() != reflection::Vector ||
          type_field->type()->element() != reflection::UType ||
          !IsValidVTableSlot(type_field->offset())) {
        return false;
      }
      const bool type_offset64 = type_field->offset64();
      const bool type_offset_ok =
          type_offset64 ? table.VerifyOffset64(v, type_field->offset())
                        : table.VerifyOffset(v, type_field->offset());
      if (!type_offset_ok) return false;
      auto* type_vec =
          type_offset64
              ? table.GetPointer64<const Vector<uint8_t>*>(type_field->offset())
              : table.GetPointer<const Vector<uint8_t>*>(type_field->offset());
      if (!v.VerifyVector(type_vec)) return false;
      if (!raw_vec || !type_vec) return !raw_vec && !type_vec;

      uoffset_t count = 0;
      size_t data_off = 0;
      if (!VerifyOffsetVectorHeader(v, buf_span, raw_vec, &count, &data_off) ||
          type_vec->size() != count) {
        return false;
      }
      for (uoffset_t j = 0; j < count; j++) {
        const uint8_t utype = type_vec->Get(j);
        if (!utype) continue;  // NONE element
        size_t target_off = 0;
        if (!VerifyVectorElemTarget(v, buf_span, data_off, j, &target_off) ||
            !VerifyUnion(v, buf_span, schema, utype, &buf_span[target_off],
                         vec_field)) {
          return false;
        }
      }
      return true;
    }
    case reflection::Vector:
    case reflection::None:
    default:
      return false;
  }
}

static bool VerifyObject(flatbuffers::Verifier& v,
                         flatbuffers::span<const uint8_t> buf_span,
                         const reflection::Schema& schema,
                         const reflection::Object& obj,
                         const flatbuffers::Table* table, bool required) {
  if (!table) return !required;
  if (obj.is_struct() || !obj.fields()) return false;
  if (!table->VerifyTableStart(v)) return false;
  for (uoffset_t i = 0; i < obj.fields()->size(); i++) {
    auto* field_def = obj.fields()->Get(i);
    if (!field_def || !field_def->type()) return false;
    if (!IsValidVTableSlot(field_def->offset())) {
      return false;
    }
    switch (field_def->type()->base_type()) {
      case reflection::None:
        return false;
      case reflection::UType:
        if (!table->VerifyField<uint8_t>(v, field_def->offset(),
                                         sizeof(uint8_t)))
          return false;
        break;
      case reflection::Bool:
      case reflection::Byte:
      case reflection::UByte:
        if (!table->VerifyField<int8_t>(v, field_def->offset(), sizeof(int8_t)))
          return false;
        break;
      case reflection::Short:
      case reflection::UShort:
        if (!table->VerifyField<int16_t>(v, field_def->offset(),
                                         sizeof(int16_t)))
          return false;
        break;
      case reflection::Int:
      case reflection::UInt:
        if (!table->VerifyField<int32_t>(v, field_def->offset(),
                                         sizeof(int32_t)))
          return false;
        break;
      case reflection::Long:
      case reflection::ULong:
        if (!table->VerifyField<int64_t>(v, field_def->offset(),
                                         sizeof(int64_t)))
          return false;
        break;
      case reflection::Float:
        if (!table->VerifyField<float>(v, field_def->offset(), sizeof(float)))
          return false;
        break;
      case reflection::Double:
        if (!table->VerifyField<double>(v, field_def->offset(), sizeof(double)))
          return false;
        break;
      case reflection::String: {
        if (field_def->required() && !table->CheckField(field_def->offset())) {
          return false;
        }
        const bool offset64 = field_def->offset64();
        const bool offset_ok =
            offset64 ? table->VerifyOffset64(v, field_def->offset())
                     : table->VerifyOffset(v, field_def->offset());
        if (!offset_ok) return false;
        const String* str =
            offset64 ? table->GetPointer64<const String*>(field_def->offset())
                     : flatbuffers::GetFieldS(*table, *field_def);
        if (!v.VerifyString(str)) {
          return false;
        }
        break;
      }
      case reflection::Vector:
        if (!VerifyVector(v, buf_span, schema, obj, *table, *field_def)) {
          return false;
        }
        break;
      case reflection::Vector64:
        if (!VerifyVector64(v, schema, *table, *field_def)) return false;
        break;
      case reflection::Obj: {
        auto* child_obj = GetSchemaObject(schema, field_def->type()->index());
        if (!child_obj) return false;
        if (child_obj->is_struct()) {
          if (!VerifyStruct(v, *table, field_def->offset(), *child_obj,
                            field_def->required())) {
            return false;
          }
        } else {
          if (field_def->required() &&
              !table->CheckField(field_def->offset())) {
            return false;
          }
          if (!table->VerifyOffset(v, field_def->offset())) return false;
          if (!VerifyObject(v, buf_span, schema, *child_obj,
                            flatbuffers::GetFieldT(*table, *field_def),
                            field_def->required())) {
            return false;
          }
        }
        break;
      }
      case reflection::Union: {
        auto* type_field = FindUnionTypeField(obj, *field_def);
        if (!type_field || !type_field->type() ||
            type_field->type()->base_type() != reflection::UType ||
            !IsValidVTableSlot(type_field->offset())) {
          return false;
        }
        if (!table->VerifyField<uint8_t>(v, type_field->offset(),
                                         sizeof(uint8_t))) {
          return false;
        }
        if (!table->VerifyOffset(v, field_def->offset())) return false;
        auto utype = table->GetField<uint8_t>(type_field->offset(), 0);
        if (field_def->required() && !utype) return false;
        auto uval = reinterpret_cast<const uint8_t*>(
            flatbuffers::GetFieldT(*table, *field_def));
        if (!VerifyUnion(v, buf_span, schema, utype, uval, *field_def)) {
          return false;
        }
        break;
      }
      default:
        return false;
    }
  }

  if (!v.EndTable()) return false;

  return true;
}

}  // namespace

int64_t GetAnyValueI(reflection::BaseType type, const uint8_t* data) {
  if (!data) return 0;
  // clang-format off
  #define FLATBUFFERS_GET(T) static_cast<int64_t>(ReadScalar<T>(data))
  switch (type) {
    case reflection::UType:
    case reflection::Bool:
    case reflection::UByte:  return FLATBUFFERS_GET(uint8_t);
    case reflection::Byte:   return FLATBUFFERS_GET(int8_t);
    case reflection::Short:  return FLATBUFFERS_GET(int16_t);
    case reflection::UShort: return FLATBUFFERS_GET(uint16_t);
    case reflection::Int:    return FLATBUFFERS_GET(int32_t);
    case reflection::UInt:   return FLATBUFFERS_GET(uint32_t);
    case reflection::Long:   return FLATBUFFERS_GET(int64_t);
    case reflection::ULong:  return FLATBUFFERS_GET(uint64_t);
    case reflection::Float:
      return SafeFloatToInt64(static_cast<double>(ReadScalar<float>(data)));
    case reflection::Double:
      return SafeFloatToInt64(ReadScalar<double>(data));
    case reflection::String: {
      auto* s = reinterpret_cast<const String*>(FollowRelativeOffset(data));
      return s ? StringToInt(s->c_str()) : 0;
    }
    default: return 0;  // Tables & vectors do not make sense.
  }
  #undef FLATBUFFERS_GET
  // clang-format on
}

double GetAnyValueF(reflection::BaseType type, const uint8_t* data) {
  if (!data) return 0.0;
  switch (type) {
    case reflection::Float:
      return static_cast<double>(ReadScalar<float>(data));
    case reflection::Double:
      return ReadScalar<double>(data);
    case reflection::String: {
      auto* s = reinterpret_cast<const String*>(FollowRelativeOffset(data));
      if (s) {
        double d = 0.0;
        StringToNumber(s->c_str(), &d);
        return d;
      } else {
        return 0.0;
      }
    }
    default:
      return static_cast<double>(GetAnyValueI(type, data));
  }
}

namespace {

static std::string GetAnyValueSImpl(reflection::BaseType type,
                                    const uint8_t* data,
                                    const reflection::Schema* schema,
                                    int type_index, uoffset_t depth) {
  if (!data) return "";
  switch (type) {
    case reflection::Float:
    case reflection::Double:
      return NumToString(GetAnyValueF(type, data));
    case reflection::String: {
      auto* s = reinterpret_cast<const String*>(FollowRelativeOffset(data));
      return s ? s->c_str() : "";
    }
    case reflection::Obj:
      if (schema) {
        if (depth >= kMaxReflectionDepth) return "(max depth)";
        auto* objectdef = GetSchemaObject(*schema, type_index);
        if (!objectdef || !objectdef->name()) return "(table)";
        // Convert the table to a string. This is mostly for debugging purposes,
        // and does NOT promise to be JSON compliant.
        // Also prefixes the type.
        auto s = objectdef->name()->str();
        if (objectdef->is_struct()) {
          s += "(struct)";  // TODO: implement this as well.
        } else {
          auto* table_field =
              reinterpret_cast<const Table*>(FollowRelativeOffset(data));
          if (!table_field || !objectdef->fields()) return s + " {}";
          s += " { ";
          auto* fielddefs = objectdef->fields();
          for (auto it = fielddefs->begin(); it != fielddefs->end(); ++it) {
            auto* fielddef_ptr = *it;
            if (!fielddef_ptr || !fielddef_ptr->type() ||
                !fielddef_ptr->name() ||
                !IsValidVTableSlot(fielddef_ptr->offset())) {
              continue;
            }
            auto& fielddef = *fielddef_ptr;
            auto* field_ptr = table_field->GetAddressOf(fielddef.offset());
            if (!field_ptr) continue;
            auto val =
                GetAnyValueSImpl(fielddef.type()->base_type(), field_ptr,
                                 schema, fielddef.type()->index(), depth + 1);
            if (fielddef.type()->base_type() == reflection::String) {
              std::string esc;
              flatbuffers::EscapeString(val.c_str(), val.length(), &esc, true,
                                        false);
              val = esc;
            }
            s += fielddef.name()->str();
            s += ": ";
            s += val;
            s += ", ";
          }
          s += "}";
        }
        return s;
      } else {
        return "(table)";
      }
    case reflection::Vector:
      return "[(elements)]";  // TODO: implement this as well.
    case reflection::Union:
      return "(union)";  // TODO: implement this as well.
    default:
      return NumToString(GetAnyValueI(type, data));
  }
}

}  // namespace

std::string GetAnyValueS(reflection::BaseType type, const uint8_t* data,
                         const reflection::Schema* schema, int type_index) {
  return GetAnyValueSImpl(type, data, schema, type_index, 0);
}

void ForAllFields(const reflection::Object* object, bool reverse,
                  std::function<void(const reflection::Field*)> func) {
  if (!object || !object->fields() || !func) return;
  auto* fields = object->fields();
  std::vector<const reflection::Field*> sorted_fields;
  sorted_fields.reserve(fields->size());
  for (uoffset_t i = 0; i < fields->size(); ++i) {
    auto* field = fields->Get(i);
    if (field) sorted_fields.push_back(field);
  }
  std::stable_sort(sorted_fields.begin(), sorted_fields.end(),
                   [](const reflection::Field* a, const reflection::Field* b) {
                     return a->id() < b->id();
                   });
  if (reverse) {
    for (auto it = sorted_fields.rbegin(); it != sorted_fields.rend(); ++it) {
      func(*it);
    }
  } else {
    for (auto* field : sorted_fields) {
      func(field);
    }
  }
}

void SetAnyValueI(reflection::BaseType type, uint8_t* data, int64_t val) {
  if (!data) return;
  // clang-format off
  #define FLATBUFFERS_SET(T) WriteScalar(data, static_cast<T>(val))
  switch (type) {
    case reflection::UType:
    case reflection::Bool:
    case reflection::UByte:  FLATBUFFERS_SET(uint8_t ); break;
    case reflection::Byte:   FLATBUFFERS_SET(int8_t  ); break;
    case reflection::Short:  FLATBUFFERS_SET(int16_t ); break;
    case reflection::UShort: FLATBUFFERS_SET(uint16_t); break;
    case reflection::Int:    FLATBUFFERS_SET(int32_t ); break;
    case reflection::UInt:   FLATBUFFERS_SET(uint32_t); break;
    case reflection::Long:   FLATBUFFERS_SET(int64_t ); break;
    case reflection::ULong:  FLATBUFFERS_SET(uint64_t); break;
    case reflection::Float:  FLATBUFFERS_SET(float   ); break;
    case reflection::Double: FLATBUFFERS_SET(double  ); break;
    // TODO: support strings
    default: break;
  }
  #undef FLATBUFFERS_SET
  // clang-format on
}

void SetAnyValueF(reflection::BaseType type, uint8_t* data, double val) {
  if (!data) return;
  switch (type) {
    case reflection::Float: {
      float f = 0.0f;
      if (std::isnan(val)) {
        f = std::numeric_limits<float>::quiet_NaN();
      } else if (val >
                 static_cast<double>((std::numeric_limits<float>::max)())) {
        f = std::numeric_limits<float>::infinity();
      } else if (val <
                 static_cast<double>((std::numeric_limits<float>::lowest)())) {
        f = -std::numeric_limits<float>::infinity();
      } else {
        f = static_cast<float>(val);
      }
      WriteScalar(data, f);
      break;
    }
    case reflection::Double:
      WriteScalar(data, val);
      break;
    // TODO: support strings.
    default:
      SetAnyValueI(type, data, SafeFloatToInt64(val));
      break;
  }
}

void SetAnyValueS(reflection::BaseType type, uint8_t* data, const char* val) {
  if (!data || !val) return;
  switch (type) {
    case reflection::Float:
    case reflection::Double: {
      double d = 0.0;
      StringToNumber(val, &d);
      SetAnyValueF(type, data, d);
      break;
    }
    // TODO: support strings.
    default:
      SetAnyValueI(type, data, StringToInt(val));
      break;
  }
}

// Resize a FlatBuffer in-place by iterating through all offsets in the buffer
// and adjusting them by "delta" if they straddle the start offset.
// Once that is done, bytes can now be inserted/deleted safely.
// "delta" may be negative (shrinking).
// Unless "delta" is a multiple of the largest alignment, you'll create a small
// amount of garbage space in the buffer (usually 0..7 bytes).
// If your FlatBuffer's root table is not the schema's root table, you should
// pass in your root_table type as well.
class ResizeContext {
 public:
  ResizeContext(const reflection::Schema& schema, size_t start, int64_t delta,
                std::vector<uint8_t>* flatbuf,
                const reflection::Object* root_table = nullptr)
      : schema_(schema),
        start_offset_(start),
        delta_(0),
        buf_(*flatbuf),
        patched_bits_((flatbuf->size() + 7) / 8, 0),
        visited_tables_((flatbuf->size() + 7) / 8, 0),
        depth_(0),
        ok_(false) {
    if (buf_.size() < sizeof(uoffset_t) ||
        buf_.size() > static_cast<size_t>(FLATBUFFERS_MAX_BUFFER_SIZE) ||
        start_offset_ > buf_.size()) {
      return;
    }
    auto* resolved_root = root_table ? root_table : schema.root_table();
    if (!resolved_root || resolved_root->is_struct()) return;

    // Align delta up to a multiple of largest_scalar_t without signed overflow.
    const int64_t align = static_cast<int64_t>(sizeof(largest_scalar_t));
    const int64_t mask = align - 1;
    if (delta > (std::numeric_limits<int64_t>::max)() - mask) return;
    const int64_t shifted = delta + mask;
    int64_t rem = shifted % align;
    if (rem < 0) rem += align;
    delta_ = shifted - rem;

    if (delta_ == 0) {
      ok_ = true;  // Can't shrink by less than largest_scalar_t; no resize.
      return;
    }
    if (delta_ > 0) {
      if (delta_ > static_cast<int64_t>(FLATBUFFERS_MAX_BUFFER_SIZE) ||
          buf_.size() > static_cast<size_t>(FLATBUFFERS_MAX_BUFFER_SIZE) -
                            static_cast<size_t>(delta_)) {
        return;
      }
    } else {
      if (delta_ < -static_cast<int64_t>(FLATBUFFERS_MAX_BUFFER_SIZE)) {
        return;
      }
      const size_t shrink =
          static_cast<size_t>(0ULL - static_cast<uint64_t>(delta_));
      if (shrink > start_offset_ || buf_.size() - shrink < sizeof(uoffset_t)) {
        return;
      }
    }

    const flatbuffers::span<const uint8_t> view(buf_.data(), buf_.size());
    uoffset_t root_off = 0;
    if (!ReadScalarFromSpan<uoffset_t>(view, 0, &root_off) || root_off == 0 ||
        root_off >= view.size()) {
      return;
    }

    ok_ = true;
    Straddle<uoffset_t, 1>(0, root_off, 0);
    ResizeTable(*resolved_root, root_off);
    if (!ok_) return;

    // Validate all queued offset patches fit in target wire types before
    // mutating buf_, so malformed inputs leave buf_ completely untouched.
    for (size_t i = 0; i < patches_.size(); ++i) {
      OffsetPatch& patch = patches_[i];
      if (patch.is_signed) {
        soffset_t old_val = 0;
        if (!ReadScalarFromSpan<soffset_t>(view, patch.offset, &old_val)) {
          ok_ = false;
          return;
        }
        const int64_t new_val = static_cast<int64_t>(old_val) + patch.delta;
        if (new_val < (std::numeric_limits<soffset_t>::min)() ||
            new_val > (std::numeric_limits<soffset_t>::max)()) {
          ok_ = false;
          return;
        }
        patch.new_value = new_val;
      } else {
        uoffset_t old_val = 0;
        if (!ReadScalarFromSpan<uoffset_t>(view, patch.offset, &old_val)) {
          ok_ = false;
          return;
        }
        const int64_t new_val = static_cast<int64_t>(old_val) + patch.delta;
        if (new_val <= 0 ||
            new_val >
                static_cast<int64_t>((std::numeric_limits<uoffset_t>::max)())) {
          ok_ = false;
          return;
        }
        patch.new_value = new_val;
      }
    }

    // Apply all validated patches, then insert or erase bytes at start_offset_.
    const flatbuffers::span<uint8_t> mut_view(buf_.data(), buf_.size());
    for (size_t i = 0; i < patches_.size(); ++i) {
      const OffsetPatch& patch = patches_[i];
      if (patch.is_signed) {
        WriteScalarToSpan<soffset_t>(mut_view, patch.offset,
                                     static_cast<soffset_t>(patch.new_value));
      } else {
        WriteScalarToSpan<uoffset_t>(mut_view, patch.offset,
                                     static_cast<uoffset_t>(patch.new_value));
      }
    }

    if (delta_ > 0) {
      buf_.insert(buf_.begin() + static_cast<std::ptrdiff_t>(start_offset_),
                  static_cast<size_t>(delta_), 0);
    } else {
      const size_t shrink =
          static_cast<size_t>(0ULL - static_cast<uint64_t>(delta_));
      buf_.erase(
          buf_.begin() + static_cast<std::ptrdiff_t>(start_offset_ - shrink),
          buf_.begin() + static_cast<std::ptrdiff_t>(start_offset_));
    }
  }

  bool ok() const { return ok_; }
  int64_t delta() const { return delta_; }

 private:
  struct OffsetPatch {
    size_t offset;
    int64_t delta;
    int64_t new_value;
    bool is_signed;
  };

  static bool TestBit(const std::vector<uint8_t>& bits, size_t off) {
    const size_t byte_idx = off / 8;
    if (byte_idx >= bits.size()) return true;
    return (bits[byte_idx] & static_cast<uint8_t>(1U << (off & 7U))) != 0;
  }

  static void SetBit(std::vector<uint8_t>& bits, size_t off) {
    const size_t byte_idx = off / 8;
    if (byte_idx < bits.size()) {
      bits[byte_idx] =
          static_cast<uint8_t>(bits[byte_idx] | (1U << (off & 7U)));
    }
  }

  // Check if the range between first (lower offset) and second straddles the
  // insertion/erasure point. If it does, record an offset adjustment of
  // delta_ * D at offsetloc.
  template <typename T, int D>
  void Straddle(size_t first, size_t second, size_t offsetloc) {
    if (first < start_offset_ && second >= start_offset_) {
      if (TestBit(patched_bits_, offsetloc)) return;
      SetBit(patched_bits_, offsetloc);
      OffsetPatch patch;
      patch.offset = offsetloc;
      patch.delta = delta_ * D;
      patch.new_value = 0;
      patch.is_signed = std::numeric_limits<T>::is_signed;
      patches_.push_back(patch);
    }
  }

  bool ReadOptionalFieldOffset(flatbuffers::span<const uint8_t> view,
                               size_t vtable_off, voffset_t vtsize,
                               voffset_t slot, voffset_t* out) const {
    *out = 0;
    if (!IsValidVTableSlot(slot)) return false;
    if (slot >= vtsize) return true;
    size_t slot_off = 0;
    if (!CheckedAdd(vtable_off, slot, &slot_off)) return false;
    return ReadScalarFromSpan<voffset_t>(view, slot_off, out);
  }

  bool ReadUnionTypeByte(flatbuffers::span<const uint8_t> view,
                         const reflection::Object& objectdef,
                         const reflection::Field& union_field, size_t table_off,
                         size_t vtable_off, voffset_t vtsize,
                         uint8_t* utype_out) const {
    *utype_out = 0;
    auto* type_field = FindUnionTypeField(objectdef, union_field);
    if (!type_field || !type_field->type() ||
        type_field->type()->base_type() != reflection::UType) {
      return false;
    }
    voffset_t field_off = 0;
    if (!ReadOptionalFieldOffset(view, vtable_off, vtsize, type_field->offset(),
                                 &field_off)) {
      return false;
    }
    if (!field_off) return true;  // Default NONE (0).
    size_t loc = 0;
    if (!CheckedAdd(table_off, field_off, &loc)) return false;
    return ReadScalarFromSpan<uint8_t>(view, loc, utype_out);
  }

  bool ReadUnionTypeVectorLocation(flatbuffers::span<const uint8_t> view,
                                   const reflection::Object& objectdef,
                                   const reflection::Field& union_vec_field,
                                   size_t table_off, size_t vtable_off,
                                   voffset_t vtsize, size_t* data_off_out,
                                   uoffset_t* len_out) const {
    auto* type_field = FindUnionTypeField(objectdef, union_vec_field);
    if (!type_field || !type_field->type() ||
        type_field->type()->base_type() != reflection::Vector ||
        type_field->type()->element() != reflection::UType ||
        type_field->offset64()) {
      return false;
    }
    voffset_t field_off = 0;
    if (!ReadOptionalFieldOffset(view, vtable_off, vtsize, type_field->offset(),
                                 &field_off) ||
        !field_off) {
      return false;
    }
    size_t offsetloc = 0;
    uoffset_t rel = 0;
    size_t type_vec_off = 0;
    if (!CheckedAdd(table_off, field_off, &offsetloc) ||
        !ReadScalarFromSpan<uoffset_t>(view, offsetloc, &rel) || rel == 0 ||
        !CheckedAdd(offsetloc, rel, &type_vec_off)) {
      return false;
    }
    uoffset_t len = 0;
    size_t data_off = 0;
    size_t data_end = 0;
    if (!ReadScalarFromSpan<uoffset_t>(view, type_vec_off, &len) ||
        !CheckedAdd(type_vec_off, sizeof(uoffset_t), &data_off) ||
        !CheckedAdd(data_off, len, &data_end) || data_end > view.size()) {
      return false;
    }
    *data_off_out = data_off;
    *len_out = len;
    return true;
  }

  void ResizeUnionMember(const reflection::Field& fielddef, uint8_t utype,
                         size_t target_off) {
    auto* member_type = ResolveUnionMemberType(schema_, fielddef, utype);
    if (!member_type) {
      ok_ = false;
      return;
    }
    if (member_type->base_type() == reflection::Obj) {
      auto* member_obj = GetSchemaObject(schema_, member_type->index());
      if (!member_obj) {
        ok_ = false;
        return;
      }
      if (!member_obj->is_struct()) {
        ResizeTable(*member_obj, target_off);
      }
    }
  }

  void ResizeTable(const reflection::Object& objectdef, size_t table_off) {
    if (!ok_) return;
    if (depth_ >= kMaxReflectionDepth || objectdef.is_struct() ||
        !objectdef.fields() || table_off >= buf_.size()) {
      ok_ = false;
      return;
    }
    if (TestBit(visited_tables_, table_off)) return;  // Table already visited.
    SetBit(visited_tables_, table_off);

    const flatbuffers::span<const uint8_t> view(buf_.data(), buf_.size());
    soffset_t vtable_rel = 0;
    if (!ReadScalarFromSpan<soffset_t>(view, table_off, &vtable_rel)) {
      ok_ = false;
      return;
    }
    const int64_t vtable_off_i64 =
        static_cast<int64_t>(table_off) - static_cast<int64_t>(vtable_rel);
    if (vtable_off_i64 < 0) {
      ok_ = false;
      return;
    }
    const size_t vtable_off = static_cast<size_t>(vtable_off_i64);
    voffset_t vtsize = 0;
    if (!ReadScalarFromSpan<voffset_t>(view, vtable_off, &vtsize) ||
        vtsize < 4 || (vtsize & 1) != 0 || vtsize > view.size() - vtable_off) {
      ok_ = false;
      return;
    }

    ++depth_;
    auto* fielddefs = objectdef.fields();
    for (auto it = fielddefs->begin(); it != fielddefs->end(); ++it) {
      auto* fielddef_ptr = *it;
      if (!fielddef_ptr || !fielddef_ptr->type()) {
        ok_ = false;
        break;
      }
      const auto& fielddef = *fielddef_ptr;
      const auto base_type = fielddef.type()->base_type();
      // Ignore scalars.
      if (base_type <= reflection::Double) continue;
      // Ignore fields that are not stored.
      voffset_t field_off = 0;
      if (!ReadOptionalFieldOffset(view, vtable_off, vtsize, fielddef.offset(),
                                   &field_off)) {
        ok_ = false;
        break;
      }
      if (!field_off) continue;
      // 64-bit offsets cannot be resized via 32-bit offset patching.
      if (fielddef.offset64() || base_type == reflection::Vector64) {
        ok_ = false;
        break;
      }
      // Ignore structs.
      const reflection::Object* subobjectdef =
          base_type == reflection::Obj
              ? GetSchemaObject(schema_, fielddef.type()->index())
              : nullptr;
      if (base_type == reflection::Obj && !subobjectdef) {
        ok_ = false;
        break;
      }
      if (subobjectdef && subobjectdef->is_struct()) continue;

      size_t offsetloc = 0;
      uoffset_t rel = 0;
      size_t ref_off = 0;
      if (!CheckedAdd(table_off, field_off, &offsetloc) ||
          !ReadScalarFromSpan<uoffset_t>(view, offsetloc, &rel) || rel == 0 ||
          !CheckedAdd(offsetloc, rel, &ref_off) || ref_off >= view.size()) {
        ok_ = false;
        break;
      }
      Straddle<uoffset_t, 1>(offsetloc, ref_off, offsetloc);

      switch (base_type) {
        case reflection::Obj: {
          ResizeTable(*subobjectdef, ref_off);
          break;
        }
        case reflection::Vector: {
          const auto elem_type = fielddef.type()->element();
          if (elem_type != reflection::Obj && elem_type != reflection::String &&
              elem_type != reflection::Union) {
            break;
          }
          const reflection::Object* elemobjectdef =
              elem_type == reflection::Obj
                  ? GetSchemaObject(schema_, fielddef.type()->index())
                  : nullptr;
          if (elem_type == reflection::Obj && !elemobjectdef) {
            ok_ = false;
            break;
          }
          if (elemobjectdef && elemobjectdef->is_struct()) break;

          uoffset_t vec_len = 0;
          size_t data_off = 0;
          size_t elem_bytes = 0;
          size_t data_end = 0;
          if (!ReadScalarFromSpan<uoffset_t>(view, ref_off, &vec_len) ||
              !CheckedAdd(ref_off, sizeof(uoffset_t), &data_off) ||
              !CheckedMul(vec_len, sizeof(uoffset_t), &elem_bytes) ||
              !CheckedAdd(data_off, elem_bytes, &data_end) ||
              data_end > view.size()) {
            ok_ = false;
            break;
          }

          size_t type_vec_data_off = 0;
          uoffset_t type_vec_len = 0;
          if (elem_type == reflection::Union) {
            if (!ReadUnionTypeVectorLocation(
                    view, objectdef, fielddef, table_off, vtable_off, vtsize,
                    &type_vec_data_off, &type_vec_len) ||
                type_vec_len != vec_len) {
              ok_ = false;
              break;
            }
          }

          for (uoffset_t i = 0; i < vec_len; i++) {
            const size_t loc_off =
                data_off + static_cast<size_t>(i) * sizeof(uoffset_t);
            uint8_t utype = 0;
            if (elem_type == reflection::Union) {
              utype = view[type_vec_data_off + i];
              if (!utype) continue;  // NONE element
            }
            uoffset_t elem_rel = 0;
            size_t dest_off = 0;
            if (!ReadScalarFromSpan<uoffset_t>(view, loc_off, &elem_rel) ||
                elem_rel == 0 || !CheckedAdd(loc_off, elem_rel, &dest_off) ||
                dest_off >= view.size()) {
              ok_ = false;
              break;
            }
            Straddle<uoffset_t, 1>(loc_off, dest_off, loc_off);
            if (elemobjectdef) {
              ResizeTable(*elemobjectdef, dest_off);
            } else if (elem_type == reflection::Union) {
              ResizeUnionMember(fielddef, utype, dest_off);
            }
            if (!ok_) break;
          }
          break;
        }
        case reflection::Union: {
          uint8_t utype = 0;
          if (!ReadUnionTypeByte(view, objectdef, fielddef, table_off,
                                 vtable_off, vtsize, &utype)) {
            ok_ = false;
            break;
          }
          if (utype) ResizeUnionMember(fielddef, utype, ref_off);
          break;
        }
        case reflection::String:
          break;
        default:
          ok_ = false;
          break;
      }
      if (!ok_) break;
    }
    --depth_;
    if (!ok_) return;
    // Adjust the table's signed vtable offset if the vtable and table straddle
    // the insertion/erasure point in either direction.
    if (vtable_off < table_off) {
      // vtable_rel = table_off - vtable_off: moving table_off by +delta_
      // increases vtable_rel by +delta_ (D = +1).
      Straddle<soffset_t, 1>(vtable_off, table_off, table_off);
    } else if (table_off < vtable_off) {
      // vtable_rel = table_off - vtable_off: moving vtable_off by +delta_
      // decreases vtable_rel by delta_ (D = -1).
      Straddle<soffset_t, -1>(table_off, vtable_off, table_off);
    }
  }

  const reflection::Schema& schema_;
  size_t start_offset_;
  int64_t delta_;
  std::vector<uint8_t>& buf_;
  std::vector<uint8_t> patched_bits_;
  std::vector<uint8_t> visited_tables_;
  std::vector<OffsetPatch> patches_;
  uoffset_t depth_;
  bool ok_;
};

void SetString(const reflection::Schema& schema, const std::string& val,
               const String* str, std::vector<uint8_t>* flatbuf,
               const reflection::Object* root_table) {
  if (!str || !flatbuf || flatbuf->size() < sizeof(uoffset_t)) return;
  size_t str_start = 0;
  if (!PointerOffsetInVector(str, *flatbuf, &str_start)) return;
  const flatbuffers::span<const uint8_t> init_view(flatbuf->data(),
                                                   flatbuf->size());
  uoffset_t old_size = 0;
  if (!ReadScalarFromSpan<uoffset_t>(init_view, str_start, &old_size)) return;
  size_t data_start = 0;
  size_t data_end = 0;
  size_t nul_end = 0;
  if (!CheckedAdd(str_start, sizeof(uoffset_t), &data_start) ||
      !CheckedAdd(data_start, old_size, &data_end) ||
      !CheckedAdd(data_end, 1, &nul_end) || nul_end > flatbuf->size()) {
    return;
  }
  if (val.size() >= static_cast<size_t>(FLATBUFFERS_MAX_BUFFER_SIZE)) return;
  const int64_t delta =
      static_cast<int64_t>(val.size()) - static_cast<int64_t>(old_size);
  int64_t applied_delta = 0;
  if (delta != 0) {
    // Resize at the end of the existing string payload (`data_end`) so both
    // growth and shrinkage stay strictly inside the string's own byte range
    // and never erase the length prefix or preceding buffer contents.
    ResizeContext ctx(schema, data_end, delta, flatbuf, root_table);
    if (!ctx.ok()) return;
    applied_delta = ctx.delta();
    // Set the new length.
    const flatbuffers::span<uint8_t> updated_view(flatbuf->data(),
                                                  flatbuf->size());
    if (!WriteScalarToSpan<uoffset_t>(updated_view, str_start,
                                      static_cast<uoffset_t>(val.size()))) {
      return;
    }
  }
  // Copy new data including NUL terminator and zero any leftover slack bytes
  // so old string data does not remain in the buffer.
  size_t write_end = 0;
  if (!CheckedAdd(data_start, val.size() + 1, &write_end) ||
      write_end > flatbuf->size()) {
    return;
  }
  const flatbuffers::span<uint8_t> dst_view(flatbuf->data(), flatbuf->size());
  memcpy(&dst_view[data_start], val.c_str(), val.size() + 1);
  const int64_t slot_end_i64 = static_cast<int64_t>(nul_end) + applied_delta;
  if (slot_end_i64 > static_cast<int64_t>(write_end)) {
    const size_t slot_end = static_cast<size_t>(slot_end_i64);
    if (slot_end <= dst_view.size()) {
      memset(&dst_view[write_end], 0, slot_end - write_end);
    }
  }
}

uint8_t* ResizeAnyVector(const reflection::Schema& schema, uoffset_t newsize,
                         const VectorOfAny* vec, uoffset_t num_elems,
                         uoffset_t elem_size, std::vector<uint8_t>* flatbuf,
                         const reflection::Object* root_table) {
  if (!vec || !flatbuf || elem_size == 0 ||
      flatbuf->size() < sizeof(uoffset_t)) {
    return nullptr;
  }
  size_t vec_start = 0;
  if (!PointerOffsetInVector(vec, *flatbuf, &vec_start)) return nullptr;
  size_t data_start = 0;
  size_t old_bytes = 0;
  size_t start = 0;
  if (!CheckedAdd(vec_start, sizeof(uoffset_t), &data_start) ||
      !CheckedMul(num_elems, elem_size, &old_bytes) ||
      !CheckedAdd(data_start, old_bytes, &start) || start > flatbuf->size()) {
    return nullptr;
  }
  size_t new_bytes = 0;
  if (!CheckedMul(newsize, elem_size, &new_bytes) ||
      new_bytes >= static_cast<size_t>(FLATBUFFERS_MAX_BUFFER_SIZE)) {
    return nullptr;
  }
  const int64_t delta_bytes =
      static_cast<int64_t>(new_bytes) - static_cast<int64_t>(old_bytes);
  if (delta_bytes != 0) {
    ResizeContext ctx(schema, start, delta_bytes, flatbuf, root_table);
    if (!ctx.ok()) return nullptr;
    const flatbuffers::span<uint8_t> updated_view(flatbuf->data(),
                                                  flatbuf->size());
    if (!WriteScalarToSpan<uoffset_t>(updated_view, vec_start, newsize)) {
      return nullptr;
    }
    if (newsize < num_elems) {
      // Clear any leftover discarded bytes when shrinkage was not an exact
      // multiple of largest_scalar_t.
      const size_t new_end = data_start + new_bytes;
      const int64_t slot_end_i64 = static_cast<int64_t>(start) + ctx.delta();
      if (slot_end_i64 > static_cast<int64_t>(new_end)) {
        const size_t slot_end = static_cast<size_t>(slot_end_i64);
        if (slot_end <= updated_view.size()) {
          memset(&updated_view[new_end], 0, slot_end - new_end);
        }
      }
    } else if (newsize > num_elems) {
      // Set new elements to 0.. this can be overwritten by the caller.
      const size_t size_added = new_bytes - old_bytes;
      size_t added_end = 0;
      if (!CheckedAdd(start, size_added, &added_end) ||
          added_end > updated_view.size()) {
        return nullptr;
      }
      memset(&updated_view[start], 0, size_added);
    }
  }
  const size_t ret_off = newsize < num_elems ? data_start + new_bytes : start;
  if (ret_off >= flatbuf->size()) return nullptr;
  const flatbuffers::span<uint8_t> final_view(flatbuf->data(), flatbuf->size());
  return &final_view[ret_off];
}

const uint8_t* AddFlatBuffer(std::vector<uint8_t>& flatbuf,
                             const uint8_t* newbuf, size_t newlen) {
  // Align to sizeof(uoffset_t) past sizeof(largest_scalar_t) since we're
  // going to chop off the root offset.
  if (!newbuf || newlen < sizeof(uoffset_t) ||
      newlen >= static_cast<size_t>(FLATBUFFERS_MAX_BUFFER_SIZE)) {
    return nullptr;
  }
  const flatbuffers::span<const uint8_t> src(newbuf, newlen);
  const uoffset_t root = ReadScalar<uoffset_t>(&src[0]);
  if (root < sizeof(uoffset_t) || root >= newlen) return nullptr;

  size_t pad = 0;
  while (((flatbuf.size() + pad) & (sizeof(uoffset_t) - 1)) ||
         !((flatbuf.size() + pad) & (sizeof(largest_scalar_t) - 1))) {
    ++pad;
  }
  const size_t payload_len = newlen - sizeof(uoffset_t);
  size_t insertion_point = 0;
  size_t final_size = 0;
  if (!CheckedAdd(flatbuf.size(), pad, &insertion_point) ||
      !CheckedAdd(insertion_point, payload_len, &final_size) ||
      final_size >= static_cast<size_t>(FLATBUFFERS_MAX_BUFFER_SIZE)) {
    return nullptr;
  }
  // Insert the entire FlatBuffer minus the root pointer.
  flatbuf.resize(final_size, 0);
  if (payload_len > 0) {
    const flatbuffers::span<uint8_t> dst(flatbuf.data(), flatbuf.size());
    memcpy(&dst[insertion_point], &src[sizeof(uoffset_t)], payload_len);
  }
  const size_t root_offset = static_cast<size_t>(root) - sizeof(uoffset_t);
  size_t root_pos = 0;
  if (!CheckedAdd(insertion_point, root_offset, &root_pos) ||
      root_pos >= flatbuf.size()) {
    return nullptr;
  }
  const flatbuffers::span<const uint8_t> final_view(flatbuf.data(),
                                                    flatbuf.size());
  return &final_view[root_pos];
}

namespace {

static Offset<const Table*> CopyTableImpl(FlatBufferBuilder& fbb,
                                          const reflection::Schema& schema,
                                          const reflection::Object& objectdef,
                                          const Table& table,
                                          bool use_string_pooling,
                                          uoffset_t depth);

static uoffset_t CopyUnionMember(FlatBufferBuilder& fbb,
                                 const reflection::Schema& schema,
                                 const reflection::Field& union_field,
                                 uint8_t utype, const uint8_t* elem,
                                 bool use_string_pooling, uoffset_t depth) {
  if (!utype || !elem) return 0;
  auto* elem_type = ResolveUnionMemberType(schema, union_field, utype);
  if (!elem_type) return 0;
  switch (elem_type->base_type()) {
    case reflection::String: {
      auto* s = reinterpret_cast<const String*>(elem);
      return use_string_pooling ? fbb.CreateSharedString(s).o
                                : fbb.CreateString(s).o;
    }
    case reflection::Obj: {
      auto* subobjectdef = GetSchemaObject(schema, elem_type->index());
      if (!subobjectdef) return 0;
      if (subobjectdef->is_struct()) {
        if (subobjectdef->bytesize() <= 0 ||
            !IsValidAlignment(subobjectdef->minalign())) {
          return 0;
        }
        fbb.Align(static_cast<size_t>(subobjectdef->minalign()));
        fbb.PushBytes(elem, static_cast<size_t>(subobjectdef->bytesize()));
        return fbb.GetSize();
      }
      return CopyTableImpl(fbb, schema, *subobjectdef,
                           *reinterpret_cast<const Table*>(elem),
                           use_string_pooling, depth + 1)
          .o;
    }
    default:
      return 0;
  }
}

static Offset<const Table*> CopyTableImpl(FlatBufferBuilder& fbb,
                                          const reflection::Schema& schema,
                                          const reflection::Object& objectdef,
                                          const Table& table,
                                          bool use_string_pooling,
                                          uoffset_t depth) {
  if (depth >= kMaxReflectionDepth) return Offset<const Table*>(0);
  if (objectdef.is_struct()) {
    if (objectdef.bytesize() <= 0 || !IsValidAlignment(objectdef.minalign())) {
      return Offset<const Table*>(0);
    }
    fbb.Align(static_cast<size_t>(objectdef.minalign()));
    fbb.PushBytes(reinterpret_cast<const uint8_t*>(&table),
                  static_cast<size_t>(objectdef.bytesize()));
    return Offset<const Table*>(fbb.GetSize());
  }
  auto* fielddefs = objectdef.fields();
  if (!fielddefs) return Offset<const Table*>(0);

  // Before we can construct the table, we have to first generate any
  // subobjects, and collect their (vtable_offset, buffer_offset) pairs.
  std::vector<std::pair<voffset_t, uoffset_t>> field_offsets;
  for (auto it = fielddefs->begin(); it != fielddefs->end(); ++it) {
    auto* fielddef_ptr = *it;
    if (!fielddef_ptr || !fielddef_ptr->type() ||
        !IsValidVTableSlot(fielddef_ptr->offset())) {
      return Offset<const Table*>(0);
    }
    auto& fielddef = *fielddef_ptr;
    // Skip if field is not present in the source.
    if (!table.CheckField(fielddef.offset())) continue;
    const auto base_type = fielddef.type()->base_type();
    if (fielddef.offset64() || base_type == reflection::Vector64) {
      return Offset<const Table*>(0);
    }
    uoffset_t offset = 0;
    switch (base_type) {
      case reflection::String: {
        auto* s = GetFieldS(table, fielddef);
        if (s) {
          offset = use_string_pooling ? fbb.CreateSharedString(s).o
                                      : fbb.CreateString(s).o;
        }
        break;
      }
      case reflection::Obj: {
        auto* subobjectdef = GetSchemaObject(schema, fielddef.type()->index());
        if (!subobjectdef) return Offset<const Table*>(0);
        if (subobjectdef->is_struct()) {
          if (subobjectdef->bytesize() <= 0 ||
              !IsValidAlignment(subobjectdef->minalign())) {
            return Offset<const Table*>(0);
          }
          break;
        }
        auto* subtable = GetFieldT(table, fielddef);
        if (subtable) {
          offset = CopyTableImpl(fbb, schema, *subobjectdef, *subtable,
                                 use_string_pooling, depth + 1)
                       .o;
          if (!offset) return Offset<const Table*>(0);
        }
        break;
      }
      case reflection::Union: {
        auto* type_field = FindUnionTypeField(objectdef, fielddef);
        if (!type_field || !type_field->type() ||
            type_field->type()->base_type() != reflection::UType ||
            !IsValidVTableSlot(type_field->offset())) {
          return Offset<const Table*>(0);
        }
        const uint8_t utype = GetFieldI<uint8_t>(table, *type_field);
        if (utype) {
          auto* uval =
              reinterpret_cast<const uint8_t*>(GetFieldT(table, fielddef));
          offset = CopyUnionMember(fbb, schema, fielddef, utype, uval,
                                   use_string_pooling, depth);
          if (!offset) return Offset<const Table*>(0);
        }
        break;
      }
      case reflection::Vector: {
        auto* vec =
            table.GetPointer<const Vector<Offset<Table>>*>(fielddef.offset());
        if (!vec) break;
        auto* vec_any = reinterpret_cast<const VectorOfAny*>(vec);
        const auto element_base_type = fielddef.type()->element();
        const reflection::Object* elemobjectdef =
            element_base_type == reflection::Obj
                ? GetSchemaObject(schema, fielddef.type()->index())
                : nullptr;
        switch (element_base_type) {
          case reflection::String: {
            std::vector<Offset<const String*>> elements(vec->size());
            for (uoffset_t i = 0; i < vec->size(); i++) {
              auto* elem_str =
                  GetAnyVectorElemPointer<const String>(vec_any, i);
              if (!elem_str) return Offset<const Table*>(0);
              elements[i] = use_string_pooling
                                ? fbb.CreateSharedString(elem_str).o
                                : fbb.CreateString(elem_str).o;
            }
            offset = fbb.CreateVector(elements).o;
            break;
          }
          case reflection::Obj: {
            if (!elemobjectdef) return Offset<const Table*>(0);
            if (!elemobjectdef->is_struct()) {
              std::vector<Offset<const Table*>> elements(vec->size());
              for (uoffset_t i = 0; i < vec->size(); i++) {
                auto* elem_table =
                    GetAnyVectorElemPointer<const Table>(vec_any, i);
                if (!elem_table) return Offset<const Table*>(0);
                elements[i] =
                    CopyTableImpl(fbb, schema, *elemobjectdef, *elem_table,
                                  use_string_pooling, depth + 1);
                if (elements[i].IsNull()) return Offset<const Table*>(0);
              }
              offset = fbb.CreateVector(elements).o;
              break;
            }
            if (elemobjectdef->bytesize() <= 0 ||
                !IsValidAlignment(elemobjectdef->minalign())) {
              return Offset<const Table*>(0);
            }
            const size_t element_size =
                static_cast<size_t>(elemobjectdef->bytesize());
            const size_t element_alignment =
                static_cast<size_t>(elemobjectdef->minalign());
            size_t total_bytes = 0;
            if (!CheckedMul(vec->size(), element_size, &total_bytes)) {
              return Offset<const Table*>(0);
            }
            fbb.StartVector(vec->size(), element_size, element_alignment);
            fbb.PushBytes(vec->Data(), total_bytes);
            offset = fbb.EndVector(vec->size());
            break;
          }
          case reflection::Union: {
            auto* type_field = FindUnionTypeField(objectdef, fielddef);
            if (!type_field || !type_field->type() ||
                type_field->type()->base_type() != reflection::Vector ||
                type_field->type()->element() != reflection::UType ||
                type_field->offset64() ||
                !IsValidVTableSlot(type_field->offset())) {
              return Offset<const Table*>(0);
            }
            auto* type_vec =
                table.GetPointer<const Vector<uint8_t>*>(type_field->offset());
            if (!type_vec || type_vec->size() != vec->size()) {
              return Offset<const Table*>(0);
            }
            std::vector<Offset<void>> elements(vec->size());
            for (uoffset_t i = 0; i < vec->size(); i++) {
              const uint8_t utype = type_vec->Get(i);
              if (!utype) {
                elements[i] = Offset<void>(0);
                continue;
              }
              const uint8_t* elem_ptr =
                  GetAnyVectorElemPointer<const uint8_t>(vec_any, i);
              if (!elem_ptr) return Offset<const Table*>(0);
              const uoffset_t elem_off =
                  CopyUnionMember(fbb, schema, fielddef, utype, elem_ptr,
                                  use_string_pooling, depth);
              if (!elem_off) return Offset<const Table*>(0);
              elements[i] = Offset<void>(elem_off);
            }
            fbb.StartVector<uoffset_t>(elements.size());
            for (size_t i = elements.size(); i > 0; --i) {
              const Offset<void> elem_off = elements[i - 1];
              if (!elem_off.IsNull()) {
                fbb.PushElement(elem_off);
              } else {
                fbb.PushElement<uoffset_t>(0);
              }
            }
            offset = fbb.EndVector(elements.size());
            break;
          }
          default: {  // Scalars.
            if (!IsScalar(element_base_type)) return Offset<const Table*>(0);
            const size_t element_size = GetTypeSize(element_base_type);
            if (element_size == 0) return Offset<const Table*>(0);
            size_t total_bytes = 0;
            if (!CheckedMul(vec->size(), element_size, &total_bytes)) {
              return Offset<const Table*>(0);
            }
            fbb.StartVector(vec->size(), element_size, element_size);
            fbb.PushBytes(vec->Data(), total_bytes);
            offset = fbb.EndVector(vec->size());
            break;
          }
        }
        break;
      }
      default:  // Scalars.
        break;
    }
    if (offset) {
      field_offsets.push_back(std::make_pair(fielddef.offset(), offset));
    }
  }
  // Now we can build the actual table from either offsets or inline data.
  const auto start = fbb.StartTable();
  for (size_t i = 0; i < field_offsets.size(); ++i) {
    fbb.AddOffset(field_offsets[i].first,
                  Offset<void>(field_offsets[i].second));
  }
  for (auto it = fielddefs->begin(); it != fielddefs->end(); ++it) {
    auto* fielddef_ptr = *it;
    if (!fielddef_ptr || !fielddef_ptr->type() ||
        !IsValidVTableSlot(fielddef_ptr->offset())) {
      continue;
    }
    auto& fielddef = *fielddef_ptr;
    if (!table.CheckField(fielddef.offset())) continue;
    const auto base_type = fielddef.type()->base_type();
    if (base_type == reflection::Obj) {
      auto* subobjectdef = GetSchemaObject(schema, fielddef.type()->index());
      if (subobjectdef && subobjectdef->is_struct() &&
          subobjectdef->bytesize() > 0 &&
          IsValidAlignment(subobjectdef->minalign())) {
        CopyInline(fbb, fielddef, table,
                   static_cast<size_t>(subobjectdef->minalign()),
                   static_cast<size_t>(subobjectdef->bytesize()));
      }
    } else if (IsScalar(base_type)) {
      const size_t size = GetTypeSize(base_type);
      if (size > 0) CopyInline(fbb, fielddef, table, size, size);
    }
  }
  return Offset<const Table*>(fbb.EndTable(start));
}

}  // namespace

Offset<const Table*> CopyTable(FlatBufferBuilder& fbb,
                               const reflection::Schema& schema,
                               const reflection::Object& objectdef,
                               const Table& table, bool use_string_pooling) {
  return CopyTableImpl(fbb, schema, objectdef, table, use_string_pooling, 0);
}

bool Verify(const reflection::Schema& schema, const reflection::Object& root,
            const uint8_t* const buf, const size_t length,
            const uoffset_t max_depth, const uoffset_t max_tables) {
  if (!buf || length < (FLATBUFFERS_MIN_BUFFER_SIZE) ||
      length >= static_cast<size_t>(FLATBUFFERS_MAX_BUFFER_SIZE) ||
      root.is_struct()) {
    return false;
  }
  const flatbuffers::span<const uint8_t> buf_span(buf, length);
  Verifier v(buf, length, max_depth, max_tables);
  const size_t root_offset = v.VerifyOffset<uoffset_t>(0);
  if (!root_offset || root_offset >= buf_span.size()) return false;
  return VerifyObject(
      v, buf_span, schema, root,
      reinterpret_cast<const flatbuffers::Table*>(&buf_span[root_offset]),
      /*required=*/true);
}

bool VerifySizePrefixed(const reflection::Schema& schema,
                        const reflection::Object& root,
                        const uint8_t* const buf, const size_t length,
                        const uoffset_t max_depth, const uoffset_t max_tables) {
  if (!buf || length < sizeof(uoffset_t) + (FLATBUFFERS_MIN_BUFFER_SIZE) ||
      length >= static_cast<size_t>(FLATBUFFERS_MAX_BUFFER_SIZE) ||
      root.is_struct()) {
    return false;
  }
  const flatbuffers::span<const uint8_t> full_span(buf, length);
  const uoffset_t prefixed_size = ReadScalar<uoffset_t>(&full_span[0]);
  if (prefixed_size < (FLATBUFFERS_MIN_BUFFER_SIZE) ||
      prefixed_size > length - sizeof(uoffset_t)) {
    return false;
  }
  const size_t effective_length =
      sizeof(uoffset_t) + static_cast<size_t>(prefixed_size);
  const flatbuffers::span<const uint8_t> buf_span(buf, effective_length);
  Verifier v(buf, effective_length, max_depth, max_tables);
  const size_t root_offset = v.VerifyOffset<uoffset_t>(sizeof(uoffset_t));
  if (!root_offset) return false;
  size_t root_pos = 0;
  if (!CheckedAdd(sizeof(uoffset_t), root_offset, &root_pos) ||
      root_pos >= buf_span.size()) {
    return false;
  }
  return VerifyObject(
      v, buf_span, schema, root,
      reinterpret_cast<const flatbuffers::Table*>(&buf_span[root_pos]),
      /*required=*/true);
}

}  // namespace flatbuffers
