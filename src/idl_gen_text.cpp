/*
 * Copyright 2014 Google Inc. All rights reserved.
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

// independent from idl_parser, since this code is not needed for most clients
#include "idl_gen_text.h"

#include <algorithm>

#include "flatbuffers/base.h"
#include "flatbuffers/bounded_flexbuffers.h"
#include "flatbuffers/code_generator.h"
#include "flatbuffers/flatbuffers.h"
#include "flatbuffers/flexbuffers.h"
#include "flatbuffers/idl.h"
#include "flatbuffers/util.h"

namespace flatbuffers {

namespace bounded {
struct FlexBufferBuilderViewAccess {
  static bool Create(const flexbuffers::Builder& builder,
                     FlexBufferView& output) {
    const auto& bytes = builder.GetBuffer();
    return FlexBufferView::CreateFromBuilderBuffer(
        BufferView(bytes.data(), bytes.size()), output);
  }
};
}  // namespace bounded

struct PrintScalarTag {};
struct PrintPointerTag {};
template <typename T>
struct PrintTag {
  typedef PrintScalarTag type;
};
template <>
struct PrintTag<const void*> {
  typedef PrintPointerTag type;
};

struct JsonPrinter {
  enum class BoundedUnionTag : uint8_t {};
  // If indentation is less than 0, that indicates we don't want any newlines
  // either.
  void AddNewLine() {
    if (opts.indent_step >= 0) text += '\n';
  }

  void AddIndent(int ident) { text.append(ident, ' '); }

  int Indent() const { return std::max(opts.indent_step, 0); }

  // Output an identifier with or without quotes depending on strictness.
  void OutputIdentifier(const std::string& name) {
    if (opts.strict_json) text += '\"';
    text += name;
    if (opts.strict_json) text += '\"';
  }

  // Print (and its template specialization below for pointers) generate text
  // for a single FlatBuffer value into JSON format.
  // The general case for scalars:
  template <typename T>
  void PrintScalar(T val, const Type& type, int /*indent*/) {
    if (IsBool(type.base_type)) {
      text += val != 0 ? "true" : "false";
      return;  // done
    }

    if (opts.output_enum_identifiers && type.enum_def) {
      const auto& enum_def = *type.enum_def;
      if (auto ev = enum_def.ReverseLookup(static_cast<int64_t>(val))) {
        text += '\"';
        text += ev->name;
        text += '\"';
        return;  // done
      } else if (val && enum_def.attributes.Lookup("bit_flags")) {
        const auto entry_len = text.length();
        const auto u64 = static_cast<uint64_t>(val);
        uint64_t mask = 0;
        text += '\"';
        for (auto it = enum_def.Vals().begin(), e = enum_def.Vals().end();
             it != e; ++it) {
          auto f = (*it)->GetAsUInt64();
          if (f & u64) {
            mask |= f;
            text += (*it)->name;
            text += ' ';
          }
        }
        // Don't slice if (u64 != mask)
        if (mask && (u64 == mask)) {
          text[text.length() - 1] = '\"';
          return;  // done
        }
        text.resize(entry_len);  // restore
      }
      // print as numeric value
    }

    text += NumToString(val);
    return;
  }

  void AddComma() {
    if (!opts.protobuf_ascii_alike) text += ',';
  }

  // Print a vector or an array of JSON values, comma seperated, wrapped in
  // "[]".
  template <typename Container, typename SizeT = typename Container::size_type>
  const char* PrintContainer(PrintScalarTag, const Container& c, SizeT size,
                             const Type& type, int indent, const uint8_t*) {
    const auto elem_indent = indent + Indent();
    text += '[';
    AddNewLine();
    for (SizeT i = 0; i < size; i++) {
      if (i) {
        AddComma();
        AddNewLine();
      }
      AddIndent(elem_indent);
      PrintScalar(c[i], type, elem_indent);
    }
    AddNewLine();
    AddIndent(indent);
    text += ']';
    return nullptr;
  }

  // Print a vector or an array of JSON values, comma seperated, wrapped in
  // "[]".
  template <typename Container, typename SizeT = typename Container::size_type>
  const char* PrintContainer(PrintPointerTag, const Container& c, SizeT size,
                             const Type& type, int indent,
                             const uint8_t* prev_val) {
    const auto is_struct = IsStruct(type);
    const auto elem_indent = indent + Indent();
    text += '[';
    AddNewLine();
    for (SizeT i = 0; i < size; i++) {
      if (i) {
        AddComma();
        AddNewLine();
      }
      AddIndent(elem_indent);
      auto ptr = is_struct ? reinterpret_cast<const void*>(
                                 c.Data() + type.struct_def->bytesize * i)
                           : c[i];
      auto err = PrintOffset(ptr, type, elem_indent, prev_val,
                             static_cast<soffset_t>(i));
      if (err) return err;
    }
    AddNewLine();
    AddIndent(indent);
    text += ']';
    return nullptr;
  }

  template <typename T, typename SizeT = uoffset_t>
  const char* PrintVector(const void* val, const Type& type, int indent,
                          const uint8_t* prev_val) {
    typedef Vector<T, SizeT> Container;
    typedef typename PrintTag<typename Container::return_type>::type tag;
    auto& vec = *reinterpret_cast<const Container*>(val);
    return PrintContainer<Container>(tag(), vec, vec.size(), type, indent,
                                     prev_val);
  }

  // Print an array a sequence of JSON values, comma separated, wrapped in "[]".
  template <typename T>
  const char* PrintArray(const void* val, uint16_t size, const Type& type,

                         int indent) {
    typedef Array<T, 0xFFFF> Container;
    typedef typename PrintTag<typename Container::return_type>::type tag;
    auto& arr = *reinterpret_cast<const Container*>(val);
    return PrintContainer<Container>(tag(), arr, size, type, indent, nullptr);
  }

  const char* PrintOffset(const void* val, const Type& type, int indent,
                          const uint8_t* prev_val, soffset_t vector_index) {
    switch (type.base_type) {
      case BASE_TYPE_UNION: {
        // If this assert hits, you have an corrupt buffer, a union type field
        // was not present or was out of range.
        FLATBUFFERS_ASSERT(prev_val);
        auto union_type_byte = *prev_val;  // Always a uint8_t.
        if (vector_index >= 0) {
          auto type_vec = reinterpret_cast<const Vector<uint8_t>*>(
              prev_val + ReadScalar<uoffset_t>(prev_val));
          union_type_byte = type_vec->Get(static_cast<uoffset_t>(vector_index));
        }
        auto enum_val = type.enum_def->ReverseLookup(union_type_byte, true);
        if (enum_val) {
          return PrintOffset(val, enum_val->union_type, indent, nullptr, -1);
        } else {
          return "unknown enum value";
        }
      }
      case BASE_TYPE_STRUCT:
        return GenStruct(*type.struct_def, reinterpret_cast<const Table*>(val),
                         indent);
      case BASE_TYPE_STRING: {
        auto s = reinterpret_cast<const String*>(val);
        bool ok = EscapeString(s->c_str(), s->size(), &text,
                               opts.allow_non_utf8, opts.natural_utf8);
        return ok ? nullptr : "string contains non-utf8 bytes";
      }
      case BASE_TYPE_VECTOR: {
        const auto vec_type = type.VectorType();
        // Call PrintVector above specifically for each element type:
        // clang-format off
        switch (vec_type.base_type) {
        #define FLATBUFFERS_TD(ENUM, IDLTYPE, CTYPE, ...) \
          case BASE_TYPE_ ## ENUM: { \
            auto err = PrintVector<CTYPE>(val, vec_type, indent, prev_val); \
            if (err) return err; \
            break; }
          FLATBUFFERS_GEN_TYPES(FLATBUFFERS_TD)
        #undef FLATBUFFERS_TD
        }
        // clang-format on
        return nullptr;
      }
      case BASE_TYPE_ARRAY: {
        const auto vec_type = type.VectorType();
        // Call PrintArray above specifically for each element type:
        // clang-format off
        switch (vec_type.base_type) {
        #define FLATBUFFERS_TD(ENUM, IDLTYPE, CTYPE, ...) \
          case BASE_TYPE_ ## ENUM: { \
            auto err = PrintArray<CTYPE>(val, type.fixed_length, vec_type, indent); \
            if (err) return err; \
            break; }
            FLATBUFFERS_GEN_TYPES_SCALAR(FLATBUFFERS_TD)
              // Arrays of scalars or structs are only possible.
              FLATBUFFERS_GEN_TYPES_POINTER(FLATBUFFERS_TD)
        #undef FLATBUFFERS_TD
          case BASE_TYPE_ARRAY: FLATBUFFERS_ASSERT(0);
        }
        // clang-format on
        return nullptr;
      }
      default:
        FLATBUFFERS_ASSERT(0);
        return "unknown type";
    }
  }

  template <typename T>
  static T GetFieldDefault(const FieldDef& fd) {
    T val{};
    auto check = StringToNumber(fd.value.constant, &val);
    (void)check;
    FLATBUFFERS_ASSERT(check);
    return val;
  }

  // Generate text for a scalar field.
  template <typename T>
  const char* GenField(const FieldDef& fd, const Table* table, bool fixed,
                       int indent) {
    if (!source_buffer.empty() && !fixed) {
      bounded::TableView bounded_table;
      T value{};
      bool present = false;
      if (!GetBoundedTableView(table, bounded_table))
        return "invalid FlatBuffer table";
      if (fd.IsOptional()) {
        if (!bounded_table.GetScalarIfPresent(fd.value.offset, value,
                                              present)) {
          return "invalid FlatBuffer scalar";
        }
        if (present) {
          PrintScalar(value, fd.value.type, indent);
        } else {
          text += "null";
        }
      } else {
        if (!bounded_table.GetScalar(fd.value.offset, GetFieldDefault<T>(fd),
                                     value)) {
          return "invalid FlatBuffer scalar";
        }
        PrintScalar(value, fd.value.type, indent);
      }
      return nullptr;
    }
    if (fixed) {
      PrintScalar(
          reinterpret_cast<const Struct*>(table)->GetField<T>(fd.value.offset),
          fd.value.type, indent);
    } else if (fd.IsOptional()) {
      auto opt = table->GetOptional<T, T>(fd.value.offset);
      if (opt) {
        PrintScalar(*opt, fd.value.type, indent);
      } else {
        text += "null";
      }
    } else {
      PrintScalar(table->GetField<T>(fd.value.offset, GetFieldDefault<T>(fd)),
                  fd.value.type, indent);
    }
    return nullptr;
  }

  void InvalidateBoundedTableCache() const { has_cached_table_ = false; }

  bool GetBoundedTableView(const Table* table,
                           bounded::TableView& bounded_table) const {
    if (source_buffer.empty()) return false;
    if (has_cached_table_ && cached_table_ == table) {
      bounded_table = cached_bounded_table_;
      return true;
    }
    size_t table_offset;
    if (!source_buffer.OffsetOf(reinterpret_cast<const uint8_t*>(table),
                                sizeof(soffset_t), table_offset) ||
        !source_buffer.GetTableAt(table_offset, bounded_table)) {
      return false;
    }
    cached_table_ = table;
    cached_bounded_table_ = bounded_table;
    has_cached_table_ = true;
    return true;
  }

  // Resolve byte-vector fields through the source extent when available.
  // Legacy pointer-only callers retain their existing access path.
  bool GetByteVectorView(const FieldDef& fd, const Table* table,
                         bounded::BufferView& bytes) const {
    if (source_buffer.empty()) {
      auto vec = table->GetPointer<const Vector<uint8_t>*>(fd.value.offset);
      bytes = bounded::BufferView(vec->data(), vec->size());
      return true;
    }
    bounded::TableView bounded_table;
    bounded::VectorView<uint8_t, uoffset_t> byte_vector;
    return GetBoundedTableView(table, bounded_table) &&
           bounded_table.GetScalarVector(fd.value.offset, byte_vector) &&
           byte_vector.GetBufferView(bytes);
  }

  bool ValidateVectorField(const FieldDef& fd, const Table* table) const {
    bounded::TableView bounded_table;
    if (!GetBoundedTableView(table, bounded_table)) return false;
    const Type element = fd.value.type.VectorType();
    if (element.base_type == BASE_TYPE_STRING) {
      bounded::OffsetVectorView<bounded::StringView> strings;
      if (!(fd.offset64
                ? bounded_table.GetStringVector64(fd.value.offset, strings)
                : bounded_table.GetStringVector(fd.value.offset, strings))) {
        return false;
      }
      bounded::StringView value;
      for (size_t i = 0; i < strings.size(); ++i) {
        if (!strings.Get(i, value)) return false;
      }
      return true;
    }
    if (element.base_type == BASE_TYPE_STRUCT && element.struct_def) {
      if (element.struct_def->fixed) {
        bounded::StructVectorView<> values;
        return fd.offset64
                   ? bounded_table.GetStructVector64(
                         fd.value.offset, element.struct_def->bytesize, values)
                   : bounded_table.GetStructVector(
                         fd.value.offset, element.struct_def->bytesize, values);
      }
      bounded::OffsetVectorView<bounded::TableView> tables;
      if (!(fd.offset64
                ? bounded_table.GetTableVector64(fd.value.offset, tables)
                : bounded_table.GetTableVector(fd.value.offset, tables))) {
        return false;
      }
      bounded::TableView value;
      for (size_t i = 0; i < tables.size(); ++i) {
        if (!tables.Get(i, value)) return false;
      }
      return true;
    }
    if (element.base_type == BASE_TYPE_UNION) {
      if (!fd.sibling_union_field) return false;
      bounded::UnionVectorView<BoundedUnionTag> values;
      if (!bounded_table.GetUnionVector(fd.sibling_union_field->value.offset,
                                        fd.value.offset, values)) {
        return false;
      }
      bounded::UnionView value;
      for (size_t i = 0; i < values.size(); ++i) {
        if (!values.Get(i, value)) return false;
        if (!value.has_value()) continue;
        const EnumVal* union_type = element.enum_def->ReverseLookup(
            static_cast<uint8_t>(value.type()), true);
        if (!union_type) continue;
        if (union_type->union_type.base_type == BASE_TYPE_STRUCT) {
          if (union_type->union_type.struct_def->fixed) {
            bounded::StructView union_struct;
            if (!value.AsStruct(union_type->union_type.struct_def->bytesize,
                                union_struct)) {
              return false;
            }
          } else {
            bounded::TableView union_table;
            if (!value.AsTable(union_table)) return false;
          }
        } else if (union_type->union_type.base_type == BASE_TYPE_STRING) {
          bounded::StringView union_string;
          if (!value.AsString(union_string)) return false;
        } else {
          return false;
        }
      }
      return true;
    }
    switch (element.base_type) {
#define FLATBUFFERS_TD(ENUM, IDLTYPE, CTYPE, ...)                          \
  case BASE_TYPE_##ENUM: {                                                 \
    bounded::VectorView<CTYPE> values;                                     \
    if (!(fd.offset64                                                      \
              ? bounded_table.GetScalarVector64(fd.value.offset, values)   \
              : bounded_table.GetScalarVector(fd.value.offset, values))) { \
      return false;                                                        \
    }                                                                      \
    return true;                                                           \
  }
      FLATBUFFERS_GEN_TYPES_SCALAR(FLATBUFFERS_TD)
#undef FLATBUFFERS_TD
      default:
        return false;
    }
  }

  template <typename T, typename SizeT>
  const char* PrintBoundedScalarVector(
      const bounded::VectorView<T, SizeT>& values, const Type& type,
      int indent) {
    const auto elem_indent = indent + Indent();
    text += '[';
    AddNewLine();
    const bool valid = values.ForEach([&](size_t i, T value) {
      if (i) {
        AddComma();
        AddNewLine();
      }
      AddIndent(elem_indent);
      PrintScalar(value, type, elem_indent);
      return true;
    });
    if (!valid) return "invalid FlatBuffer scalar vector";
    AddNewLine();
    AddIndent(indent);
    text += ']';
    return nullptr;
  }

  const char* PrintBoundedScalarVectorField(const FieldDef& fd,
                                            const Table* table, int indent) {
    bounded::TableView bounded_table;
    if (!GetBoundedTableView(table, bounded_table))
      return "invalid FlatBuffer table";
    const Type element = fd.value.type.VectorType();
    switch (element.base_type) {
#define FLATBUFFERS_TD(ENUM, IDLTYPE, CTYPE, ...)                              \
  case BASE_TYPE_##ENUM: {                                                     \
    bounded::VectorView<CTYPE> values;                                         \
    const bool valid =                                                         \
        fd.offset64 ? bounded_table.GetScalarVector64(fd.value.offset, values) \
                    : bounded_table.GetScalarVector(fd.value.offset, values);  \
    return valid ? PrintBoundedScalarVector(values, element, indent)           \
                 : "invalid FlatBuffer scalar vector";                         \
  }
      FLATBUFFERS_GEN_TYPES_SCALAR(FLATBUFFERS_TD)
#undef FLATBUFFERS_TD
      default:
        return "invalid FlatBuffer scalar vector";
    }
  }

  template <typename OffsetT>
  const char* PrintBoundedStringVector(
      const bounded::OffsetVectorView<bounded::StringView, OffsetT>& values,
      int indent) {
    const auto elem_indent = indent + Indent();
    text += '[';
    AddNewLine();
    for (size_t i = 0; i < values.size(); ++i) {
      if (i) {
        AddComma();
        AddNewLine();
      }
      AddIndent(elem_indent);
      bounded::StringView value;
      const char* data = nullptr;
      size_t length = 0;
      if (!values.Get(i, value) || !value.GetSpan(data, length)) {
        return "invalid FlatBuffer string vector";
      }
      if (!EscapeString(data, length, &text, opts.allow_non_utf8,
                        opts.natural_utf8)) {
        return "string contains non-utf8 bytes";
      }
    }
    AddNewLine();
    AddIndent(indent);
    text += ']';
    return nullptr;
  }

  const char* PrintBoundedStringVectorField(const FieldDef& fd,
                                            const Table* table, int indent) {
    bounded::TableView bounded_table;
    if (!GetBoundedTableView(table, bounded_table))
      return "invalid FlatBuffer table";
    if (fd.offset64) {
      bounded::OffsetVectorView<bounded::StringView, uoffset64_t> values;
      return bounded_table.GetStringVector64(fd.value.offset, values)
                 ? PrintBoundedStringVector(values, indent)
                 : "invalid FlatBuffer string vector";
    }
    bounded::OffsetVectorView<bounded::StringView> values;
    return bounded_table.GetStringVector(fd.value.offset, values)
               ? PrintBoundedStringVector(values, indent)
               : "invalid FlatBuffer string vector";
  }

  const char* PrintBoundedTableValue(const StructDef& struct_def,
                                     const bounded::TableView& value,
                                     int indent) {
    const uint8_t* address = nullptr;
    if (!value.GetTableAddress(address)) return "invalid FlatBuffer table";
    const Table* table = reinterpret_cast<const Table*>(address);
    const Table* previous_table = cached_table_;
    const bounded::TableView previous_view = cached_bounded_table_;
    const bool previous_valid = has_cached_table_;
    cached_table_ = table;
    cached_bounded_table_ = value;
    has_cached_table_ = true;
    const char* error = GenStruct(struct_def, table, indent);
    cached_table_ = previous_table;
    cached_bounded_table_ = previous_view;
    has_cached_table_ = previous_valid;
    return error;
  }

  template <typename OffsetT>
  const char* PrintBoundedTableVector(
      const bounded::OffsetVectorView<bounded::TableView, OffsetT>& values,
      const StructDef& struct_def, int indent) {
    const auto elem_indent = indent + Indent();
    text += '[';
    AddNewLine();
    for (size_t i = 0; i < values.size(); ++i) {
      if (i) {
        AddComma();
        AddNewLine();
      }
      AddIndent(elem_indent);
      bounded::TableView value;
      if (!values.Get(i, value)) return "invalid FlatBuffer table vector";
      const char* error =
          PrintBoundedTableValue(struct_def, value, elem_indent);
      if (error) return error;
    }
    AddNewLine();
    AddIndent(indent);
    text += ']';
    return nullptr;
  }

  const char* PrintBoundedTableVectorField(const FieldDef& fd,
                                           const Table* table, int indent) {
    const Type element = fd.value.type.VectorType();
    if (!IsTable(element)) {
      return "unsupported bounded FlatBuffer vector element";
    }
    bounded::TableView bounded_table;
    if (!GetBoundedTableView(table, bounded_table))
      return "invalid FlatBuffer table";
    if (fd.offset64) {
      bounded::OffsetVectorView<bounded::TableView, uoffset64_t> values;
      return bounded_table.GetTableVector64(fd.value.offset, values)
                 ? PrintBoundedTableVector(values, *element.struct_def, indent)
                 : "invalid FlatBuffer table vector";
    }
    bounded::OffsetVectorView<bounded::TableView> values;
    return bounded_table.GetTableVector(fd.value.offset, values)
               ? PrintBoundedTableVector(values, *element.struct_def, indent)
               : "invalid FlatBuffer table vector";
  }

  const char* PrintBoundedUnionValue(const bounded::UnionView& value,
                                     const Type& union_type, int indent) {
    if (!value.has_value()) {
      text += "null";
      return nullptr;
    }
    const EnumVal* enum_value = union_type.enum_def->ReverseLookup(
        static_cast<uint8_t>(value.type()), true);
    if (!enum_value) {
      text += "unknown enum value";
      return nullptr;
    }
    const Type& member_type = enum_value->union_type;
    if (member_type.base_type == BASE_TYPE_STRING) {
      bounded::StringView string;
      const char* data = nullptr;
      size_t length = 0;
      if (!value.AsString(string) || !string.GetSpan(data, length))
        return "invalid FlatBuffer union string";
      return EscapeString(data, length, &text, opts.allow_non_utf8,
                          opts.natural_utf8)
                 ? nullptr
                 : "string contains non-utf8 bytes";
    }
    if (member_type.base_type == BASE_TYPE_STRUCT) {
      if (member_type.struct_def->fixed) {
        bounded::StructView structure;
        if (!value.AsStruct(member_type.struct_def->bytesize, structure)) {
          return "invalid inline FlatBuffer union struct";
        }
        if (CanPrintBoundedFixedStruct(*member_type.struct_def)) {
          return PrintBoundedFixedStruct(*member_type.struct_def, structure,
                                         indent);
        }
        // Do not discard the verified extent and re-enter the legacy pointer
        // printer for a bounded value we do not support.
        return "unsupported bounded inline FlatBuffer union struct";
      }
      bounded::TableView table;
      if (!value.AsTable(table)) return "invalid FlatBuffer union table";
      return PrintBoundedTableValue(*member_type.struct_def, table, indent);
    }
    return "unsupported bounded FlatBuffer union member";
  }

  template <typename EnumT, typename SizeT, typename OffsetT>
  const char* PrintBoundedUnionVector(
      const bounded::UnionVectorView<EnumT, SizeT, OffsetT>& values,
      const Type& type, int indent) {
    const auto elem_indent = indent + Indent();
    text += '[';
    AddNewLine();
    for (size_t i = 0; i < values.size(); ++i) {
      if (i) {
        AddComma();
        AddNewLine();
      }
      AddIndent(elem_indent);
      bounded::UnionView value;
      if (!values.Get(i, value)) return "invalid FlatBuffer union vector";
      const char* error = PrintBoundedUnionValue(value, type, elem_indent);
      if (error) return error;
    }
    AddNewLine();
    AddIndent(indent);
    text += ']';
    return nullptr;
  }

  const char* PrintBoundedUnionVectorField(const FieldDef& fd,
                                           const Table* table, int indent) {
    if (!fd.sibling_union_field) return "invalid FlatBuffer union vector";
    bounded::TableView bounded_table;
    if (!GetBoundedTableView(table, bounded_table))
      return "invalid FlatBuffer table";
    const Type element = fd.value.type.VectorType();
    if (fd.offset64) {
      bounded::UnionVectorView<BoundedUnionTag, uoffset64_t, uoffset64_t>
          values;
      return bounded_table
                     .GetUnionVector<BoundedUnionTag, uoffset64_t, uoffset64_t,
                                     uoffset64_t, uoffset64_t>(
                         fd.sibling_union_field->value.offset, fd.value.offset,
                         values)
                 ? PrintBoundedUnionVector(values, element, indent)
                 : "invalid FlatBuffer union vector";
    }
    bounded::UnionVectorView<BoundedUnionTag> values;
    return bounded_table.GetUnionVector(fd.sibling_union_field->value.offset,
                                        fd.value.offset, values)
               ? PrintBoundedUnionVector(values, element, indent)
               : "invalid FlatBuffer union vector";
  }

  bool CanPrintBoundedFixedStruct(const StructDef& struct_def) const {
    for (auto it = struct_def.fields.vec.begin();
         it != struct_def.fields.vec.end(); ++it) {
      const Type& type = (**it).value.type;
      if (IsScalar(type.base_type)) continue;
      if (type.base_type == BASE_TYPE_STRUCT && type.struct_def->fixed &&
          CanPrintBoundedFixedStruct(*type.struct_def))
        continue;
      if (IsArray(type) && type.VectorType().base_type == BASE_TYPE_STRUCT &&
          type.VectorType().struct_def->fixed &&
          CanPrintBoundedFixedStruct(*type.VectorType().struct_def))
        continue;
      if (!IsArray(type) || !IsScalar(type.VectorType().base_type))
        return false;
    }
    return true;
  }

  template <typename T>
  const char* PrintBoundedStructScalar(const FieldDef& fd,
                                       const bounded::StructView& value,
                                       int indent, int& fieldout) {
    T scalar{};
    if (!value.GetScalar(fd.value.offset, scalar))
      return "invalid inline FlatBuffer scalar";
    BeginBoundedStructField(fd, indent, fieldout);
    PrintScalar(scalar, fd.value.type, indent);
    return nullptr;
  }

  void BeginBoundedStructField(const FieldDef& fd, int indent, int& fieldout) {
    if (fieldout++) AddComma();
    AddNewLine();
    AddIndent(indent);
    OutputIdentifier(fd.name);
    if (!opts.protobuf_ascii_alike ||
        (fd.value.type.base_type != BASE_TYPE_STRUCT &&
         fd.value.type.base_type != BASE_TYPE_VECTOR)) {
      text += ':';
    }
    text += ' ';
  }

  const char* PrintBoundedNestedStruct(const FieldDef& fd,
                                       const bounded::StructView& value,
                                       int indent, int& fieldout) {
    const StructDef& nested_def = *fd.value.type.struct_def;
    bounded::StructView nested_value;
    if (!nested_def.fixed ||
        !value.GetStruct(fd.value.offset, nested_def.bytesize, nested_value)) {
      return "invalid nested inline FlatBuffer struct";
    }
    BeginBoundedStructField(fd, indent, fieldout);
    return PrintBoundedFixedStruct(nested_def, nested_value, indent);
  }

  const char* PrintBoundedNestedStructArray(const FieldDef& fd,
                                            const bounded::StructView& value,
                                            int indent, int& fieldout) {
    const StructDef& nested_def = *fd.value.type.VectorType().struct_def;
    const size_t element_size = nested_def.bytesize;
    const size_t field_offset = fd.value.offset;
    if (!nested_def.fixed || !element_size || field_offset > value.size() ||
        fd.value.type.fixed_length >
            (value.size() - field_offset) / element_size) {
      return "invalid inline FlatBuffer struct array";
    }
    BeginBoundedStructField(fd, indent, fieldout);
    const int element_indent = indent + Indent();
    text += '[';
    AddNewLine();
    for (size_t i = 0; i < fd.value.type.fixed_length; ++i) {
      if (i) {
        AddComma();
        AddNewLine();
      }
      AddIndent(element_indent);
      bounded::StructView element;
      if (!value.GetStruct(field_offset + i * element_size, element_size,
                           element)) {
        return "invalid inline FlatBuffer struct array";
      }
      const char* error =
          PrintBoundedFixedStruct(nested_def, element, element_indent);
      if (error) return error;
    }
    AddNewLine();
    AddIndent(indent);
    text += ']';
    return nullptr;
  }

  template <typename T>
  const char* PrintBoundedStructArray(const FieldDef& fd,
                                      const bounded::StructView& value,
                                      int indent, int& fieldout) {
    const size_t field_offset = fd.value.offset;
    if (field_offset > value.size() ||
        fd.value.type.fixed_length >
            (value.size() - field_offset) / sizeof(T)) {
      return "invalid inline FlatBuffer array";
    }
    BeginBoundedStructField(fd, indent, fieldout);
    const auto elem_indent = indent + Indent();
    text += '[';
    AddNewLine();
    for (size_t i = 0; i < fd.value.type.fixed_length; ++i) {
      if (i) {
        AddComma();
        AddNewLine();
      }
      AddIndent(elem_indent);
      T scalar{};
      if (!value.GetScalar(field_offset + i * sizeof(T), scalar))
        return "invalid inline FlatBuffer array";
      PrintScalar(scalar, fd.value.type.VectorType(), elem_indent);
    }
    AddNewLine();
    AddIndent(indent);
    text += ']';
    return nullptr;
  }

  const char* PrintBoundedFixedStruct(const StructDef& struct_def,
                                      const bounded::StructView& value,
                                      int indent) {
    text += '{';
    int fieldout = 0;
    const auto elem_indent = indent + Indent();
    for (auto it = struct_def.fields.vec.begin();
         it != struct_def.fields.vec.end(); ++it) {
      const FieldDef& fd = **it;
      const char* error = nullptr;
      switch (fd.value.type.base_type) {
        case BASE_TYPE_STRUCT:
          error = PrintBoundedNestedStruct(fd, value, elem_indent, fieldout);
          break;
#define FLATBUFFERS_TD(ENUM, IDLTYPE, CTYPE, ...)                              \
  case BASE_TYPE_##ENUM:                                                       \
    error = PrintBoundedStructScalar<CTYPE>(fd, value, elem_indent, fieldout); \
    break;
          FLATBUFFERS_GEN_TYPES_SCALAR(FLATBUFFERS_TD)
#undef FLATBUFFERS_TD
        case BASE_TYPE_ARRAY:
          if (fd.value.type.VectorType().base_type == BASE_TYPE_STRUCT) {
            error =
                PrintBoundedNestedStructArray(fd, value, elem_indent, fieldout);
            break;
          }
          switch (fd.value.type.VectorType().base_type) {
#define FLATBUFFERS_ARRAY_TD(ENUM, IDLTYPE, CTYPE, ...)                       \
  case BASE_TYPE_##ENUM:                                                      \
    error = PrintBoundedStructArray<CTYPE>(fd, value, elem_indent, fieldout); \
    break;
            FLATBUFFERS_GEN_TYPES_SCALAR(FLATBUFFERS_ARRAY_TD)
#undef FLATBUFFERS_ARRAY_TD
            default:
              return "unsupported bounded inline FlatBuffer array";
          }
          break;
        default:
          return "unsupported bounded inline FlatBuffer field";
      }
      if (error) return error;
    }
    AddNewLine();
    AddIndent(indent);
    text += '}';
    return nullptr;
  }

  template <typename SizeT>
  const char* PrintBoundedFixedStructVector(
      const bounded::StructVectorView<SizeT>& values,
      const StructDef& struct_def, int indent) {
    const auto elem_indent = indent + Indent();
    text += '[';
    AddNewLine();
    for (size_t i = 0; i < values.size(); ++i) {
      if (i) {
        AddComma();
        AddNewLine();
      }
      AddIndent(elem_indent);
      bounded::StructView value;
      if (!values.Get(i, value)) return "invalid inline FlatBuffer vector";
      const char* error =
          PrintBoundedFixedStruct(struct_def, value, elem_indent);
      if (error) return error;
    }
    AddNewLine();
    AddIndent(indent);
    text += ']';
    return nullptr;
  }

  const char* PrintBoundedFixedStructVectorField(const FieldDef& fd,
                                                 const Table* table,
                                                 int indent) {
    const StructDef& struct_def = *fd.value.type.VectorType().struct_def;
    bounded::TableView bounded_table;
    if (!GetBoundedTableView(table, bounded_table))
      return "invalid FlatBuffer table";
    if (fd.offset64) {
      bounded::StructVectorView<uoffset64_t> values;
      return bounded_table.GetStructVector64(fd.value.offset,
                                             struct_def.bytesize, values)
                 ? PrintBoundedFixedStructVector(values, struct_def, indent)
                 : "invalid inline FlatBuffer vector";
    }
    bounded::StructVectorView<> values;
    return bounded_table.GetStructVector(fd.value.offset, struct_def.bytesize,
                                         values)
               ? PrintBoundedFixedStructVector(values, struct_def, indent)
               : "invalid inline FlatBuffer vector";
  }

  // Generate text for non-scalar field.
  const char* GenFieldOffset(const FieldDef& fd, const Table* table, bool fixed,
                             int indent, const uint8_t* prev_val) {
    const void* val = nullptr;
    if (fixed) {
      // The only non-scalar fields in structs are structs or arrays.
      FLATBUFFERS_ASSERT(IsStruct(fd.value.type) || IsArray(fd.value.type));
      val = reinterpret_cast<const Struct*>(table)->GetStruct<const void*>(
          fd.value.offset);
    } else if (!source_buffer.empty() && IsStruct(fd.value.type) &&
               fd.value.type.struct_def->fixed) {
      bounded::TableView bounded_table;
      bounded::StructView bounded_struct;
      const uint8_t* struct_data;
      if (!GetBoundedTableView(table, bounded_table) ||
          !bounded_table.GetStruct(fd.value.offset,
                                   fd.value.type.struct_def->bytesize,
                                   bounded_struct)) {
        return "invalid inline FlatBuffer struct";
      }
      if (CanPrintBoundedFixedStruct(*fd.value.type.struct_def)) {
        return PrintBoundedFixedStruct(*fd.value.type.struct_def,
                                       bounded_struct, indent);
      }
      if (!bounded_struct.GetSpan(struct_data))
        return "invalid inline FlatBuffer struct";
      val = struct_data;
    } else if (!source_buffer.empty() &&
               fd.value.type.base_type == BASE_TYPE_STRING) {
      bounded::TableView bounded_table;
      bounded::StringView bounded_string;
      const char* string_data;
      size_t string_length;
      if (!GetBoundedTableView(table, bounded_table) ||
          !bounded_table.GetString(fd.value.offset, bounded_string) ||
          !bounded_string.GetSpan(string_data, string_length)) {
        return "invalid FlatBuffer string";
      }
      bool ok = EscapeString(string_data, string_length, &text,
                             opts.allow_non_utf8, opts.natural_utf8);
      return ok ? nullptr : "string contains non-utf8 bytes";
    } else if (fd.flexbuffer && opts.json_nested_flexbuffers) {
      bounded::BufferView flex_buffer;
      if (!GetByteVectorView(fd, table, flex_buffer)) {
        return "invalid nested FlexBuffer";
      }
      bounded::FlexBufferView root;
      if (!bounded::FlexBufferView::Create(flex_buffer, root) ||
          !root.ToString(true, opts.strict_json, text)) {
        return "invalid nested FlexBuffer";
      }
      return nullptr;
    } else if (!source_buffer.empty() &&
               (fd.value.type.base_type == BASE_TYPE_VECTOR ||
                fd.value.type.base_type == BASE_TYPE_VECTOR64) &&
               fd.value.type.VectorType().base_type == BASE_TYPE_STRING) {
      return PrintBoundedStringVectorField(fd, table, indent);
    } else if (!source_buffer.empty() &&
               (fd.value.type.base_type == BASE_TYPE_VECTOR ||
                fd.value.type.base_type == BASE_TYPE_VECTOR64) &&
               IsStruct(fd.value.type.VectorType())) {
      return PrintBoundedFixedStructVectorField(fd, table, indent);
    } else if (!source_buffer.empty() &&
               (fd.value.type.base_type == BASE_TYPE_VECTOR ||
                fd.value.type.base_type == BASE_TYPE_VECTOR64) &&
               IsTable(fd.value.type.VectorType())) {
      return PrintBoundedTableVectorField(fd, table, indent);
    } else if (!source_buffer.empty() &&
               (fd.value.type.base_type == BASE_TYPE_VECTOR ||
                fd.value.type.base_type == BASE_TYPE_VECTOR64) &&
               fd.value.type.VectorType().base_type == BASE_TYPE_UNION) {
      return PrintBoundedUnionVectorField(fd, table, indent);
    } else if (!source_buffer.empty() &&
               (fd.value.type.base_type == BASE_TYPE_VECTOR ||
                fd.value.type.base_type == BASE_TYPE_VECTOR64) &&
               IsScalar(fd.value.type.VectorType().base_type) &&
               !(fd.nested_flatbuffer && opts.json_nested_flatbuffers)) {
      return PrintBoundedScalarVectorField(fd, table, indent);
    } else if (!source_buffer.empty() &&
               fd.value.type.base_type == BASE_TYPE_UNION) {
      bounded::TableView bounded_table;
      bounded::UnionView union_value;
      if (!fd.sibling_union_field ||
          !GetBoundedTableView(table, bounded_table) ||
          !bounded_table.GetUnion<BoundedUnionTag>(
              fd.sibling_union_field->value.offset, fd.value.offset,
              union_value)) {
        return "invalid FlatBuffer union";
      }
      return PrintBoundedUnionValue(union_value, fd.value.type, indent);
    } else if (fd.nested_flatbuffer && opts.json_nested_flatbuffers) {
      bounded::BufferView nested_buffer;
      bounded::TableView bounded_root;
      if (!GetByteVectorView(fd, table, nested_buffer) ||
          !nested_buffer.GetRoot(bounded_root)) {
        return "invalid nested FlatBuffer";
      }
      // Continue from the bounded nested byte span. The outer Table pointer
      // path would re-read the offset and derive a vector data pointer without
      // carrying its extent, even though GetByteVectorView already validated
      // the vector and supplied its bounded subview.
      const bounded::BufferView parent_buffer = source_buffer;
      source_buffer = nested_buffer;
      InvalidateBoundedTableCache();
      const char* error =
          PrintBoundedTableValue(*fd.nested_flatbuffer, bounded_root, indent);
      source_buffer = parent_buffer;
      InvalidateBoundedTableCache();
      return error;
    } else if (!source_buffer.empty() &&
               (fd.value.type.base_type == BASE_TYPE_VECTOR ||
                fd.value.type.base_type == BASE_TYPE_VECTOR64)) {
      if (!ValidateVectorField(fd, table)) return "invalid FlatBuffer vector";
      val = table->GetPointer<const void*>(fd.value.offset);
    } else if (!source_buffer.empty() && IsTable(fd.value.type)) {
      bounded::TableView bounded_table;
      bounded::TableView child_table;
      if (!GetBoundedTableView(table, bounded_table) ||
          !(fd.offset64
                ? bounded_table.GetTable64(fd.value.offset, child_table)
                : bounded_table.GetTable(fd.value.offset, child_table))) {
        return "invalid nested FlatBuffer table";
      }
      return PrintBoundedTableValue(*fd.value.type.struct_def, child_table,
                                    indent);
    } else if (!source_buffer.empty() && !IsStruct(fd.value.type)) {
      // Sized input must never fall through to an unchecked pointer lookup.
      return "unsupported bounded FlatBuffer field";
    } else {
      val = IsStruct(fd.value.type)
                ? table->GetStruct<const void*>(fd.value.offset)
                : table->GetPointer<const void*>(fd.value.offset);
    }
    return PrintOffset(val, fd.value.type, indent, prev_val, -1);
  }

  template <typename T>
  const char* GenBoundedScalarField(const FieldDef& fd, const Table* table,
                                    int indent, int& fieldout) {
    bounded::TableView bounded_table;
    T value{};
    bool present = false;
    if (!GetBoundedTableView(table, bounded_table) ||
        !bounded_table.GetScalarIfPresent(fd.value.offset, value, present)) {
      return "invalid FlatBuffer scalar";
    }
    const bool output_anyway =
        (opts.output_default_scalars_in_json || fd.key) && !fd.deprecated;
    if (!present && !output_anyway) return nullptr;
    if (fieldout++) AddComma();
    AddNewLine();
    AddIndent(indent);
    OutputIdentifier(fd.name);
    if (!opts.protobuf_ascii_alike ||
        (fd.value.type.base_type != BASE_TYPE_STRUCT &&
         fd.value.type.base_type != BASE_TYPE_VECTOR)) {
      text += ':';
    }
    text += ' ';
    if (!present && fd.IsOptional()) {
      text += "null";
    } else {
      if (!present) value = GetFieldDefault<T>(fd);
      PrintScalar(value, fd.value.type, indent);
    }
    return nullptr;
  }

  // Generate text for a struct or table, values separated by commas, indented,
  // and bracketed by "{}"
  const char* GenStruct(const StructDef& struct_def, const Table* table,
                        int indent) {
    text += '{';
    int fieldout = 0;
    const uint8_t* prev_val = nullptr;
    const auto elem_indent = indent + Indent();
    for (auto it = struct_def.fields.vec.begin();
         it != struct_def.fields.vec.end(); ++it) {
      FieldDef& fd = **it;
      if (!struct_def.fixed && !source_buffer.empty() &&
          IsScalar(fd.value.type.base_type)) {
        const char* error = nullptr;
        switch (fd.value.type.base_type) {
#define FLATBUFFERS_TD(ENUM, IDLTYPE, CTYPE, ...)                           \
  case BASE_TYPE_##ENUM:                                                    \
    error = GenBoundedScalarField<CTYPE>(fd, table, elem_indent, fieldout); \
    break;
          FLATBUFFERS_GEN_TYPES_SCALAR(FLATBUFFERS_TD)
#undef FLATBUFFERS_TD
          default:
            return "unsupported bounded FlatBuffer scalar";
        }
        if (error) return error;
        continue;
      }
      bool is_present = struct_def.fixed;
      if (!struct_def.fixed) {
        if (source_buffer.empty()) {
          is_present = table->CheckField(fd.value.offset);
        } else {
          bounded::TableView bounded_table;
          if (!GetBoundedTableView(table, bounded_table) ||
              !bounded_table.HasField(fd.value.offset, is_present)) {
            return "invalid FlatBuffer table";
          }
        }
      }
      auto output_anyway = (opts.output_default_scalars_in_json || fd.key) &&
                           IsScalar(fd.value.type.base_type) && !fd.deprecated;
      if (is_present || output_anyway) {
        if (fieldout++) {
          AddComma();
        }
        AddNewLine();
        AddIndent(elem_indent);
        OutputIdentifier(fd.name);
        if (!opts.protobuf_ascii_alike ||
            (fd.value.type.base_type != BASE_TYPE_STRUCT &&
             fd.value.type.base_type != BASE_TYPE_VECTOR))
          text += ':';
        text += ' ';
        // clang-format off
        switch (fd.value.type.base_type) {
        #define FLATBUFFERS_TD(ENUM, IDLTYPE, CTYPE, ...) \
          case BASE_TYPE_ ## ENUM: { \
            auto err = GenField<CTYPE>(fd, table, struct_def.fixed, elem_indent); \
            if (err) return err; \
            break; }
            FLATBUFFERS_GEN_TYPES_SCALAR(FLATBUFFERS_TD)
        #undef FLATBUFFERS_TD
        // Generate drop-thru case statements for all pointer types:
        #define FLATBUFFERS_TD(ENUM, ...) \
          case BASE_TYPE_ ## ENUM:
              FLATBUFFERS_GEN_TYPES_POINTER(FLATBUFFERS_TD)
              FLATBUFFERS_GEN_TYPE_ARRAY(FLATBUFFERS_TD)
        #undef FLATBUFFERS_TD
            {
              auto err = GenFieldOffset(fd, table, struct_def.fixed, elem_indent, prev_val);
              if (err) return err;
              break;
            }
        }
        // clang-format on
        // Track prev val for use with union types.
        if (struct_def.fixed && source_buffer.empty()) {
          prev_val = reinterpret_cast<const uint8_t*>(table) + fd.value.offset;
        } else if (!source_buffer.empty()) {
          // Bounded union fields read their discriminator from TableView; do
          // not derive an unbounded member pointer when the source has bounds.
          prev_val = nullptr;
        } else {
          prev_val = table->GetAddressOf(fd.value.offset);
        }
      }
    }
    AddNewLine();
    AddIndent(indent);
    text += '}';
    return nullptr;
  }

  JsonPrinter(const Parser& parser, std::string& dest,
              bounded::BufferView source, const Table* root_table,
              const bounded::TableView* root_view)
      : opts(parser.opts),
        text(dest),
        source_buffer(source),
        cached_table_(root_view ? root_table : nullptr),
        cached_bounded_table_(root_view ? *root_view : bounded::TableView()),
        has_cached_table_(root_view != nullptr) {
    text.reserve(1024);  // Reduce amount of inevitable reallocs.
  }

  const IDLOptions& opts;
  std::string& text;
  bounded::BufferView source_buffer;
  mutable const Table* cached_table_;
  mutable bounded::TableView cached_bounded_table_;
  mutable bool has_cached_table_;
};

