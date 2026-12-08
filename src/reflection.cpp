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

#include <array>

#include "bfbs_view.h"
#include "flatbuffers/bounded_access.h"
#include "flatbuffers/util.h"

// Helper functionality for reflection.

namespace flatbuffers {

namespace {

static void CopyInline(FlatBufferBuilder& fbb,
                       const reflection::Field& fielddef, const Table& table,
                       size_t align, size_t size) {
  fbb.Align(align);
  fbb.PushBytes(table.GetStruct<const uint8_t*>(fielddef.offset()), size);
  fbb.TrackField(fielddef.offset(), fbb.GetSize());
}

enum class BoundedReflectionUnionTag : uint8_t {};

struct BoundedReflectionLimits {
  BoundedReflectionLimits(uoffset_t depth, uoffset_t tables)
      : max_depth(depth), max_tables(tables), visited_tables(0) {}
  uoffset_t max_depth;
  uoffset_t max_tables;
  uoffset_t visited_tables;
};

struct CopyFieldTypeMetadata {
  voffset_t field_offset;
  bool field_offset64;
  reflection::BaseType base_type;
  reflection::BaseType element_type;
  int32_t index;
  bool required;
};

struct CopyObjectLayout {
  bool is_struct;
  uint32_t bytesize;
  uint32_t minalign;
};

static bool GetCopyFieldTypeMetadata(const reflection::Field& field,
                                     const BfbsView* bfbs,
                                     CopyFieldTypeMetadata& metadata);
static bool GetCopyObjectLayout(const reflection::Object& object,
                                const BfbsView* bfbs, CopyObjectLayout& layout);

class ResizeContext;
static bool VerifyBoundedObject(const reflection::Schema& schema,
                                const reflection::Object& object,
                                const bounded::TableView& table,
                                BoundedReflectionLimits& limits,
                                ResizeContext* resize, uoffset_t level,
                                bool reject_offset64 = false,
                                const BfbsView* bfbs = nullptr);

class ResizeContext {
 public:
  ResizeContext(const reflection::Schema& schema, uoffset_t start, int delta,
                std::vector<uint8_t>* flatbuf);
  bool Prepare(const reflection::Object* root_table);
  bool Apply();
  int delta() const { return delta_; }
  bool CollectTable(const bounded::TableView& table, bool& first);
  bool MustVisitFields(const bounded::TableView& table) const;
  bool CollectField(const bounded::TableView& table, voffset_t field);
  bool CollectOffset(size_t location, size_t target);

 private:
  static const int kInvalidDelta = (std::numeric_limits<int>::min)();
  struct Change {
    size_t location;
    bool is_signed;
    uoffset_t unsigned_value;
    soffset_t signed_value;
  };
  class Bitmap {
   public:
    explicit Bitmap(size_t bit_count);
    bool Claim(size_t offset, bool& first);

   private:
    size_t bit_count_;
    std::array<uint8_t, 512> local_;
    std::vector<uint8_t> dynamic_;
  };
  static int RoundDelta(int delta);
  bool RecordVTableOffset(size_t table, size_t vtable);
  void AddChange(const Change& change);
  bool ApplyChange(const Change& change,
                   const bounded::MutableBufferView& output);

  const reflection::Schema& schema_;
  size_t start_;
  int delta_;
  std::vector<uint8_t>& buf_;
  bounded::BufferView input_;
  Bitmap seen_;
  Bitmap seen_tables_;
  std::array<Change, 16> inline_changes_;
  size_t inline_change_count_;
  std::vector<Change> overflow_changes_;
  bool valid_;
};

static bool VerifyBoundedUnion(const reflection::Schema& schema,
                               const reflection::Field& field,
                               const bounded::UnionView& value,
                               BoundedReflectionLimits& limits,
                               ResizeContext* resize, uoffset_t level,
                               bool reject_offset64, const BfbsView* bfbs) {
  if (!value.has_value()) return true;
  CopyFieldTypeMetadata field_type;
  if (!GetCopyFieldTypeMetadata(field, bfbs, field_type) ||
      field_type.index < 0)
    return false;
  const reflection::Enum* enum_def = nullptr;
  const reflection::EnumVal* enum_value = nullptr;
  const reflection::Type* union_type = nullptr;
  if (bfbs) {
    if (!bfbs->GetEnumByIndex(field_type.index, enum_def) || !enum_def ||
        !bfbs->GetEnumValueByIndex(enum_def, value.type(), enum_value) ||
        !enum_value || !bfbs->GetEnumValueUnionType(enum_value, union_type) ||
        !union_type)
      return false;
  } else {
    if (!schema.enums() ||
        static_cast<size_t>(field_type.index) >= schema.enums()->size()) {
      return false;
    }
    enum_def = schema.enums()->Get(static_cast<uoffset_t>(field_type.index));
    if (!enum_def || !enum_def->values() ||
        value.type() >= enum_def->values()->size())
      return false;
    enum_value = enum_def->values()->Get(value.type());
    if (!enum_value) return false;
    union_type = enum_value->union_type();
    if (!union_type) return false;
  }
  reflection::BaseType union_base_type = reflection::None;
  int32_t object_index = -1;
  if (bfbs) {
    uint8_t base_type = 0;
    if (!bfbs->GetScalarField(union_type, reflection::Type::VT_BASE_TYPE,
                              uint8_t{0}, base_type) ||
        !bfbs->GetScalarField(union_type, reflection::Type::VT_INDEX,
                              int32_t{-1}, object_index) ||
        base_type >= reflection::MaxBaseType)
      return false;
    union_base_type = static_cast<reflection::BaseType>(base_type);
  } else {
    union_base_type = union_type->base_type();
    object_index = union_type->index();
  }
  switch (union_base_type) {
    case reflection::Obj: {
      const reflection::Object* union_object = nullptr;
      if (bfbs) {
        if (!bfbs->GetObjectByIndex(object_index, union_object)) return false;
      } else {
        if (object_index < 0 || !schema.objects() ||
            static_cast<size_t>(object_index) >= schema.objects()->size()) {
          return false;
        }
        union_object =
            schema.objects()->Get(static_cast<uoffset_t>(object_index));
      }
      if (!union_object) return false;
      CopyObjectLayout union_layout;
      if (!GetCopyObjectLayout(*union_object, bfbs, union_layout)) return false;
      if (union_layout.is_struct) {
        bounded::StructView structure;
        return value.AsStruct(static_cast<size_t>(union_layout.bytesize),
                              structure);
      }
      bounded::TableView child;
      return value.AsTable(child) &&
             VerifyBoundedObject(schema, *union_object, child, limits, resize,
                                 level + 1, reject_offset64, bfbs);
    }
    case reflection::String: {
      if (resize) return true;
      bounded::StringView string;
      return value.AsString(string);
    }
    default:
      return false;
  }
}

template <typename T>
static bool VerifyBoundedScalarVector(const bounded::TableView& table,
                                      voffset_t field) {
  bounded::VectorView<T> vector;
  return table.GetScalarVector(field, vector);
}

template <typename T>
static bool VerifyBoundedScalar(const bounded::TableView& table,
                                voffset_t field) {
  T value = T();
  bool present = false;
  return table.GetScalarIfPresentAligned(field, value, present, sizeof(T));
}

template <typename SizeT, typename OffsetT, typename TagFieldOffsetT,
          typename ValueFieldOffsetT>
static bool VerifyBoundedUnionVector(
    const reflection::Schema& schema, const reflection::Field& field,
    const CopyFieldTypeMetadata& field_type, const bounded::TableView& table,
    voffset_t type_field, BoundedReflectionLimits& limits,
    ResizeContext* resize, uoffset_t level, bool reject_offset64,
    const BfbsView* bfbs) {
  bounded::UnionVectorView<BoundedReflectionUnionTag, SizeT, OffsetT> values;
  if (!table.GetUnionVector<BoundedReflectionUnionTag, SizeT, OffsetT,
                            TagFieldOffsetT, ValueFieldOffsetT>(
          type_field, field_type.field_offset, values)) {
    return false;
  }
  for (size_t i = 0; i < values.size(); ++i) {
    size_t location;
    size_t target = 0;
    bool has_value = false;
    bounded::UnionView value;
    if (!values.GetTargetOffset(i, location, target, has_value) ||
        (resize && has_value && !resize->CollectOffset(location, target)) ||
        !values.Get(i, value) ||
        !VerifyBoundedUnion(schema, field, value, limits, resize, level,
                            reject_offset64, bfbs)) {
      return false;
    }
  }
  return true;
}

static bool VerifyBoundedVector(const reflection::Schema& schema,
                                const reflection::Field& field,
                                const CopyFieldTypeMetadata& field_type,
                                const bounded::TableView& table,
                                BoundedReflectionLimits& limits,
                                ResizeContext* resize, uoffset_t level,
                                bool reject_offset64, const BfbsView* bfbs) {
  if (reject_offset64 && field_type.field_offset64) return false;
  bool present = false;
  if (!table.IsFieldAligned(field_type.field_offset, sizeof(uoffset_t),
                            present))
    return false;
  if (!present) return !field_type.required;
  if (resize && !resize->CollectField(table, field_type.field_offset))
    return false;
  if (resize && field_type.element_type != reflection::String &&
      field_type.element_type != reflection::Obj &&
      field_type.element_type != reflection::Union) {
    return true;
  }

  switch (field_type.element_type) {
    case reflection::UType:
    case reflection::Bool:
    case reflection::UByte:
      return VerifyBoundedScalarVector<uint8_t>(table, field_type.field_offset);
    case reflection::Byte:
      return VerifyBoundedScalarVector<int8_t>(table, field_type.field_offset);
    case reflection::Short:
      return VerifyBoundedScalarVector<int16_t>(table, field_type.field_offset);
    case reflection::UShort:
      return VerifyBoundedScalarVector<uint16_t>(table,
                                                 field_type.field_offset);
    case reflection::Int:
      return VerifyBoundedScalarVector<int32_t>(table, field_type.field_offset);
    case reflection::UInt:
      return VerifyBoundedScalarVector<uint32_t>(table,
                                                 field_type.field_offset);
    case reflection::Long:
      return VerifyBoundedScalarVector<int64_t>(table, field_type.field_offset);
    case reflection::ULong:
      return VerifyBoundedScalarVector<uint64_t>(table,
                                                 field_type.field_offset);
    case reflection::Float:
      return VerifyBoundedScalarVector<float>(table, field_type.field_offset);
    case reflection::Double:
      return VerifyBoundedScalarVector<double>(table, field_type.field_offset);
    case reflection::String: {
      bounded::OffsetVectorView<bounded::StringView> strings;
      if (!table.GetStringVector(field_type.field_offset, strings))
        return false;
      for (size_t i = 0; i < strings.size(); ++i) {
        size_t location;
        size_t target;
        bounded::StringView string;
        if (!strings.GetOffsetLocation(i, location) ||
            !strings.GetTargetOffset(i, target) ||
            (resize && !resize->CollectOffset(location, target)) ||
            (!resize && !strings.Get(i, string)))
          return false;
      }
      return true;
    }
    case reflection::Obj: {
      const reflection::Object* element_object = nullptr;
      if (bfbs) {
        if (!bfbs->GetObjectByIndex(field_type.index, element_object))
          return false;
      } else {
        if (field_type.index < 0 || !schema.objects() ||
            static_cast<size_t>(field_type.index) >= schema.objects()->size()) {
          return false;
        }
        element_object =
            schema.objects()->Get(static_cast<uoffset_t>(field_type.index));
      }
      if (!element_object) return false;
      CopyObjectLayout element_layout;
      if (!GetCopyObjectLayout(*element_object, bfbs, element_layout))
        return false;
      if (element_layout.is_struct) {
        bounded::StructVectorView<> structures;
        return table.GetStructVector(
            field_type.field_offset,
            static_cast<size_t>(element_layout.bytesize), structures);
      }
      bounded::OffsetVectorView<bounded::TableView> tables;
      if (!table.GetTableVector(field_type.field_offset, tables)) return false;
      for (size_t i = 0; i < tables.size(); ++i) {
        size_t location;
        size_t target;
        bounded::TableView child;
        if (!tables.GetOffsetLocation(i, location) ||
            !tables.GetTargetOffset(i, target) ||
            (resize && !resize->CollectOffset(location, target)) ||
            !tables.Get(i, child) ||
            !VerifyBoundedObject(schema, *element_object, child, limits, resize,
                                 level + 1, reject_offset64, bfbs))
          return false;
      }
      return true;
    }
    case reflection::Union: {
      if (field_type.field_offset < sizeof(voffset_t)) return false;
      const voffset_t type_field =
          static_cast<voffset_t>(field_type.field_offset - sizeof(voffset_t));
      bool types_present = false;
      bool values_present = false;
      if (!table.IsFieldAligned(type_field, sizeof(uoffset_t), types_present) ||
          !table.IsFieldAligned(field_type.field_offset, sizeof(uoffset_t),
                                values_present))
        return false;
      if (!types_present || !values_present)
        return !types_present && !values_present && !field_type.required;
      if (field_type.field_offset64) {
        return VerifyBoundedUnionVector<uoffset64_t, uoffset64_t, uoffset64_t,
                                        uoffset64_t>(
            schema, field, field_type, table, type_field, limits, resize, level,
            reject_offset64, bfbs);
      }
      return VerifyBoundedUnionVector<uoffset_t, uoffset_t, uoffset_t,
                                      uoffset_t>(
          schema, field, field_type, table, type_field, limits, resize, level,
          reject_offset64, bfbs);
    }
    default:
      return false;
  }
}

static bool VerifyBoundedObject(const reflection::Schema& schema,
                                const reflection::Object& object,
                                const bounded::TableView& table,
                                BoundedReflectionLimits& limits,
                                ResizeContext* resize, uoffset_t level,
                                bool reject_offset64, const BfbsView* bfbs) {
  if (!table.valid() || level >= limits.max_depth) return false;
  if (resize) {
    bool first;
    if (!resize->CollectTable(table, first)) return false;
    if (!first) return true;
    // Every table field points forward. If the insertion point is at or
    // before this table, only its vtable offset can straddle the insertion.
    if (!resize->MustVisitFields(table)) return true;
  }
  if (limits.visited_tables >= limits.max_tables) return false;
  size_t field_count = 0;
  const auto fields = bfbs ? nullptr : object.fields();
  if (bfbs) {
    if (!bfbs->GetTableVectorSize(&object, reflection::Object::VT_FIELDS,
                                  field_count)) {
      return false;
    }
  } else {
    if (!fields) return false;
    field_count = fields->size();
  }
  ++limits.visited_tables;

  for (size_t i = 0; i < field_count; ++i) {
    const reflection::Field* field = nullptr;
    if (bfbs) {
      if (!bfbs->GetObjectFieldByIndex(&object, i, field)) return false;
    } else {
      field = fields->Get(static_cast<uoffset_t>(i));
    }
    CopyFieldTypeMetadata field_type;
    if (!field || !GetCopyFieldTypeMetadata(*field, bfbs, field_type))
      return false;
    if (reject_offset64 && field_type.field_offset64) return false;
    const voffset_t offset = field_type.field_offset;
    if (resize && field_type.base_type <= reflection::Double) continue;
    switch (field_type.base_type) {
      case reflection::UType: {
        if (!VerifyBoundedScalar<uint8_t>(table, offset)) return false;
        break;
      }
      case reflection::Bool:
      case reflection::Byte:
      case reflection::UByte: {
        if (!VerifyBoundedScalar<int8_t>(table, offset)) return false;
        break;
      }
      case reflection::Short:
      case reflection::UShort: {
        if (!VerifyBoundedScalar<uint16_t>(table, offset)) return false;
        break;
      }
      case reflection::Int:
      case reflection::UInt: {
        if (!VerifyBoundedScalar<uint32_t>(table, offset)) return false;
        break;
      }
      case reflection::Long:
      case reflection::ULong: {
        if (!VerifyBoundedScalar<uint64_t>(table, offset)) return false;
        break;
      }
      case reflection::Float: {
        if (!VerifyBoundedScalar<float>(table, offset)) return false;
        break;
      }
      case reflection::Double: {
        if (!VerifyBoundedScalar<double>(table, offset)) return false;
        break;
      }
      case reflection::String: {
        bool present = false;
        if (!table.IsFieldAligned(offset, sizeof(uoffset_t), present))
          return false;
        if (!present) {
          if (field_type.required) return false;
          break;
        }
        if (resize) {
          if (!resize->CollectField(table, offset)) return false;
        } else {
          bounded::StringView string;
          if (!(field_type.field_offset64 ? table.GetString64(offset, string)
                                          : table.GetString(offset, string))) {
            return false;
          }
        }
        break;
      }
      case reflection::Vector:
        if (!VerifyBoundedVector(schema, *field, field_type, table, limits,
                                 resize, level, reject_offset64, bfbs))
          return false;
        break;
      case reflection::Obj: {
        const reflection::Object* child_object = nullptr;
        if (bfbs) {
          if (!bfbs->GetObjectByIndex(field_type.index, child_object))
            return false;
        } else {
          if (field_type.index < 0 || !schema.objects() ||
              static_cast<size_t>(field_type.index) >=
                  schema.objects()->size()) {
            return false;
          }
          child_object =
              schema.objects()->Get(static_cast<uoffset_t>(field_type.index));
        }
        if (!child_object) return false;
        CopyObjectLayout child_layout;
        if (!GetCopyObjectLayout(*child_object, bfbs, child_layout))
          return false;
        bool present = false;
        if (!table.IsFieldAligned(
                offset,
                child_layout.is_struct
                    ? static_cast<size_t>(child_layout.minalign)
                    : sizeof(uoffset_t),
                present))
          return false;
        if (!present) {
          if (field_type.required) return false;
          break;
        }
        if (child_layout.is_struct) {
          bounded::StructView structure;
          if (!table.GetStruct(offset,
                               static_cast<size_t>(child_layout.bytesize),
                               structure))
            return false;
        } else {
          bounded::TableView child;
          if (!(field_type.field_offset64 ? table.GetTable64(offset, child)
                                          : table.GetTable(offset, child)) ||
              (resize && !resize->CollectField(table, offset)) ||
              !VerifyBoundedObject(schema, *child_object, child, limits, resize,
                                   level + 1, reject_offset64, bfbs))
            return false;
        }
        break;
      }
      case reflection::Union: {
        if (offset < sizeof(voffset_t)) return false;
        const voffset_t type_field =
            static_cast<voffset_t>(offset - sizeof(voffset_t));
        bounded::UnionView value;
        bool type_present = false;
        bool value_present = false;
        if (!table.IsFieldAligned(type_field, sizeof(uint8_t), type_present) ||
            !table.IsFieldAligned(offset,
                                  field_type.field_offset64
                                      ? sizeof(uoffset64_t)
                                      : sizeof(uoffset_t),
                                  value_present) ||
            !(field_type.field_offset64
                  ? table.GetUnion<BoundedReflectionUnionTag, uoffset64_t>(
                        type_field, offset, value)
                  : table.GetUnion<BoundedReflectionUnionTag>(type_field,
                                                              offset, value)) ||
            (resize && value.has_value() &&
             !resize->CollectField(table, offset)) ||
            !VerifyBoundedUnion(schema, *field, value, limits, resize, level,
                                reject_offset64, bfbs))
          return false;
        break;
      }
      case reflection::None:
      default:
        return false;
    }
  }
  return true;
}

}  // namespace

int64_t GetAnyValueI(reflection::BaseType type, const uint8_t* data) {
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
    case reflection::Float:  return FLATBUFFERS_GET(float);
    case reflection::Double: return FLATBUFFERS_GET(double);
    case reflection::String: {
      auto s = reinterpret_cast<const String *>(ReadScalar<uoffset_t>(data) +
                                                data);
      return s ? StringToInt(s->c_str()) : 0;
    }
    default: return 0;  // Tables & vectors do not make sense.
  }
  #undef FLATBUFFERS_GET
  // clang-format on
}