static const char* GenerateTextImpl(
    const Parser& parser, const Table* table, const StructDef& struct_def,
    std::string* _text,
    bounded::BufferView source_buffer = bounded::BufferView(),
    const bounded::TableView* bounded_table = nullptr) {
  JsonPrinter printer(parser, *_text, source_buffer, table, bounded_table);
  auto err = bounded_table
                 ? printer.PrintBoundedTableValue(struct_def, *bounded_table, 0)
                 : printer.GenStruct(struct_def, table, 0);
  if (err) return err;
  printer.AddNewLine();
  return nullptr;
}

// Generate a text representation of a flatbuffer in JSON format.
// Deprecated: please use `GenTextFromTable`
bool GenerateTextFromTable(const Parser& parser, const void* table,
                           const std::string& table_name, std::string* _text) {
  return GenTextFromTable(parser, table, table_name, _text) != nullptr;
}

// Generate a text representation of a flatbuffer in JSON format.
const char* GenTextFromTable(const Parser& parser, const void* table,
                             const std::string& table_name,
                             std::string* _text) {
  auto struct_def = parser.LookupStruct(table_name);
  if (struct_def == nullptr) {
    return "unknown struct";
  }
  auto root = static_cast<const Table*>(table);
  return GenerateTextImpl(parser, root, *struct_def, _text);
}