double GetAnyValueF(reflection::BaseType type, const uint8_t* data) {
  switch (type) {
    case reflection::Float:
      return static_cast<double>(ReadScalar<float>(data));
    case reflection::Double:
      return ReadScalar<double>(data);
    case reflection::String: {
      auto s =
          reinterpret_cast<const String*>(ReadScalar<uoffset_t>(data) + data);
      if (s) {
        double d;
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

std::string GetAnyValueS(reflection::BaseType type, const uint8_t* data,
                         const reflection::Schema* schema, int type_index) {
  switch (type) {
    case reflection::Float:
    case reflection::Double:
      return NumToString(GetAnyValueF(type, data));
    case reflection::String: {
      auto s =
          reinterpret_cast<const String*>(ReadScalar<uoffset_t>(data) + data);
      return s ? s->c_str() : "";
    }
    case reflection::Obj:
      if (schema) {
        // Convert the table to a string. This is mostly for debugging purposes,
        // and does NOT promise to be JSON compliant.
        // Also prefixes the type.
        auto& objectdef = *schema->objects()->Get(type_index);
        auto s = objectdef.name()->str();
        if (objectdef.is_struct()) {
          s += "(struct)";  // TODO: implement this as well.
        } else {
          auto table_field = reinterpret_cast<const Table*>(
              ReadScalar<uoffset_t>(data) + data);
          s += " { ";
          auto fielddefs = objectdef.fields();
          for (auto it = fielddefs->begin(); it != fielddefs->end(); ++it) {
            auto& fielddef = **it;
            if (!table_field->CheckField(fielddef.offset())) continue;
            auto val = GetAnyFieldS(*table_field, fielddef, schema);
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

void ForAllFields(const reflection::Object* object, bool reverse,
                  std::function<void(const reflection::Field*)> func) {
  std::vector<uint32_t> field_to_id_map;
  field_to_id_map.resize(object->fields()->size());

  // Create the mapping of field ID to the index into the vector.
  for (uint32_t i = 0; i < object->fields()->size(); ++i) {
    auto field = object->fields()->Get(i);
    field_to_id_map[field->id()] = i;
  }

  for (size_t i = 0; i < field_to_id_map.size(); ++i) {
    func(object->fields()->Get(
        field_to_id_map[reverse ? field_to_id_map.size() - (i + 1) : i]));
  }
}

void SetAnyValueI(reflection::BaseType type, uint8_t* data, int64_t val) {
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
  switch (type) {
    case reflection::Float:
      WriteScalar(data, static_cast<float>(val));
      break;
    case reflection::Double:
      WriteScalar(data, val);
      break;
    // TODO: support strings.
    default:
      SetAnyValueI(type, data, static_cast<int64_t>(val));
      break;
  }
}

void SetAnyValueS(reflection::BaseType type, uint8_t* data, const char* val) {
  switch (type) {
    case reflection::Float:
    case reflection::Double: {
      double d;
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
ResizeContext::Bitmap::Bitmap(size_t bit_count)
    : bit_count_(bit_count), local_(), dynamic_() {
  const size_t bytes = bit_count / 8 + (bit_count % 8 != 0);
  if (bytes > local_.size()) dynamic_.assign(bytes, 0);
}

bool ResizeContext::Bitmap::Claim(size_t offset, bool& first) {
  if (offset >= bit_count_) return false;
  const size_t index = offset / 8;
  const uint8_t mask = static_cast<uint8_t>(1u << (offset % 8));
  if (index > static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)())) {
    return false;
  }
  if (dynamic_.empty()) {
    if (index >= local_.size()) return false;
    auto byte = std::next(local_.begin(), static_cast<ptrdiff_t>(index));
    first = (*byte & mask) == 0;
    *byte = static_cast<uint8_t>(*byte | mask);
  } else {
    if (index >= dynamic_.size()) return false;
    auto byte = std::next(dynamic_.begin(), static_cast<ptrdiff_t>(index));
    first = (*byte & mask) == 0;
    *byte = static_cast<uint8_t>(*byte | mask);
  }
  return true;
}

int ResizeContext::RoundDelta(int delta) {
  const int64_t mask = static_cast<int64_t>(sizeof(largest_scalar_t) - 1);
  const int64_t rounded = (static_cast<int64_t>(delta) + mask) & ~mask;
  if (rounded > (std::numeric_limits<int>::max)() ||
      rounded < (std::numeric_limits<int>::min)()) {
    return kInvalidDelta;
  }
  return static_cast<int>(rounded);
}

ResizeContext::ResizeContext(const reflection::Schema& schema, uoffset_t start,
                             int delta, std::vector<uint8_t>* flatbuf)
    : schema_(schema),
      start_(start),
      delta_(RoundDelta(delta)),
      buf_(*flatbuf),
      input_(flatbuf->data(), flatbuf->size()),
      seen_(flatbuf->size()),
      seen_tables_(flatbuf->size()),
      inline_changes_(),
      inline_change_count_(0),
      valid_(delta_ != kInvalidDelta) {}

bool ResizeContext::Prepare(const reflection::Object* root_table) {
  if (!valid_ || start_ > buf_.size() ||
      buf_.size() >
          static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)())) {
    return false;
  }
  if (!delta_) return true;
  const size_t max_buffer_size =
      static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)());
  if ((delta_ > 0 &&
       (buf_.size() > (std::numeric_limits<size_t>::max)() -
                          static_cast<size_t>(delta_) ||
        buf_.size() > max_buffer_size - static_cast<size_t>(delta_))) ||
      (delta_ < 0 &&
       static_cast<size_t>(-static_cast<int64_t>(delta_)) > start_)) {
    return false;
  }

  const reflection::Object* root_def =
      root_table ? root_table : schema_.root_table();
  bounded::TableView root;
  size_t root_offset;
  if (!root_def || !input_.GetRoot(root) || !root.GetTableOffset(root_offset) ||
      !CollectOffset(0, root_offset)) {
    return false;
  }
  BoundedReflectionLimits limits(64, 1000000);
  return VerifyBoundedObject(schema_, *root_def, root, limits, this, 0);
}

bool ResizeContext::CollectTable(const bounded::TableView& table, bool& first) {
  size_t table_offset;
  size_t vtable_offset;
  if (!table.GetTableOffset(table_offset) ||
      !table.GetVTableOffset(vtable_offset) ||
      !seen_tables_.Claim(table_offset, first)) {
    return false;
  }
  return !first || RecordVTableOffset(table_offset, vtable_offset);
}

bool ResizeContext::MustVisitFields(const bounded::TableView& table) const {
  size_t table_offset;
  return table.GetTableOffset(table_offset) && table_offset < start_;
}

bool ResizeContext::CollectField(const bounded::TableView& table,
                                 voffset_t field) {
  size_t location;
  size_t target;
  bool present;
  if (!table.GetTargetOffset(field, location, target, present)) return false;
  return !present || CollectOffset(location, target);
}

bool ResizeContext::CollectOffset(size_t location, size_t target) {
  bool first;
  if (!input_.Contains(location, sizeof(uoffset_t)) ||
      target >= input_.size() || target < location ||
      !seen_.Claim(location, first)) {
    return false;
  }
  if (!first || location > start_ || target < start_) return true;
  const size_t relative = target - location;
  if (relative > (std::numeric_limits<uoffset_t>::max)()) return false;
  const int64_t updated =
      static_cast<int64_t>(relative) + static_cast<int64_t>(delta_);
  if (updated < 0 || updated > (std::numeric_limits<uoffset_t>::max)()) {
    return false;
  }
  Change change = {location, false, static_cast<uoffset_t>(updated), 0};
  AddChange(change);
  return true;
}

bool ResizeContext::RecordVTableOffset(size_t table, size_t vtable) {
  bool first;
  if (!input_.Contains(table, sizeof(soffset_t)) || vtable >= input_.size() ||
      !seen_.Claim(table, first)) {
    return false;
  }
  const bool crosses_start = (table <= start_ && start_ <= vtable) ||
                             (vtable <= start_ && start_ <= table);
  if (!first || !crosses_start) return true;

  const int64_t old_value = table >= vtable
                                ? static_cast<int64_t>(table - vtable)
                                : -static_cast<int64_t>(vtable - table);
  const int64_t updated = old_value - static_cast<int64_t>(delta_);
  if (updated < (std::numeric_limits<soffset_t>::min)() ||
      updated > (std::numeric_limits<soffset_t>::max)()) {
    return false;
  }
  Change change = {table, true, 0, static_cast<soffset_t>(updated)};
  AddChange(change);
  return true;
}

void ResizeContext::AddChange(const Change& change) {
  if (inline_change_count_ < inline_changes_.size()) {
    inline_changes_[inline_change_count_++] = change;
  } else {
    overflow_changes_.push_back(change);
  }
}

bool ResizeContext::ApplyChange(const Change& change,
                                const bounded::MutableBufferView& output) {
  if (change.is_signed) {
    return output.Write(change.location, change.signed_value);
  }
  return output.Write(change.location, change.unsigned_value);
}

bool ResizeContext::Apply() {
  if (!valid_) return false;
  if (!delta_) return true;
  const bounded::MutableBufferView output(buf_.data(), buf_.size());
  // Check every recorded scalar extent before the first mutation.
  for (size_t i = 0; i < inline_change_count_; ++i) {
    const size_t width =
        inline_changes_[i].is_signed ? sizeof(soffset_t) : sizeof(uoffset_t);
    if (!output.CanWrite(inline_changes_[i].location, width)) return false;
  }
  for (size_t i = 0; i < overflow_changes_.size(); ++i) {
    const size_t width =
        overflow_changes_[i].is_signed ? sizeof(soffset_t) : sizeof(uoffset_t);
    if (!output.CanWrite(overflow_changes_[i].location, width)) return false;
  }
  for (size_t i = 0; i < inline_change_count_; ++i) {
    if (!ApplyChange(inline_changes_[i], output)) return false;
  }
  for (size_t i = 0; i < overflow_changes_.size(); ++i) {
    if (!ApplyChange(overflow_changes_[i], output)) return false;
  }
  if (delta_ > 0) {
    buf_.insert(std::next(buf_.begin(), static_cast<ptrdiff_t>(start_)),
                static_cast<size_t>(delta_), 0);
  } else {
    const size_t erase_start =
        static_cast<size_t>(static_cast<int64_t>(start_) + delta_);
    buf_.erase(std::next(buf_.begin(), static_cast<ptrdiff_t>(erase_start)),
               std::next(buf_.begin(), static_cast<ptrdiff_t>(start_)));
  }
  return true;
}

bool TrySetString(const reflection::Schema& schema, const std::string& val,
                  const String* str, std::vector<uint8_t>* flatbuf,
                  const reflection::Object* root_table) {
  if (!str || !flatbuf) return false;
  const bounded::BufferView input(flatbuf->data(), flatbuf->size());
  size_t str_start;
  bounded::StringView bounded_string;
  if (!input.OffsetOf(reinterpret_cast<const uint8_t*>(str), sizeof(uoffset_t),
                      str_start) ||
      str_start % sizeof(uoffset_t) != 0 ||
      !input.GetStringAt(str_start, bounded_string)) {
    return false;
  }
  const size_t old_size = bounded_string.size();
  const size_t max_delta =
      static_cast<size_t>((std::numeric_limits<int>::max)()) -
      (sizeof(largest_scalar_t) - 1);
  if (val.size() > max_delta || old_size > max_delta ||
      str_start > (std::numeric_limits<uoffset_t>::max)() - sizeof(uoffset_t)) {
    return false;
  }
  const size_t start = str_start + sizeof(uoffset_t);
  const int delta = static_cast<int>(val.size()) - static_cast<int>(old_size);
  if (delta && !bounded::MutableBufferView(flatbuf->data(), flatbuf->size())
                    .CanWrite(str_start, sizeof(uoffset_t))) {
    return false;
  }
  if (delta) {
    ResizeContext ctx(schema, static_cast<uoffset_t>(start), delta, flatbuf);
    if (!ctx.Prepare(root_table)) return false;
    size_t resized_buffer_size = flatbuf->size();
    if (ctx.delta() > 0) {
      const size_t growth = static_cast<size_t>(ctx.delta());
      if (growth > (std::numeric_limits<size_t>::max)() - resized_buffer_size) {
        return false;
      }
      resized_buffer_size += growth;
    } else if (ctx.delta() < 0) {
      const size_t shrink =
          static_cast<size_t>(-static_cast<int64_t>(ctx.delta()));
      if (shrink > resized_buffer_size) return false;
      resized_buffer_size -= shrink;
    }
    const size_t replacement_size = val.size() + 1;
    if (start > resized_buffer_size ||
        replacement_size > resized_buffer_size - start) {
      return false;
    }
    // Clear the old string, since we do not want parts of it remaining.
    std::fill_n(std::next(flatbuf->begin(), static_cast<ptrdiff_t>(start)),
                old_size, uint8_t(0));
    if (!ctx.Apply()) return false;
    // Set the new length through the checked mutable extent.
    if (!bounded::MutableBufferView(flatbuf->data(), flatbuf->size())
             .Write(str_start, static_cast<uoffset_t>(val.size()))) {
      return false;
    }
  }
  const bounded::BufferView replacement(
      reinterpret_cast<const uint8_t*>(val.c_str()), val.size() + 1);
  if (!bounded::MutableBufferView(flatbuf->data(), flatbuf->size())
           .CopyFrom(start, replacement, 0, val.size() + 1)) {
    return false;
  }
  return true;
}

void SetString(const reflection::Schema& schema, const std::string& val,
               const String* str, std::vector<uint8_t>* flatbuf,
               const reflection::Object* root_table) {
  static_cast<void>(TrySetString(schema, val, str, flatbuf, root_table));
}

uint8_t* ResizeAnyVector(const reflection::Schema& schema, uoffset_t newsize,
                         const VectorOfAny* vec, uoffset_t num_elems,
                         uoffset_t elem_size, std::vector<uint8_t>* flatbuf,
                         const reflection::Object* root_table) {
  if (!flatbuf || !vec || !elem_size ||
      newsize > static_cast<uoffset_t>((std::numeric_limits<int>::max)()) ||
      num_elems > static_cast<uoffset_t>((std::numeric_limits<int>::max)()) ||
      elem_size > static_cast<uoffset_t>((std::numeric_limits<int>::max)())) {
    return nullptr;
  }
  const bounded::BufferView input(flatbuf->data(), flatbuf->size());
  size_t vec_start;
  uoffset_t encoded_count;
  if (!input.OffsetOf(reinterpret_cast<const uint8_t*>(vec), sizeof(uoffset_t),
                      vec_start) ||
      vec_start % sizeof(uoffset_t) != 0 ||
      !input.Read(vec_start, encoded_count) || encoded_count != num_elems) {
    return nullptr;
  }
  const size_t elements_start = vec_start + sizeof(uoffset_t);
  if (num_elems > (std::numeric_limits<size_t>::max)() / elem_size ||
      !input.Contains(elements_start,
                      static_cast<size_t>(num_elems) * elem_size) ||
      !bounded::MutableBufferView(flatbuf->data(), flatbuf->size())
           .CanWrite(vec_start, sizeof(uoffset_t))) {
    return nullptr;
  }
  const int delta_elem =
      static_cast<int>(newsize) - static_cast<int>(num_elems);
  const int64_t delta_bytes_wide =
      static_cast<int64_t>(delta_elem) * static_cast<int64_t>(elem_size);
  if (delta_bytes_wide > (std::numeric_limits<int>::max)() ||
      delta_bytes_wide < (std::numeric_limits<int>::min)()) {
    return nullptr;
  }
  const int delta_bytes = static_cast<int>(delta_bytes_wide);
  const size_t start =
      elements_start + static_cast<size_t>(num_elems) * elem_size;
  if (start > (std::numeric_limits<uoffset_t>::max)()) return nullptr;
  if (static_cast<size_t>(newsize) >
      (std::numeric_limits<size_t>::max)() / static_cast<size_t>(elem_size)) {
    return nullptr;
  }
  if (delta_bytes) {
    ResizeContext ctx(schema, static_cast<uoffset_t>(start), delta_bytes,
                      flatbuf);
    if (!ctx.Prepare(root_table)) return nullptr;
    const size_t new_bytes = static_cast<size_t>(newsize) * elem_size;
    size_t resized_buffer_size = flatbuf->size();
    if (ctx.delta() > 0) {
      const size_t growth = static_cast<size_t>(ctx.delta());
      if (growth > (std::numeric_limits<size_t>::max)() - resized_buffer_size) {
        return nullptr;
      }
      resized_buffer_size += growth;
    } else if (ctx.delta() < 0) {
      const size_t shrink =
          static_cast<size_t>(-static_cast<int64_t>(ctx.delta()));
      if (shrink > resized_buffer_size) return nullptr;
      resized_buffer_size -= shrink;
    }
    if (elements_start > resized_buffer_size ||
        new_bytes > resized_buffer_size - elements_start) {
      return nullptr;
    }
    if (delta_elem < 0) {
      // Clear elements we are throwing away, since some might remain in the
      // buffer.
      const size_t size_clear = static_cast<size_t>(-delta_elem) * elem_size;
      std::fill_n(std::next(flatbuf->begin(),
                            static_cast<ptrdiff_t>(start - size_clear)),
                  size_clear, uint8_t(0));
    }
    if (!ctx.Apply()) return nullptr;
    if (!bounded::MutableBufferView(flatbuf->data(), flatbuf->size())
             .Write(vec_start, newsize)) {
      return nullptr;
    }
    // Set new elements to 0.. this can be overwritten by the caller.
    if (delta_elem > 0) {
      std::fill_n(std::next(flatbuf->begin(), static_cast<ptrdiff_t>(start)),
                  static_cast<size_t>(delta_elem) * elem_size, uint8_t(0));
    }
  }
  if (start > flatbuf->size() ||
      start > static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)())) {
    return nullptr;
  }
  return std::next(flatbuf->data(), static_cast<ptrdiff_t>(start));
}

const uint8_t* AddFlatBuffer(std::vector<uint8_t>& flatbuf,
                             const uint8_t* newbuf, size_t newlen) {
  // Align to sizeof(uoffset_t) past sizeof(largest_scalar_t) since we're
  // going to chop off the root offset.
  if (!newbuf || newlen < sizeof(uoffset_t)) return nullptr;
  const bounded::BufferView input(newbuf, newlen);
  uoffset_t root = 0;
  if (!input.Read(0, root) || root < sizeof(uoffset_t) || root >= newlen ||
      newlen - root < sizeof(soffset_t)) {
    return nullptr;
  }
  const size_t payload_offset = sizeof(uoffset_t);
  const size_t payload_size = newlen - payload_offset;
  if (payload_size >
      static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)())) {
    return nullptr;
  }
  const uint8_t* payload = nullptr;
  if (!input.GetSpan(payload_offset, payload_size, payload)) return nullptr;
  const uint8_t* payload_end =
      std::next(payload, static_cast<ptrdiff_t>(payload_size));
  const size_t root_offset = static_cast<size_t>(root - sizeof(uoffset_t));
  const size_t max_uoffset =
      static_cast<size_t>((std::numeric_limits<uoffset_t>::max)());
  const size_t max_pointer_offset =
      static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)());
  size_t insertion_point = flatbuf.size();
  while ((insertion_point & (sizeof(uoffset_t) - 1)) ||
         !(insertion_point & (sizeof(largest_scalar_t) - 1))) {
    if (insertion_point == (std::numeric_limits<size_t>::max)()) {
      return nullptr;
    }
    ++insertion_point;
  }
  if (insertion_point > max_uoffset ||
      root_offset > max_uoffset - insertion_point ||
      insertion_point > max_pointer_offset ||
      payload_size > max_pointer_offset - insertion_point ||
      payload_size > (std::numeric_limits<size_t>::max)() - insertion_point) {
    return nullptr;
  }
  while (flatbuf.size() < insertion_point) flatbuf.push_back(0);
  // Insert the entire FlatBuffer minus the root pointer.
  flatbuf.insert(flatbuf.end(), payload, payload_end);
  uint8_t* root_data = nullptr;
  if (!bounded::MutableBufferView(flatbuf.data(), flatbuf.size())
           .GetSpan(insertion_point + root_offset, sizeof(soffset_t),
                    root_data)) {
    return nullptr;
  }
  return root_data;
}

namespace {

static Offset<const Table*> CopyBoundedTable(
    FlatBufferBuilder& fbb, const reflection::Schema& schema,
    const reflection::Object& objectdef, const bounded::TableView& table,
    bool use_string_pooling, const BfbsView* bfbs = nullptr);

static const reflection::Object* CopySchemaObject(
    const reflection::Schema& schema, const BfbsView* bfbs, int32_t index) {
  if (index < 0) return nullptr;
  if (bfbs) {
    const reflection::Object* object = nullptr;
    return bfbs->GetObjectByIndex(index, object) ? object : nullptr;
  }
  if (!schema.objects() ||
      static_cast<size_t>(index) >= schema.objects()->size()) {
    return nullptr;
  }
  return schema.objects()->Get(static_cast<uoffset_t>(index));
}

static const reflection::Enum* CopySchemaEnum(const reflection::Schema& schema,
                                              const BfbsView* bfbs,
                                              int32_t index) {
  if (index < 0) return nullptr;
  if (bfbs) {
    const reflection::Enum* enum_def = nullptr;
    return bfbs->GetEnumByIndex(index, enum_def) ? enum_def : nullptr;
  }
  if (!schema.enums() || static_cast<size_t>(index) >= schema.enums()->size()) {
    return nullptr;
  }
  return schema.enums()->Get(static_cast<uoffset_t>(index));
}

static bool GetCopyFieldTypeMetadata(const reflection::Field& field,
                                     const BfbsView* bfbs,
                                     CopyFieldTypeMetadata& metadata) {
  if (bfbs) {
    return bfbs->GetFieldTypeMetadata(
               &field, metadata.field_offset, metadata.field_offset64,
               metadata.base_type, metadata.element_type, metadata.index) &&
           bfbs->GetScalarField(&field, reflection::Field::VT_REQUIRED, false,
                                metadata.required);
  }
  const reflection::Type* type = field.type();
  if (!type) return false;
  metadata.field_offset = field.offset();
  metadata.field_offset64 = field.offset64();
  metadata.base_type = type->base_type();
  metadata.element_type = type->element();
  metadata.index = type->index();
  metadata.required = field.required();
  return metadata.base_type < reflection::MaxBaseType &&
         metadata.element_type < reflection::MaxBaseType &&
         metadata.index >= -1;
}

static bool GetCopyObjectLayout(const reflection::Object& object,
                                const BfbsView* bfbs,
                                CopyObjectLayout& layout) {
  if (bfbs) {
    return bfbs->GetScalarField(&object, reflection::Object::VT_IS_STRUCT,
                                false, layout.is_struct) &&
           bfbs->GetScalarField(&object, reflection::Object::VT_BYTESIZE,
                                uint32_t{0}, layout.bytesize) &&
           bfbs->GetScalarField(&object, reflection::Object::VT_MINALIGN,
                                uint32_t{1}, layout.minalign);
  }
  layout.is_struct = object.is_struct();
  layout.bytesize = object.bytesize();
  layout.minalign = object.minalign();
  return true;
}

static bool CopyBoundedInline(FlatBufferBuilder& fbb, voffset_t field_offset,
                              const bounded::TableView& table, size_t align,
                              size_t size) {
  bounded::StructView structure;
  const uint8_t* data = nullptr;
  if (!table.GetStruct(field_offset, size, structure) ||
      !structure.GetSpan(data)) {
    return false;
  }
  fbb.Align(align);
  fbb.PushBytes(data, size);
  fbb.TrackField(field_offset, fbb.GetSize());
  return true;
}

template <typename T>
static bool CopyBoundedScalar(FlatBufferBuilder& fbb, voffset_t field_offset,
                              const bounded::TableView& table) {
  T value{};
  bool present = false;
  if (!table.GetScalarIfPresent(field_offset, value, present)) return false;
  if (!present) return true;
  // Use a sentinel default distinct from the copied value. This makes the
  // builder preserve fields that were explicitly present with their schema
  // default, matching CopyInline's presence semantics.
  const T sentinel =
      value == static_cast<T>(0) ? static_cast<T>(1) : static_cast<T>(0);
  fbb.AddElement(field_offset, value, sentinel);
  return true;
}

template <typename T, typename SizeT>
static bool GetBoundedScalarVector(voffset_t field_offset,
                                   const bounded::TableView& table,
                                   bounded::VectorView<T, SizeT>& values);

template <typename T>
static bool GetBoundedScalarVector(voffset_t field_offset,
                                   const bounded::TableView& table,
                                   bounded::VectorView<T, uoffset_t>& values) {
  return table.GetScalarVector(field_offset, values);
}

template <typename T>
static bool GetBoundedScalarVector(
    voffset_t field_offset, const bounded::TableView& table,
    bounded::VectorView<T, uoffset64_t>& values) {
  return table.GetScalarVector64(field_offset, values);
}

template <typename T, typename SizeT>
static bool CopyBoundedScalarVector(FlatBufferBuilder& fbb,
                                    voffset_t field_offset,
                                    const bounded::TableView& table,
                                    uoffset_t& offset) {
  bounded::VectorView<T, SizeT> values;
  if (!GetBoundedScalarVector(field_offset, table, values)) return false;
  if (values.size() > (std::numeric_limits<size_t>::max)() / sizeof(T))
    return false;
  const size_t byte_length = values.size() * sizeof(T);
  uint8_t* output_data = nullptr;
  offset = fbb.CreateUninitializedVector(values.size(), sizeof(T), AlignOf<T>(),
                                         &output_data);
  if (!offset) return false;
  const bounded::MutableBufferView output(output_data, byte_length);
  for (size_t i = 0; i < values.size(); ++i) {
    T value{};
    if (!values.Get(i, value) || !output.Write(i * sizeof(T), value))
      return false;
  }
  return true;
}

static bool CopyBoundedUnionValue(FlatBufferBuilder& fbb,
                                  const reflection::Schema& schema,
                                  const CopyFieldTypeMetadata& field_type,
                                  const bounded::UnionView& value,
                                  bool use_string_pooling, uoffset_t& offset,
                                  const BfbsView* bfbs) {
  if (!value.has_value()) {
    offset = 0;
    return true;
  }
  const auto enum_def = CopySchemaEnum(schema, bfbs, field_type.index);
  if (!enum_def || (!bfbs && !enum_def->values())) return false;
  const reflection::EnumVal* enum_value = nullptr;
  const reflection::Type* union_type = nullptr;
  reflection::BaseType union_base_type = reflection::None;
  int32_t object_index = -1;
  if (bfbs) {
    if (!bfbs->FindEnumValueByValue(
            enum_def, static_cast<uint8_t>(value.type()), enum_value)) {
      return false;
    }
    uint8_t base_type = 0;
    if (!enum_value || !bfbs->GetEnumValueUnionType(enum_value, union_type) ||
        !union_type ||
        !bfbs->GetScalarField(union_type, reflection::Type::VT_BASE_TYPE,
                              uint8_t{0}, base_type) ||
        !bfbs->GetScalarField(union_type, reflection::Type::VT_INDEX,
                              int32_t{-1}, object_index) ||
        base_type >= reflection::MaxBaseType) {
      return false;
    }
    union_base_type = static_cast<reflection::BaseType>(base_type);
  } else {
    enum_value =
        enum_def->values()->LookupByKey(static_cast<uint8_t>(value.type()));
    if (!enum_value || !enum_value->union_type()) return false;
    union_type = enum_value->union_type();
    union_base_type = union_type->base_type();
    object_index = union_type->index();
  }
  switch (union_base_type) {
    case reflection::String: {
      bounded::StringView string;
      const char* data = nullptr;
      size_t size = 0;
      if (!value.AsString(string) || !string.GetSpan(data, size)) return false;
      offset = use_string_pooling ? fbb.CreateSharedString(data, size).o
                                  : fbb.CreateString(data, size).o;
      return offset != 0;
    }
    case reflection::Obj: {
      const auto object = CopySchemaObject(schema, bfbs, object_index);
      CopyObjectLayout object_layout;
      if (!object || !GetCopyObjectLayout(*object, bfbs, object_layout) ||
          object_layout.is_struct)
        return false;
      bounded::TableView child;
      if (!value.AsTable(child)) return false;
      offset = CopyBoundedTable(fbb, schema, *object, child, use_string_pooling,
                                bfbs)
                   .o;
      return offset != 0;
    }
    default:
      return false;
  }
}

template <typename OffsetT>
static bool CopyBoundedStringVector(FlatBufferBuilder& fbb,
                                    const CopyFieldTypeMetadata& field_type,
                                    const bounded::TableView& table,
                                    bool use_string_pooling,
                                    uoffset_t& offset) {
  bounded::OffsetVectorView<bounded::StringView, OffsetT> values;
  const bool valid =
      field_type.field_offset64
          ? table.GetStringVector64(field_type.field_offset, values)
          : table.GetStringVector(field_type.field_offset, values);
  if (!valid) return false;
  std::vector<Offset<String>> copied;
  copied.reserve(values.size());
  for (size_t i = 0; i < values.size(); ++i) {
    bounded::StringView value;
    const char* data = nullptr;
    size_t size = 0;
    if (!values.Get(i, value) || !value.GetSpan(data, size)) return false;
    copied.push_back(use_string_pooling ? fbb.CreateSharedString(data, size)
                                        : fbb.CreateString(data, size));
  }
  offset = fbb.CreateVector(copied).o;
  return offset != 0;
}

template <typename OffsetT>
static bool CopyBoundedTableVector(FlatBufferBuilder& fbb,
                                   const reflection::Schema& schema,
                                   const CopyFieldTypeMetadata& field_type,
                                   const reflection::Object& element_object,
                                   const bounded::TableView& table,
                                   bool use_string_pooling, uoffset_t& offset,
                                   const BfbsView* bfbs) {
  bounded::OffsetVectorView<bounded::TableView, OffsetT> values;
  const bool valid =
      field_type.field_offset64
          ? table.GetTableVector64(field_type.field_offset, values)
          : table.GetTableVector(field_type.field_offset, values);
  if (!valid) return false;
  std::vector<Offset<const Table*>> copied;
  copied.reserve(values.size());
  for (size_t i = 0; i < values.size(); ++i) {
    bounded::TableView value;
    if (!values.Get(i, value)) return false;
    const auto copied_table = CopyBoundedTable(fbb, schema, element_object,
                                               value, use_string_pooling, bfbs);
    if (!copied_table.o) return false;
    copied.push_back(copied_table);
  }
  offset = fbb.CreateVector(copied).o;
  return offset != 0;
}

template <typename SizeT>
static bool CopyBoundedStructVector(FlatBufferBuilder& fbb,
                                    const CopyFieldTypeMetadata& field_type,
                                    const reflection::Object& element_object,
                                    const bounded::TableView& table,
                                    uoffset_t& offset) {
  bounded::StructVectorView<SizeT> values;
  const size_t element_size = static_cast<size_t>(element_object.bytesize());
  const size_t alignment = static_cast<size_t>(element_object.minalign());
  const bool valid = field_type.field_offset64
                         ? table.GetStructVector64(field_type.field_offset,
                                                   element_size, values)
                         : table.GetStructVector(field_type.field_offset,
                                                 element_size, values);
  if (!valid || !element_size || !alignment) return false;
  fbb.StartVector(values.size(), element_size, alignment);
  // FlatBufferBuilder grows backwards, so push elements in reverse order to
  // preserve the serialized vector order.
  for (size_t i = values.size(); i > 0; --i) {
    bounded::StructView value;
    const uint8_t* data = nullptr;
    if (!values.Get(i - 1, value) || !value.GetSpan(data)) return false;
    fbb.PushBytes(data, element_size);
  }
  offset = fbb.EndVector(values.size());
  return offset != 0;
}

template <typename SizeT, typename OffsetT, typename TagFieldOffsetT,
          typename ValueFieldOffsetT>
static bool CopyBoundedUnionVectorTyped(
    FlatBufferBuilder& fbb, const reflection::Schema& schema,
    const CopyFieldTypeMetadata& field_type, const bounded::TableView& table,
    voffset_t type_field, bool use_string_pooling, uoffset_t& offset,
    const BfbsView* bfbs) {
  bounded::UnionVectorView<BoundedReflectionUnionTag, SizeT, OffsetT> values;
  if (!table.GetUnionVector<BoundedReflectionUnionTag, SizeT, OffsetT,
                            TagFieldOffsetT, ValueFieldOffsetT>(
          type_field, field_type.field_offset, values)) {
    return false;
  }
  std::vector<Offset<void>> copied;
  copied.reserve(values.size());
  for (size_t i = 0; i < values.size(); ++i) {
    bounded::UnionView value;
    if (!values.Get(i, value)) return false;
    uoffset_t value_offset = 0;
    if (!CopyBoundedUnionValue(fbb, schema, field_type, value,
                               use_string_pooling, value_offset, bfbs)) {
      return false;
    }
    copied.push_back(Offset<void>(value_offset));
  }
  offset = fbb.CreateVector(copied).o;
  return offset != 0;
}

static bool CopyBoundedUnionVector(
    FlatBufferBuilder& fbb, const reflection::Schema& schema,
    const reflection::Object& parent, const reflection::Field& field,
    const CopyFieldTypeMetadata& field_type, const bounded::TableView& table,
    bool use_string_pooling, uoffset_t& offset, const BfbsView* bfbs) {
  const reflection::Field* type_field = nullptr;
  if (bfbs) {
    std::string type_name;
    if (!bfbs->GetStringField(&field, reflection::Field::VT_NAME, type_name))
      return false;
    type_name += UnionTypeFieldSuffix();
    if (!bfbs->FindFieldByName(&parent, type_name, type_field) || !type_field)
      return false;
  } else {
    const auto type_name = field.name()->str() + UnionTypeFieldSuffix();
    type_field = parent.fields()->LookupByKey(type_name.c_str());
    if (!type_field) return false;
  }
  CopyFieldTypeMetadata type_field_type;
  if (!GetCopyFieldTypeMetadata(*type_field, bfbs, type_field_type))
    return false;
  if (field_type.field_offset64) {
    return CopyBoundedUnionVectorTyped<uoffset64_t, uoffset64_t, uoffset64_t,
                                       uoffset64_t>(
        fbb, schema, field_type, table, type_field_type.field_offset,
        use_string_pooling, offset, bfbs);
  }
  return CopyBoundedUnionVectorTyped<uoffset_t, uoffset_t, uoffset_t,
                                     uoffset_t>(
      fbb, schema, field_type, table, type_field_type.field_offset,
      use_string_pooling, offset, bfbs);
}

static bool CopyBoundedVector(
    FlatBufferBuilder& fbb, const reflection::Schema& schema,
    const reflection::Object& parent, const reflection::Field& field,
    const CopyFieldTypeMetadata& field_type, const bounded::TableView& table,
    bool use_string_pooling, uoffset_t& offset, const BfbsView* bfbs) {
  const auto element_type = field_type.element_type;
  switch (element_type) {
    case reflection::String:
      return field_type.field_offset64
                 ? CopyBoundedStringVector<uoffset64_t>(
                       fbb, field_type, table, use_string_pooling, offset)
                 : CopyBoundedStringVector<uoffset_t>(
                       fbb, field_type, table, use_string_pooling, offset);
    case reflection::Obj: {
      const auto element_object =
          CopySchemaObject(schema, bfbs, field_type.index);
      if (!element_object) return false;
      CopyObjectLayout element_layout;
      if (!GetCopyObjectLayout(*element_object, bfbs, element_layout))
        return false;
      if (element_layout.is_struct) {
        return field_type.field_offset64
                   ? CopyBoundedStructVector<uoffset64_t>(
                         fbb, field_type, *element_object, table, offset)
                   : CopyBoundedStructVector<uoffset_t>(
                         fbb, field_type, *element_object, table, offset);
      }
      return field_type.field_offset64
                 ? CopyBoundedTableVector<uoffset64_t>(
                       fbb, schema, field_type, *element_object, table,
                       use_string_pooling, offset, bfbs)
                 : CopyBoundedTableVector<uoffset_t>(
                       fbb, schema, field_type, *element_object, table,
                       use_string_pooling, offset, bfbs);
    }
    case reflection::Union:
      return CopyBoundedUnionVector(fbb, schema, parent, field, field_type,
                                    table, use_string_pooling, offset, bfbs);
    case reflection::Bool:
      return field_type.field_offset64
                 ? CopyBoundedScalarVector<uint8_t, uoffset64_t>(
                       fbb, field_type.field_offset, table, offset)
                 : CopyBoundedScalarVector<uint8_t, uoffset_t>(
                       fbb, field_type.field_offset, table, offset);
    case reflection::UType:
      return field_type.field_offset64
                 ? CopyBoundedScalarVector<uint8_t, uoffset64_t>(
                       fbb, field_type.field_offset, table, offset)
                 : CopyBoundedScalarVector<uint8_t, uoffset_t>(
                       fbb, field_type.field_offset, table, offset);
    case reflection::Byte:
      return field_type.field_offset64
                 ? CopyBoundedScalarVector<int8_t, uoffset64_t>(
                       fbb, field_type.field_offset, table, offset)
                 : CopyBoundedScalarVector<int8_t, uoffset_t>(
                       fbb, field_type.field_offset, table, offset);
    case reflection::UByte:
      return field_type.field_offset64
                 ? CopyBoundedScalarVector<uint8_t, uoffset64_t>(
                       fbb, field_type.field_offset, table, offset)
                 : CopyBoundedScalarVector<uint8_t, uoffset_t>(
                       fbb, field_type.field_offset, table, offset);
    case reflection::Short:
      return field_type.field_offset64
                 ? CopyBoundedScalarVector<int16_t, uoffset64_t>(
                       fbb, field_type.field_offset, table, offset)
                 : CopyBoundedScalarVector<int16_t, uoffset_t>(
                       fbb, field_type.field_offset, table, offset);
    case reflection::UShort:
      return field_type.field_offset64
                 ? CopyBoundedScalarVector<uint16_t, uoffset64_t>(
                       fbb, field_type.field_offset, table, offset)
                 : CopyBoundedScalarVector<uint16_t, uoffset_t>(
                       fbb, field_type.field_offset, table, offset);
    case reflection::Int:
      return field_type.field_offset64
                 ? CopyBoundedScalarVector<int32_t, uoffset64_t>(
                       fbb, field_type.field_offset, table, offset)
                 : CopyBoundedScalarVector<int32_t, uoffset_t>(
                       fbb, field_type.field_offset, table, offset);
    case reflection::UInt:
      return field_type.field_offset64
                 ? CopyBoundedScalarVector<uint32_t, uoffset64_t>(
                       fbb, field_type.field_offset, table, offset)
                 : CopyBoundedScalarVector<uint32_t, uoffset_t>(
                       fbb, field_type.field_offset, table, offset);
    case reflection::Long:
      return field_type.field_offset64
                 ? CopyBoundedScalarVector<int64_t, uoffset64_t>(
                       fbb, field_type.field_offset, table, offset)
                 : CopyBoundedScalarVector<int64_t, uoffset_t>(
                       fbb, field_type.field_offset, table, offset);
    case reflection::ULong:
      return field_type.field_offset64
                 ? CopyBoundedScalarVector<uint64_t, uoffset64_t>(
                       fbb, field_type.field_offset, table, offset)
                 : CopyBoundedScalarVector<uint64_t, uoffset_t>(
                       fbb, field_type.field_offset, table, offset);
    case reflection::Float:
      return field_type.field_offset64
                 ? CopyBoundedScalarVector<float, uoffset64_t>(
                       fbb, field_type.field_offset, table, offset)
                 : CopyBoundedScalarVector<float, uoffset_t>(
                       fbb, field_type.field_offset, table, offset);
    case reflection::Double:
      return field_type.field_offset64
                 ? CopyBoundedScalarVector<double, uoffset64_t>(
                       fbb, field_type.field_offset, table, offset)
                 : CopyBoundedScalarVector<double, uoffset_t>(
                       fbb, field_type.field_offset, table, offset);
    default:
      return false;
  }
}

static bool CopyBoundedScalarField(FlatBufferBuilder& fbb,
                                   const CopyFieldTypeMetadata& field_type,
                                   const bounded::TableView& table) {
  switch (field_type.base_type) {
    case reflection::Bool:
    case reflection::UType:
    case reflection::UByte:
      return CopyBoundedScalar<uint8_t>(fbb, field_type.field_offset, table);
    case reflection::Byte:
      return CopyBoundedScalar<int8_t>(fbb, field_type.field_offset, table);
    case reflection::Short:
      return CopyBoundedScalar<int16_t>(fbb, field_type.field_offset, table);
    case reflection::UShort:
      return CopyBoundedScalar<uint16_t>(fbb, field_type.field_offset, table);
    case reflection::Int:
      return CopyBoundedScalar<int32_t>(fbb, field_type.field_offset, table);
    case reflection::UInt:
      return CopyBoundedScalar<uint32_t>(fbb, field_type.field_offset, table);
    case reflection::Long:
      return CopyBoundedScalar<int64_t>(fbb, field_type.field_offset, table);
    case reflection::ULong:
      return CopyBoundedScalar<uint64_t>(fbb, field_type.field_offset, table);
    case reflection::Float:
      return CopyBoundedScalar<float>(fbb, field_type.field_offset, table);
    case reflection::Double:
      return CopyBoundedScalar<double>(fbb, field_type.field_offset, table);
    default:
      return false;
  }
}

static Offset<const Table*> CopyBoundedTable(
    FlatBufferBuilder& fbb, const reflection::Schema& schema,
    const reflection::Object& objectdef, const bounded::TableView& table,
    bool use_string_pooling, const BfbsView* bfbs) {
  const auto fielddefs = bfbs ? nullptr : objectdef.fields();
  if (!table.valid()) return Offset<const Table*>();
  bool is_struct = false;
  if (bfbs) {
    if (!bfbs->GetScalarField(&objectdef, reflection::Object::VT_IS_STRUCT,
                              false, is_struct)) {
      return Offset<const Table*>();
    }
  } else {
    is_struct = objectdef.is_struct();
  }
  if (is_struct || (!bfbs && !fielddefs)) return Offset<const Table*>();
  size_t field_count = 0;
  if (bfbs) {
    if (!bfbs->GetTableVectorSize(&objectdef, reflection::Object::VT_FIELDS,
                                  field_count)) {
      return Offset<const Table*>();
    }
  } else {
    field_count = fielddefs->size();
  }
  std::vector<uoffset_t> offsets;
  for (size_t field_index = 0; field_index < field_count; ++field_index) {
    const reflection::Field* field_pointer = nullptr;
    if (bfbs) {
      if (!bfbs->GetObjectFieldByIndex(&objectdef, field_index,
                                       field_pointer)) {
        return Offset<const Table*>();
      }
    } else {
      field_pointer = fielddefs->Get(static_cast<uoffset_t>(field_index));
    }
    if (!field_pointer) return Offset<const Table*>();
    const auto& field = *field_pointer;
    CopyFieldTypeMetadata field_type;
    if (!GetCopyFieldTypeMetadata(field, bfbs, field_type))
      return Offset<const Table*>();
    bool present = false;
    if (!table.HasField(field_type.field_offset, present))
      return Offset<const Table*>();
    if (!present) continue;
    uoffset_t offset = 0;
    switch (field_type.base_type) {
      case reflection::String: {
        bounded::StringView value;
        const char* data = nullptr;
        size_t size = 0;
        if (!(field_type.field_offset64
                  ? table.GetString64(field_type.field_offset, value)
                  : table.GetString(field_type.field_offset, value)) ||
            !value.GetSpan(data, size))
          return Offset<const Table*>();
        offset = use_string_pooling ? fbb.CreateSharedString(data, size).o
                                    : fbb.CreateString(data, size).o;
        break;
      }
      case reflection::Obj: {
        const auto object = CopySchemaObject(schema, bfbs, field_type.index);
        if (!object) return Offset<const Table*>();
        CopyObjectLayout object_layout;
        if (!GetCopyObjectLayout(*object, bfbs, object_layout))
          return Offset<const Table*>();
        if (!object_layout.is_struct) {
          bounded::TableView child;
          if (!(field_type.field_offset64
                    ? table.GetTable64(field_type.field_offset, child)
                    : table.GetTable(field_type.field_offset, child))) {
            return Offset<const Table*>();
          }
          offset = CopyBoundedTable(fbb, schema, *object, child,
                                    use_string_pooling, bfbs)
                       .o;
        }
        break;
      }
      case reflection::Union: {
        const reflection::Field* type_field = nullptr;
        if (bfbs) {
          std::string type_name;
          if (!bfbs->GetStringField(&field, reflection::Field::VT_NAME,
                                    type_name)) {
            return Offset<const Table*>();
          }
          type_name += UnionTypeFieldSuffix();
          if (!bfbs->FindFieldByName(&objectdef, type_name, type_field) ||
              !type_field) {
            return Offset<const Table*>();
          }
        } else {
          const auto type_name = field.name()->str() + UnionTypeFieldSuffix();
          type_field = fielddefs->LookupByKey(type_name.c_str());
          if (!type_field) return Offset<const Table*>();
        }
        CopyFieldTypeMetadata type_field_type;
        if (!GetCopyFieldTypeMetadata(*type_field, bfbs, type_field_type))
          return Offset<const Table*>();
        bounded::UnionView value;
        if (!(field_type.field_offset64
                  ? table.GetUnion<BoundedReflectionUnionTag, uoffset64_t>(
                        type_field_type.field_offset, field_type.field_offset,
                        value)
                  : table.GetUnion<BoundedReflectionUnionTag>(
                        type_field_type.field_offset, field_type.field_offset,
                        value)) ||
            !CopyBoundedUnionValue(fbb, schema, field_type, value,
                                   use_string_pooling, offset, bfbs)) {
          return Offset<const Table*>();
        }
        break;
      }
      case reflection::Vector:
        if (!CopyBoundedVector(fbb, schema, objectdef, field, field_type, table,
                               use_string_pooling, offset, bfbs)) {
          return Offset<const Table*>();
        }
        break;
      default:
        break;
    }
    if (offset) {
      offsets.push_back(offset);
    } else {
      const auto base_type = field_type.base_type;
      if (base_type == reflection::String || base_type == reflection::Union ||
          base_type == reflection::Vector) {
        return Offset<const Table*>();
      }
      if (base_type == reflection::Obj) {
        const auto object = CopySchemaObject(schema, bfbs, field_type.index);
        CopyObjectLayout object_layout;
        if (!object || !GetCopyObjectLayout(*object, bfbs, object_layout) ||
            !object_layout.is_struct)
          return Offset<const Table*>();
      }
    }
  }

  const auto start = fbb.StartTable();
  size_t offset_index = 0;
  for (size_t field_index = 0; field_index < field_count; ++field_index) {
    const reflection::Field* field_pointer = nullptr;
    if (bfbs) {
      if (!bfbs->GetObjectFieldByIndex(&objectdef, field_index,
                                       field_pointer)) {
        return Offset<const Table*>();
      }
    } else {
      field_pointer = fielddefs->Get(static_cast<uoffset_t>(field_index));
    }
    if (!field_pointer) return Offset<const Table*>();
    const auto& field = *field_pointer;
    CopyFieldTypeMetadata field_type;
    if (!GetCopyFieldTypeMetadata(field, bfbs, field_type))
      return Offset<const Table*>();
    bool present = false;
    if (!table.HasField(field_type.field_offset, present))
      return Offset<const Table*>();
    if (!present) continue;
    switch (field_type.base_type) {
      case reflection::Obj: {
        const auto object = CopySchemaObject(schema, bfbs, field_type.index);
        if (!object) return Offset<const Table*>();
        CopyObjectLayout object_layout;
        if (!GetCopyObjectLayout(*object, bfbs, object_layout))
          return Offset<const Table*>();
        if (object_layout.is_struct) {
          if (!CopyBoundedInline(fbb, field_type.field_offset, table,
                                 static_cast<size_t>(object_layout.minalign),
                                 static_cast<size_t>(object_layout.bytesize))) {
            return Offset<const Table*>();
          }
          break;
        }
      }
        FLATBUFFERS_FALLTHROUGH();
      case reflection::Union:
      case reflection::String:
      case reflection::Vector:
        if (offset_index >= offsets.size()) return Offset<const Table*>();
        fbb.AddOffset(field_type.field_offset,
                      Offset<void>(offsets.at(offset_index++)));
        break;
      default:
        if (!CopyBoundedScalarField(fbb, field_type, table))
          return Offset<const Table*>();
        break;
    }
  }
  if (offset_index != offsets.size()) return Offset<const Table*>();
  return fbb.EndTable(start);
}

}  // namespace