const char* GenTextFromTable(const Parser& parser, const void* buffer,
                             size_t length, const void* table,
                             const std::string& table_name,
                             std::string* _text) {
  const StructDef* struct_def = parser.LookupStruct(table_name);
  if (struct_def == nullptr) return "unknown struct";
  bounded::BufferView source(static_cast<const uint8_t*>(buffer), length);
  size_t table_offset = 0;
  bounded::TableView bounded_table;
  if (!source.OffsetOf(static_cast<const uint8_t*>(table), sizeof(soffset_t),
                       table_offset) ||
      !source.GetTableAt(table_offset, bounded_table)) {
    return "invalid FlatBuffer table";
  }
  // The bounded path reads table fields through `bounded_table`; do not keep
  // a raw table pointer in the printer after the address has been validated.
  return GenerateTextImpl(parser, nullptr, *struct_def, _text, source,
                          &bounded_table);
}

// Deprecated: please use `GenText`
const char* GenerateText(const Parser& parser, const void* flatbuffer,
                         std::string* _text) {
  return GenText(parser, flatbuffer, _text);
}

// Generate a text representation of a flatbuffer in JSON format.
const char* GenText(const Parser& parser, const void* flatbuffer,
                    std::string* _text) {
  FLATBUFFERS_ASSERT(parser.root_struct_def_);  // call SetRootType()
  auto root = parser.opts.size_prefixed ? GetSizePrefixedRoot<Table>(flatbuffer)
                                        : GetRoot<Table>(flatbuffer);
  return GenerateTextImpl(parser, root, *parser.root_struct_def_, _text);
}

const char* GenText(const Parser& parser, const void* flatbuffer, size_t length,
                    std::string* _text) {
  FLATBUFFERS_ASSERT(parser.root_struct_def_);  // call SetRootType()
  bounded::TableView bounded_root;
  if (!bounded::BufferView(static_cast<const uint8_t*>(flatbuffer), length)
           .GetRoot(bounded_root, parser.opts.size_prefixed)) {
    return "invalid FlatBuffer root";
  }
  return GenerateTextImpl(
      parser, nullptr, *parser.root_struct_def_, _text,
      bounded::BufferView(static_cast<const uint8_t*>(flatbuffer), length),
      &bounded_root);
}

static std::string TextFileName(const std::string& path,
                                const std::string& file_name) {
  return path + file_name + ".json";
}

// Deprecated: please use `GenTextFile`
const char* GenerateTextFile(const Parser& parser, const std::string& path,
                             const std::string& file_name) {
  return GenTextFile(parser, path, file_name);
}

const char* GenTextFile(const Parser& parser, const std::string& path,
                        const std::string& file_name,
                        const bounded::FlexBufferView& flexbuffer) {
  std::string json;
  if (!flexbuffer.ToString(true, parser.opts.strict_json, json)) {
    return "invalid FlexBuffer";
  }
  return parser.opts.file_saver->SaveFile(TextFileName(path, file_name).c_str(),
                                          json.c_str(), json.size(), true)
             ? nullptr
             : "SaveFile failed";
}