Offset<const Table*> CopyTable(FlatBufferBuilder& fbb, const uint8_t* bfbs_data,
                               size_t bfbs_size, size_t object_index,
                               const bounded::TableView& table,
                               bool use_string_pooling) {
  BfbsView bfbs;
  if (!BfbsView::Create(bfbs_data, bfbs_size, bfbs)) {
    return Offset<const Table*>();
  }
  if (object_index >
      static_cast<size_t>((std::numeric_limits<int32_t>::max)())) {
    return Offset<const Table*>();
  }
  const reflection::Object* objectdef = nullptr;
  if (!bfbs.GetObjectByIndex(static_cast<int32_t>(object_index), objectdef) ||
      !objectdef) {
    return Offset<const Table*>();
  }
  BoundedReflectionLimits limits(64, 1000000);
  if (!VerifyBoundedObject(*bfbs.schema(), *objectdef, table, limits, nullptr,
                           0, true, &bfbs)) {
    return Offset<const Table*>();
  }
  return CopyBoundedTable(fbb, *bfbs.schema(), *objectdef, table,
                          use_string_pooling, &bfbs);
}

Offset<const Table*> CopyTable(FlatBufferBuilder& fbb,
                               const reflection::Schema& schema,
                               const reflection::Object& objectdef,
                               const bounded::TableView& table,
                               bool use_string_pooling) {
  // Validate the complete source before writing any nested object into the
  // destination builder. A malformed later field must not leave partial
  // allocations behind when this overload reports failure.
  BoundedReflectionLimits limits(64, 1000000);
  if (!VerifyBoundedObject(schema, objectdef, table, limits, nullptr, 0,
                           true)) {
    return Offset<const Table*>();
  }
  return CopyBoundedTable(fbb, schema, objectdef, table, use_string_pooling);
}