const char* GenTextFile(const Parser& parser, const std::string& path,
                        const std::string& file_name) {
  if (parser.opts.use_flexbuffers) {
    std::string json;
    bounded::FlexBufferView flexbuffer;
    if (!bounded::FlexBufferBuilderViewAccess::Create(parser.flex_builder_,
                                                      flexbuffer) ||
        !flexbuffer.ToString(true, parser.opts.strict_json, json)) {
      return "invalid FlexBuffer";
    }
    return parser.opts.file_saver->SaveFile(
               TextFileName(path, file_name).c_str(), json.c_str(), json.size(),
               true)
               ? nullptr
               : "SaveFile failed";
  }
  if (!parser.builder_.GetSize() || !parser.root_struct_def_) return nullptr;
  std::string text;
  auto err = GenText(parser, parser.builder_.GetBufferPointer(),
                     parser.builder_.GetSize(), &text);
  if (err) return err;
  return parser.opts.file_saver->SaveFile(TextFileName(path, file_name).c_str(),
                                          text, false)
             ? nullptr
             : "SaveFile failed";
}

static std::string TextMakeRule(const Parser& parser, const std::string& path,
                                const std::string& file_name) {
  if (!parser.builder_.GetSize() || !parser.root_struct_def_) return "";
  std::string filebase =
      flatbuffers::StripPath(flatbuffers::StripExtension(file_name));
  std::string make_rule = TextFileName(path, filebase) + ": " + file_name;
  auto included_files =
      parser.GetIncludedFilesRecursive(parser.root_struct_def_->file);
  for (auto it = included_files.begin(); it != included_files.end(); ++it) {
    make_rule += " " + *it;
  }
  return make_rule;
}

namespace {

class TextCodeGenerator : public CodeGenerator {
 public:
  Status GenerateCode(const Parser& parser, const std::string& path,
                      const std::string& filename) override {
    auto err = GenTextFile(parser, path, filename);
    if (err) {
      status_detail = " (" + std::string(err) + ")";
      return Status::ERROR;
    }
    return Status::OK;
  }

  // Generate code from the provided `buffer` of given `length`. The buffer is a
  // serialized reflection.fbs.
  Status GenerateCode(const uint8_t*, int64_t, const CodeGenOptions&) override {
    return Status::NOT_IMPLEMENTED;
  }

  Status GenerateMakeRule(const Parser& parser, const std::string& path,
                          const std::string& filename,
                          std::string& output) override {
    output = TextMakeRule(parser, path, filename);
    return Status::OK;
  }

  Status GenerateGrpcCode(const Parser& parser, const std::string& path,
                          const std::string& filename) override {
    (void)parser;
    (void)path;
    (void)filename;
    return Status::NOT_IMPLEMENTED;
  }

  Status GenerateRootFile(const Parser& parser,
                          const std::string& path) override {
    (void)parser;
    (void)path;
    return Status::NOT_IMPLEMENTED;
  }

  bool IsSchemaOnly() const override { return false; }

  bool SupportsBfbsGeneration() const override { return false; }

  bool SupportsRootFileGeneration() const override { return false; }

  IDLOptions::Language Language() const override { return IDLOptions::kJson; }

  std::string LanguageName() const override { return "text"; }
};

}  // namespace

std::unique_ptr<CodeGenerator> NewTextCodeGenerator() {
  return std::unique_ptr<TextCodeGenerator>(new TextCodeGenerator());
}

}  // namespace flatbuffers