Offset<const Table*> CopyTable(FlatBufferBuilder& fbb,
                               const reflection::Schema& schema,
                               const reflection::Object& objectdef,
                               const Table& table, bool use_string_pooling) {
  // Before we can construct the table, we have to first generate any
  // subobjects, and collect their offsets.
  std::vector<uoffset_t> offsets;
  auto fielddefs = objectdef.fields();
  for (auto it = fielddefs->begin(); it != fielddefs->end(); ++it) {
    auto& fielddef = **it;
    // Skip if field is not present in the source.
    if (!table.CheckField(fielddef.offset())) continue;
    uoffset_t offset = 0;
    switch (fielddef.type()->base_type()) {
      case reflection::String: {
        offset = use_string_pooling
                     ? fbb.CreateSharedString(GetFieldS(table, fielddef)).o
                     : fbb.CreateString(GetFieldS(table, fielddef)).o;
        break;
      }
      case reflection::Obj: {
        auto& subobjectdef = *schema.objects()->Get(fielddef.type()->index());
        if (!subobjectdef.is_struct()) {
          offset = CopyTable(fbb, schema, subobjectdef,
                             *GetFieldT(table, fielddef), use_string_pooling)
                       .o;
        }
        break;
      }
      case reflection::Union: {
        auto& subobjectdef = GetUnionType(schema, objectdef, fielddef, table);
        offset = CopyTable(fbb, schema, subobjectdef,
                           *GetFieldT(table, fielddef), use_string_pooling)
                     .o;
        break;
      }
      case reflection::Vector: {
        auto vec =
            table.GetPointer<const Vector<Offset<Table>>*>(fielddef.offset());
        auto element_base_type = fielddef.type()->element();
        auto elemobjectdef =
            element_base_type == reflection::Obj
                ? schema.objects()->Get(fielddef.type()->index())
                : nullptr;
        switch (element_base_type) {
          case reflection::String: {
            std::vector<Offset<const String*>> elements(vec->size());
            auto vec_s = reinterpret_cast<const Vector<Offset<String>>*>(vec);
            for (uoffset_t i = 0; i < vec_s->size(); i++) {
              elements[i] = use_string_pooling
                                ? fbb.CreateSharedString(vec_s->Get(i)).o
                                : fbb.CreateString(vec_s->Get(i)).o;
            }
            offset = fbb.CreateVector(elements).o;
            break;
          }
          case reflection::Obj: {
            if (!elemobjectdef->is_struct()) {
              std::vector<Offset<const Table*>> elements(vec->size());
              for (uoffset_t i = 0; i < vec->size(); i++) {
                elements[i] = CopyTable(fbb, schema, *elemobjectdef,
                                        *vec->Get(i), use_string_pooling);
              }
              offset = fbb.CreateVector(elements).o;
              break;
            }
          }
            FLATBUFFERS_FALLTHROUGH();  // fall thru
          default: {                    // Scalars and structs.
            auto element_size = GetTypeSize(element_base_type);
            auto element_alignment = element_size;  // For primitive elements
            if (elemobjectdef && elemobjectdef->is_struct())
              element_size = elemobjectdef->bytesize();
            fbb.StartVector(vec->size(), element_size, element_alignment);
            fbb.PushBytes(vec->Data(), element_size * vec->size());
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
      offsets.push_back(offset);
    }
  }
  // Now we can build the actual table from either offsets or scalar data.
  auto start = objectdef.is_struct() ? fbb.StartStruct(objectdef.minalign())
                                     : fbb.StartTable();
  size_t offset_idx = 0;
  for (auto it = fielddefs->begin(); it != fielddefs->end(); ++it) {
    auto& fielddef = **it;
    if (!table.CheckField(fielddef.offset())) continue;
    auto base_type = fielddef.type()->base_type();
    switch (base_type) {
      case reflection::Obj: {
        auto& subobjectdef = *schema.objects()->Get(fielddef.type()->index());
        if (subobjectdef.is_struct()) {
          CopyInline(fbb, fielddef, table, subobjectdef.minalign(),
                     subobjectdef.bytesize());
          break;
        }
      }
        FLATBUFFERS_FALLTHROUGH();  // fall thru
      case reflection::Union:
      case reflection::String:
      case reflection::Vector:
        fbb.AddOffset(fielddef.offset(), Offset<void>(offsets[offset_idx++]));
        break;
      default: {  // Scalars.
        auto size = GetTypeSize(base_type);
        CopyInline(fbb, fielddef, table, size, size);
        break;
      }
    }
  }
  FLATBUFFERS_ASSERT(offset_idx == offsets.size());
  if (objectdef.is_struct()) {
    fbb.ClearOffsets();
    return fbb.EndStruct();
  } else {
    return fbb.EndTable(start);
  }
}

bool Verify(const reflection::Schema& schema, const reflection::Object& root,
            const uint8_t* const buf, const size_t length,
            const uoffset_t max_depth, const uoffset_t max_tables) {
  bounded::TableView bounded_root;
  if (!bounded::BufferView(buf, length).GetRoot(bounded_root)) return false;
  BoundedReflectionLimits limits(max_depth, max_tables);
  return VerifyBoundedObject(schema, root, bounded_root, limits, nullptr, 0);
}

bool VerifySizePrefixed(const reflection::Schema& schema,
                        const reflection::Object& root,
                        const uint8_t* const buf, const size_t length,
                        const uoffset_t max_depth, const uoffset_t max_tables) {
  const bounded::BufferView buffer(buf, length);
  uoffset_t payload_size;
  bounded::BufferView payload;
  if (!buffer.Read(0, payload_size) ||
      !buffer.Subview(sizeof(uoffset_t), static_cast<size_t>(payload_size),
                      payload))
    return false;
  bounded::TableView bounded_root;
  if (!payload.GetRoot(bounded_root)) return false;
  BoundedReflectionLimits limits(max_depth, max_tables);
  return VerifyBoundedObject(schema, root, bounded_root, limits, nullptr, 0);
}

}  // namespace flatbuffers
