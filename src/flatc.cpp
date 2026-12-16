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

#include "flatbuffers/flatc.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <list>
#include <memory>
#include <sstream>
#include <string>

#include "annotated_binary_text_gen.h"
#include "binary_annotator.h"
#include "flatbuffers/code_generator.h"
#include "flatbuffers/idl.h"
#include "flatbuffers/stl_emulation.h"
#include "flatbuffers/util.h"

namespace flatbuffers {

namespace {

template <typename T>
bool ReadScalarFromSpan(flatbuffers::span<const uint8_t> bytes, size_t offset,
                        T* out) {
  if (offset > bytes.size() || sizeof(T) > bytes.size() - offset) {
    return false;
  }
  std::array<uint8_t, sizeof(T)> raw;
  for (size_t i = 0; i < sizeof(T); ++i) {
    raw[i] = bytes[offset + i];
  }
  T value;
  std::memcpy(&value, raw.data(), sizeof(T));
  *out = flatbuffers::EndianScalar(value);
  return true;
}

bool HasExpectedIdentifier(flatbuffers::span<const uint8_t> payload,
                           const std::string& expected_identifier) {
  if (expected_identifier.size() < flatbuffers::kFileIdentifierLength) {
    return false;
  }
  if (payload.size() <
      sizeof(flatbuffers::uoffset_t) + flatbuffers::kFileIdentifierLength) {
    return false;
  }
  for (size_t i = 0; i < flatbuffers::kFileIdentifierLength; ++i) {
    if (payload[sizeof(flatbuffers::uoffset_t) + i] !=
        static_cast<uint8_t>(expected_identifier[i])) {
      return false;
    }
  }
  return true;
}

const size_t kMaxVerifyDepth = 64;
const size_t kMaxVerifyTables = 1000000;

class BinarySpanVerifier {
 public:
  BinarySpanVerifier(flatbuffers::span<const uint8_t> payload,
                     const flatbuffers::IDLOptions& opts,
                     const std::string& filename, std::string* error_out,
                     size_t initial_depth = 0, size_t initial_tables = 0)
      : payload_(payload),
        opts_(opts),
        filename_(filename),
        error_out_(error_out),
        depth_(initial_depth),
        num_tables_(initial_tables) {}

  size_t num_tables() const { return num_tables_; }

  bool VerifyStruct(const flatbuffers::StructDef& struct_def, size_t pos) {
    if (!CheckRange(pos, struct_def.bytesize)) {
      return Fail("is truncated for struct \"" + struct_def.name + "\".");
    }
    return true;
  }

  bool VerifyTable(const flatbuffers::StructDef& struct_def, size_t table_pos) {
    if (depth_ >= kMaxVerifyDepth) {
      return Fail("exceeds maximum nesting depth.");
    }
    if (num_tables_ >= kMaxVerifyTables) {
      return Fail("exceeds maximum table count.");
    }
    ++depth_;
    ++num_tables_;
    struct DepthGuard {
      explicit DepthGuard(size_t* d) : depth(d) {}
      ~DepthGuard() { --(*depth); }
      size_t* depth;
    } depth_guard(&depth_);

    flatbuffers::soffset_t vtable_rel = 0;
    if (!ReadScalarFromSpan(payload_, table_pos, &vtable_rel)) {
      return Fail("is truncated at table \"" + struct_def.name + "\".");
    }

    size_t vtable_offset = 0;
    if (vtable_rel >= 0) {
      const size_t rel = static_cast<size_t>(vtable_rel);
      if (rel > table_pos) {
        return Fail("has an out-of-bounds vtable.");
      }
      vtable_offset = table_pos - rel;
    } else {
      const uint64_t rel = static_cast<uint64_t>(-(vtable_rel + 1)) + 1ULL;
      if (rel > static_cast<uint64_t>(payload_.size() - table_pos)) {
        return Fail("has an out-of-bounds vtable.");
      }
      vtable_offset = table_pos + static_cast<size_t>(rel);
    }

    if (!CheckRange(vtable_offset, 2 * sizeof(flatbuffers::voffset_t))) {
      return Fail("has an invalid vtable header.");
    }

    flatbuffers::voffset_t vtable_size = 0;
    flatbuffers::voffset_t table_size = 0;
    if (!ReadScalarFromSpan(payload_, vtable_offset, &vtable_size) ||
        !ReadScalarFromSpan(payload_,
                            vtable_offset + sizeof(flatbuffers::voffset_t),
                            &table_size) ||
        vtable_size < 2 * sizeof(flatbuffers::voffset_t) ||
        (vtable_size % sizeof(flatbuffers::voffset_t)) != 0 ||
        !CheckRange(vtable_offset, vtable_size) ||
        table_size < sizeof(flatbuffers::soffset_t) ||
        !CheckRange(table_pos, table_size)) {
      return Fail("has an invalid vtable header.");
    }

    for (size_t slot = 2 * sizeof(flatbuffers::voffset_t);
         slot < static_cast<size_t>(vtable_size);
         slot += sizeof(flatbuffers::voffset_t)) {
      flatbuffers::voffset_t field_offset = 0;
      if (!ReadScalarFromSpan(payload_, vtable_offset + slot, &field_offset)) {
        return Fail("has an invalid vtable.");
      }
      if (field_offset != 0 &&
          (field_offset < sizeof(flatbuffers::soffset_t) ||
           field_offset >= static_cast<size_t>(table_size))) {
        return Fail("has an out-of-bounds vtable field offset.");
      }
    }

    bool prev_present = false;
    size_t prev_field_pos = 0;
    bool prev_is_utype = false;
    bool prev_is_utype_vector = false;
    bool prev_is_vec64 = false;
    bool prev_is_offset64 = false;

    for (const flatbuffers::FieldDef* fd : struct_def.fields.vec) {
      if (fd == nullptr) continue;

      if (fd->value.offset >= vtable_size) {
        prev_present = false;
        continue;
      }

      flatbuffers::voffset_t field_offset = 0;
      if (!ReadScalarFromSpan(payload_, vtable_offset + fd->value.offset,
                              &field_offset)) {
        return Fail("has an invalid vtable field entry.");
      }
      if (field_offset == 0) {
        prev_present = false;
        continue;
      }

      const flatbuffers::BaseType base_type = fd->value.type.base_type;
      const bool is_vec64 = (base_type == flatbuffers::BASE_TYPE_VECTOR64);
      const bool is_off64 = fd->offset64 || is_vec64;

      size_t field_inline_size = 0;
      if (is_off64 && !flatbuffers::IsScalar(base_type) &&
          !flatbuffers::IsStruct(fd->value.type)) {
        field_inline_size = sizeof(flatbuffers::uoffset64_t);
      } else {
        field_inline_size = flatbuffers::InlineSize(fd->value.type);
      }

      if (field_inline_size == 0 ||
          field_inline_size > static_cast<size_t>(table_size) - field_offset) {
        return Fail("has field \"" + fd->name + "\" exceeding table size.");
      }

      const size_t field_pos = table_pos + static_cast<size_t>(field_offset);

      if (!flatbuffers::IsScalar(base_type)) {
        switch (base_type) {
          case flatbuffers::BASE_TYPE_STRING: {
            size_t str_pos = 0;
            if (!ReadOffset(field_pos, is_off64, &str_pos) ||
                !VerifyString(str_pos)) {
              return false;
            }
            break;
          }
          case flatbuffers::BASE_TYPE_STRUCT: {
            if (fd->value.type.struct_def == nullptr) {
              return Fail("has missing struct definition for field \"" +
                          fd->name + "\".");
            }
            if (fd->value.type.struct_def->fixed) {
              if (!VerifyStruct(*fd->value.type.struct_def, field_pos)) {
                return false;
              }
            } else {
              size_t sub_pos = 0;
              if (!ReadOffset(field_pos, is_off64, &sub_pos) ||
                  !VerifyTable(*fd->value.type.struct_def, sub_pos)) {
                return false;
              }
            }
            break;
          }
          case flatbuffers::BASE_TYPE_UNION: {
            if (!prev_present || !prev_is_utype) {
              return Fail("has union field \"" + fd->name +
                          "\" without a preceding union type.");
            }
            uint8_t union_type_byte = 0;
            if (!ReadScalarFromSpan(payload_, prev_field_pos,
                                    &union_type_byte)) {
              return Fail("has an unreadable union type for field \"" +
                          fd->name + "\".");
            }
            size_t member_pos = 0;
            if (!ReadOffset(field_pos, is_off64, &member_pos) ||
                !VerifyUnionValue(fd->value.type, union_type_byte,
                                  member_pos)) {
              return false;
            }
            break;
          }
          case flatbuffers::BASE_TYPE_VECTOR:
          case flatbuffers::BASE_TYPE_VECTOR64: {
            size_t vec_pos = 0;
            if (!ReadOffset(field_pos, is_off64, &vec_pos)) {
              return false;
            }
            if (fd->value.type.element == flatbuffers::BASE_TYPE_UNION) {
              if (!prev_present || !prev_is_utype_vector) {
                return Fail("has union vector field \"" + fd->name +
                            "\" without a preceding type vector.");
              }
              size_t type_vec_pos = 0;
              if (!ReadOffset(prev_field_pos, prev_is_offset64,
                              &type_vec_pos) ||
                  !VerifyVector(*fd, vec_pos, true, type_vec_pos,
                                prev_is_vec64)) {
                return false;
              }
            } else if (!VerifyVector(*fd, vec_pos, false, 0, false)) {
              return false;
            }
            break;
          }
          default:
            break;
        }
      }

      prev_present = true;
      prev_field_pos = field_pos;
      prev_is_utype = (base_type == flatbuffers::BASE_TYPE_UTYPE);
      prev_is_utype_vector =
          flatbuffers::IsVector(base_type) &&
          fd->value.type.element == flatbuffers::BASE_TYPE_UTYPE;
      prev_is_vec64 = is_vec64;
      prev_is_offset64 = is_off64;
    }

    return true;
  }

 private:
  bool Fail(const std::string& detail) {
    *error_out_ = "binary \"" + filename_ + "\" " + detail;
    return false;
  }

  bool CheckRange(size_t offset, size_t size) const {
    return offset <= payload_.size() && size <= payload_.size() - offset;
  }

  bool ReadOffset(size_t pos, bool is_offset64, size_t* target_out) {
    uint64_t rel = 0;
    if (is_offset64) {
      flatbuffers::uoffset64_t off64 = 0;
      if (!ReadScalarFromSpan(payload_, pos, &off64)) {
        return Fail("has a truncated 64-bit offset.");
      }
      rel = off64;
    } else {
      flatbuffers::uoffset_t off32 = 0;
      if (!ReadScalarFromSpan(payload_, pos, &off32)) {
        return Fail("has a truncated offset.");
      }
      rel = off32;
    }
    if (rel == 0 || rel > static_cast<uint64_t>(payload_.size() - pos)) {
      return Fail("has an out-of-bounds offset.");
    }
    *target_out = pos + static_cast<size_t>(rel);
    return true;
  }

  bool VerifyString(size_t str_pos) {
    flatbuffers::uoffset_t len = 0;
    if (!ReadScalarFromSpan(payload_, str_pos, &len)) {
      return Fail("has a truncated string length.");
    }
    const size_t data_pos = str_pos + sizeof(flatbuffers::uoffset_t);
    const size_t remaining = payload_.size() - data_pos;
    // Require room for `len` bytes plus the mandatory trailing NUL byte.
    if (static_cast<uint64_t>(len) >= static_cast<uint64_t>(remaining)) {
      return Fail("has an out-of-bounds string length.");
    }
    if (payload_[data_pos + static_cast<size_t>(len)] != 0) {
      return Fail("has a non-NUL-terminated string.");
    }
    return true;
  }

  bool VerifyUnionValue(const flatbuffers::Type& union_type, uint8_t type_byte,
                        size_t target_pos) {
    if (union_type.enum_def == nullptr) {
      return Fail("has missing union enum definition.");
    }
    const flatbuffers::EnumVal* ev =
        union_type.enum_def->ReverseLookup(type_byte, true);
    if (ev == nullptr) {
      return Fail("has an unknown union type value.");
    }
    switch (ev->union_type.base_type) {
      case flatbuffers::BASE_TYPE_STRUCT: {
        if (ev->union_type.struct_def == nullptr) {
          return Fail("has missing union struct definition.");
        }
        if (ev->union_type.struct_def->fixed) {
          return VerifyStruct(*ev->union_type.struct_def, target_pos);
        }
        return VerifyTable(*ev->union_type.struct_def, target_pos);
      }
      case flatbuffers::BASE_TYPE_STRING:
        return VerifyString(target_pos);
      default:
        return Fail("has an invalid union member type.");
    }
  }

  bool VerifyNestedFlatBuffer(const flatbuffers::StructDef& nested_root,
                              size_t offset, size_t size) {
    if (size < sizeof(flatbuffers::uoffset_t) || !CheckRange(offset, size)) {
      return Fail("has a truncated nested FlatBuffer.");
    }
    const flatbuffers::span<const uint8_t> nested_span(&payload_[offset], size);
    flatbuffers::uoffset_t nested_root_offset = 0;
    if (!ReadScalarFromSpan(nested_span, 0, &nested_root_offset) ||
        nested_root_offset < sizeof(flatbuffers::uoffset_t) ||
        nested_root_offset > nested_span.size()) {
      return Fail("has an out-of-bounds nested FlatBuffer root offset.");
    }
    BinarySpanVerifier nested_verifier(nested_span, opts_, filename_,
                                       error_out_, depth_, num_tables_);
    const bool ok =
        nested_root.fixed
            ? nested_verifier.VerifyStruct(
                  nested_root, static_cast<size_t>(nested_root_offset))
            : nested_verifier.VerifyTable(
                  nested_root, static_cast<size_t>(nested_root_offset));
    num_tables_ = nested_verifier.num_tables();
    return ok;
  }

  bool VerifyVector(const flatbuffers::FieldDef& fd, size_t vec_pos,
                    bool has_type_vec, size_t type_vec_pos,
                    bool type_vec_is_64) {
    const bool is_vec64 =
        (fd.value.type.base_type == flatbuffers::BASE_TYPE_VECTOR64);
    const size_t len_size = is_vec64 ? sizeof(flatbuffers::uoffset64_t)
                                     : sizeof(flatbuffers::uoffset_t);
    uint64_t vec_len = 0;
    if (is_vec64) {
      flatbuffers::uoffset64_t len64 = 0;
      if (!ReadScalarFromSpan(payload_, vec_pos, &len64)) {
        return Fail("has a truncated 64-bit vector length.");
      }
      vec_len = len64;
    } else {
      flatbuffers::uoffset_t len32 = 0;
      if (!ReadScalarFromSpan(payload_, vec_pos, &len32)) {
        return Fail("has a truncated vector length.");
      }
      vec_len = len32;
    }

    const size_t data_pos = vec_pos + len_size;
    const flatbuffers::Type elem_type = fd.value.type.VectorType();

    size_t elem_size = 0;
    if (flatbuffers::IsStruct(elem_type)) {
      if (elem_type.struct_def == nullptr) {
        return Fail("has missing struct definition for vector field \"" +
                    fd.name + "\".");
      }
      elem_size = elem_type.struct_def->bytesize;
    } else if (elem_type.base_type == flatbuffers::BASE_TYPE_STRING ||
               elem_type.base_type == flatbuffers::BASE_TYPE_STRUCT ||
               elem_type.base_type == flatbuffers::BASE_TYPE_UNION) {
      elem_size = sizeof(flatbuffers::uoffset_t);
    } else if (flatbuffers::IsScalar(elem_type.base_type)) {
      elem_size = flatbuffers::SizeOf(elem_type.base_type);
    }

    if (elem_size == 0) {
      return Fail("has an invalid vector element size.");
    }
    const size_t remaining = payload_.size() - data_pos;
    if (vec_len > static_cast<uint64_t>(remaining / elem_size)) {
      return Fail("has an out-of-bounds vector length.");
    }
    const size_t total_bytes = static_cast<size_t>(vec_len) * elem_size;

    if (fd.flexbuffer && opts_.json_nested_flexbuffers &&
        elem_type.base_type == flatbuffers::BASE_TYPE_UCHAR &&
        total_bytes > 0) {
      std::vector<uint8_t> reuse_tracker;
      if (!flexbuffers::VerifyBuffer(&payload_[data_pos], total_bytes,
                                     &reuse_tracker)) {
        return Fail("has an invalid nested FlexBuffer.");
      }
    }

    if (fd.nested_flatbuffer != nullptr && opts_.json_nested_flatbuffers &&
        elem_type.base_type == flatbuffers::BASE_TYPE_UCHAR) {
      if (!VerifyNestedFlatBuffer(*fd.nested_flatbuffer, data_pos,
                                  total_bytes)) {
        return false;
      }
    }

    if (elem_type.base_type == flatbuffers::BASE_TYPE_STRING) {
      for (size_t i = 0; i < static_cast<size_t>(vec_len); ++i) {
        size_t str_pos = 0;
        if (!ReadOffset(data_pos + i * sizeof(flatbuffers::uoffset_t), false,
                        &str_pos) ||
            !VerifyString(str_pos)) {
          return false;
        }
      }
    } else if (elem_type.base_type == flatbuffers::BASE_TYPE_STRUCT &&
               !flatbuffers::IsStruct(elem_type)) {
      if (elem_type.struct_def == nullptr) {
        return Fail("has missing table definition for vector field \"" +
                    fd.name + "\".");
      }
      for (size_t i = 0; i < static_cast<size_t>(vec_len); ++i) {
        size_t tbl_pos = 0;
        if (!ReadOffset(data_pos + i * sizeof(flatbuffers::uoffset_t), false,
                        &tbl_pos) ||
            !VerifyTable(*elem_type.struct_def, tbl_pos)) {
          return false;
        }
      }
    } else if (elem_type.base_type == flatbuffers::BASE_TYPE_UNION) {
      if (!has_type_vec) {
        return Fail("has union vector without type vector.");
      }
      const size_t type_len_size = type_vec_is_64
                                       ? sizeof(flatbuffers::uoffset64_t)
                                       : sizeof(flatbuffers::uoffset_t);
      uint64_t type_vec_len = 0;
      if (type_vec_is_64) {
        flatbuffers::uoffset64_t tlen64 = 0;
        if (!ReadScalarFromSpan(payload_, type_vec_pos, &tlen64)) {
          return Fail("has a truncated union type vector length.");
        }
        type_vec_len = tlen64;
      } else {
        flatbuffers::uoffset_t tlen32 = 0;
        if (!ReadScalarFromSpan(payload_, type_vec_pos, &tlen32)) {
          return Fail("has a truncated union type vector length.");
        }
        type_vec_len = tlen32;
      }
      const size_t type_data_pos = type_vec_pos + type_len_size;
      if (type_vec_len != vec_len ||
          !CheckRange(type_data_pos, static_cast<size_t>(vec_len))) {
        return Fail("has a mismatched or truncated union type vector.");
      }
      for (size_t i = 0; i < static_cast<size_t>(vec_len); ++i) {
        const uint8_t u_type = payload_[type_data_pos + i];
        size_t member_pos = 0;
        if (!ReadOffset(data_pos + i * sizeof(flatbuffers::uoffset_t), false,
                        &member_pos) ||
            !VerifyUnionValue(elem_type, u_type, member_pos)) {
          return false;
        }
      }
    }

    return true;
  }

  flatbuffers::span<const uint8_t> payload_;
  const flatbuffers::IDLOptions& opts_;
  const std::string& filename_;
  std::string* error_out_;
  size_t depth_;
  size_t num_tables_;
};

bool ValidateBinaryFlatBuffer(flatbuffers::span<const uint8_t> binary_data,
                              const std::string& filename,
                              const flatbuffers::Parser& parser,
                              bool size_prefixed, bool raw_binary,
                              size_t* push_size_out, std::string* error_out) {
  if (!raw_binary && parser.file_identifier_.empty()) {
    *error_out = "current schema has no file_identifier: cannot test if \"" +
                 filename +
                 "\" matches the schema, use --raw-binary to read this file"
                 " anyway.";
    return false;
  }

  const size_t prefix_size = size_prefixed ? sizeof(flatbuffers::uoffset_t) : 0;
  if (binary_data.size() < prefix_size + sizeof(flatbuffers::uoffset_t)) {
    *error_out = "binary \"" + filename + "\" is too short to be a FlatBuffer.";
    return false;
  }

  size_t payload_offset = 0;
  size_t payload_size = binary_data.size();
  if (size_prefixed) {
    flatbuffers::uoffset_t prefixed_size = 0;
    if (!ReadScalarFromSpan(binary_data, 0, &prefixed_size) ||
        prefixed_size > binary_data.size() - prefix_size) {
      *error_out =
          "binary \"" + filename + "\" size prefix exceeds buffer length.";
      return false;
    }
    payload_offset = prefix_size;
    payload_size = prefixed_size;
  }

  if (payload_size < sizeof(flatbuffers::uoffset_t)) {
    *error_out = "binary \"" + filename + "\" is too short to be a FlatBuffer.";
    return false;
  }

  const flatbuffers::span<const uint8_t> payload(&binary_data[payload_offset],
                                                 payload_size);

  if (!raw_binary && !HasExpectedIdentifier(payload, parser.file_identifier_)) {
    *error_out = "binary \"" + filename +
                 "\" does not have expected file_identifier \"" +
                 parser.file_identifier_ +
                 "\", use --raw-binary to read this file anyway.";
    return false;
  }

  flatbuffers::uoffset_t root_offset = 0;
  if (!ReadScalarFromSpan(payload, 0, &root_offset) ||
      root_offset < sizeof(flatbuffers::uoffset_t) ||
      root_offset > payload.size()) {
    *error_out =
        "binary \"" + filename + "\" has an out-of-bounds root offset.";
    return false;
  }

  if (parser.root_struct_def_ != nullptr) {
    BinarySpanVerifier verifier(payload, parser.opts, filename, error_out);
    const size_t root_pos = static_cast<size_t>(root_offset);
    if (parser.root_struct_def_->fixed) {
      if (!verifier.VerifyStruct(*parser.root_struct_def_, root_pos)) {
        return false;
      }
    } else {
      if (!verifier.VerifyTable(*parser.root_struct_def_, root_pos)) {
        return false;
      }
    }
  }

  *push_size_out =
      size_prefixed ? (prefix_size + payload_size) : binary_data.size();
  return true;
}

bool ParseFileIntoParser(flatbuffers::Parser& parser,
                         const std::string& filename,
                         const std::string& contents,
                         const std::vector<const char*>& include_directories) {
  auto local_include_directory = flatbuffers::StripFileName(filename);

  std::vector<const char*> inc_directories;
  inc_directories.reserve(include_directories.size() + 2);
  inc_directories.insert(inc_directories.end(), include_directories.begin(),
                         include_directories.end());
  inc_directories.push_back(local_include_directory.c_str());
  inc_directories.push_back(nullptr);

  return parser.Parse(contents.c_str(), inc_directories.data(),
                      filename.c_str());
}

enum class ConformLoadStatus { OK, ERROR_WITH_USAGE, ERROR_NO_USAGE };

ConformLoadStatus LoadConformSchema(const FlatCOptions& options,
                                    flatbuffers::Parser* conform_parser,
                                    std::string* error_out,
                                    std::string* warn_out) {
  conform_parser->opts.lang_to_generate = options.opts.lang_to_generate;
  if (options.conform_to_schema.empty()) {
    return ConformLoadStatus::OK;
  }

  std::string contents;
  if (!flatbuffers::LoadFile(options.conform_to_schema.c_str(), true,
                             &contents)) {
    *error_out = "unable to load schema: " + options.conform_to_schema;
    return ConformLoadStatus::ERROR_WITH_USAGE;
  }

  if (flatbuffers::GetExtension(options.conform_to_schema) ==
      reflection::SchemaExtension()) {
    if (!conform_parser->Deserialize(
            reinterpret_cast<const uint8_t*>(contents.data()),
            contents.size())) {
      *error_out = "failed to load binary schema: " + options.conform_to_schema;
      return ConformLoadStatus::ERROR_NO_USAGE;
    }
    return ConformLoadStatus::OK;
  }

  if (!ParseFileIntoParser(*conform_parser, options.conform_to_schema, contents,
                           options.conform_include_directories)) {
    *error_out = conform_parser->error_;
    return ConformLoadStatus::ERROR_NO_USAGE;
  }
  if (!conform_parser->error_.empty()) {
    *warn_out = conform_parser->error_;
  }
  return ConformLoadStatus::OK;
}

}  // namespace

static const char* FLATC_VERSION() { return FLATBUFFERS_VERSION(); }

void FlatCompiler::ParseFile(
    flatbuffers::Parser& parser, const std::string& filename,
    const std::string& contents,
    const std::vector<const char*>& include_directories) const {
  if (!ParseFileIntoParser(parser, filename, contents, include_directories)) {
    Error(parser.error_, false, false);
    return;
  }
  if (!parser.error_.empty()) {
    Warn(parser.error_, false);
  }
}

void FlatCompiler::LoadBinarySchema(flatbuffers::Parser& parser,
                                    const std::string& filename,
                                    const std::string& contents) {
  if (!parser.Deserialize(reinterpret_cast<const uint8_t*>(contents.data()),
                          contents.size())) {
    Error("failed to load binary schema: " + filename, false, false);
  }
}

void FlatCompiler::Warn(const std::string& warn, bool show_exe_name) const {
  if (params_.warn_fn) {
    params_.warn_fn(this, warn, show_exe_name);
  }
}

void FlatCompiler::Error(const std::string& err, bool usage,
                         bool show_exe_name) const {
  if (params_.error_fn) {
    params_.error_fn(this, err, usage, show_exe_name);
  }
}

const static FlatCOption flatc_options[] = {
    {"o", "", "PATH", "Prefix PATH to all generated files."},
    {"I", "", "PATH", "Search for includes in the specified path."},
    {"M", "", "", "Print make rules for generated files."},
    {"", "version", "", "Print the version number of flatc and exit."},
    {"h", "help", "", "Prints this help text and exit."},
    {"", "strict-json", "",
     "Strict JSON: field names must be / will be quoted, no trailing commas in "
     "tables/vectors."},
    {"", "allow-non-utf8", "",
     "Pass non-UTF-8 input through parser and emit nonstandard \\x escapes in "
     "JSON. (Default is to raise parse error on non-UTF-8 input.)"},
    {"", "natural-utf8", "",
     "Output strings with UTF-8 as human-readable strings. By default, UTF-8 "
     "characters are printed as \\uXXXX escapes."},
    {"", "defaults-json", "",
     "Output fields whose value is the default when writing JSON"},
    {"", "unknown-json", "",
     "Allow fields in JSON that are not defined in the schema. These fields "
     "will be discarded when generating binaries."},
    {"", "no-prefix", "",
     "Don't prefix enum values with the enum type in C++."},
    {"", "scoped-enums", "",
     "Use C++11 style scoped and strongly typed enums. Also implies "
     "--no-prefix."},
    {"", "no-emit-min-max-enum-values", "",
     "Disable generation of MIN and MAX enumerated values for scoped enums "
     "and prefixed enums."},
    {"", "swift-implementation-only", "",
     "Adds a @_implementationOnly to swift imports"},
    {"", "gen-includes", "",
     "(deprecated), this is the default behavior. If the original behavior is "
     "required (no include statements) use --no-includes."},
    {"", "no-includes", "",
     "Don't generate include statements for included schemas the generated "
     "file depends on (C++, Python, Proto-to-Fbs)."},
    {"", "gen-mutable", "",
     "Generate accessors that can mutate buffers in-place."},
    {"", "gen-onefile", "",
     "Generate a single output file for C#, Go, Java, Kotlin and Python. "
     "Implies --no-include."},
    {"", "gen-name-strings", "",
     "Generate type name functions for C++ and Rust."},
    {"", "gen-object-api", "", "Generate an additional object-based API."},
    {"", "gen-compare", "", "Generate operator== for object-based API types."},
    {"", "gen-nullable", "",
     "Add Clang _Nullable for C++ pointer. or @Nullable for Java"},
    {"", "java-package-prefix", "",
     "Add a prefix to the generated package name for Java."},
    {"", "java-checkerframework", "", "Add @Pure for Java."},
    {"", "gen-generated", "", "Add @Generated annotation for Java."},
    {"", "gen-jvmstatic", "",
     "Add @JvmStatic annotation for Kotlin methods in companion object for "
     "interop from Java to Kotlin."},
    {"", "gen-all", "",
     "Generate not just code for the current schema files, but for all files "
     "it "
     "includes as well. If the language uses a single file for output (by "
     "default the case for C++ and JS), all code will end up in this one "
     "file."},
    {"", "gen-json-emit", "",
     "Generates encoding code which emits Flatbuffers into JSON"},
    {"", "cpp-include", "", "Adds an #include in generated file."},
    {"", "cpp-ptr-type", "T",
     "Set object API pointer type (default std::unique_ptr)."},
    {"", "cpp-str-type", "T",
     "Set object API string type (default std::string). T::c_str(), "
     "T::length() "
     "and T::empty() must be supported. The custom type also needs to be "
     "constructible from std::string (see the --cpp-str-flex-ctor option to "
     "change this behavior)"},
    {"", "cpp-str-flex-ctor", "",
     "Don't construct custom string types by passing std::string from "
     "Flatbuffers, but (char* + length)."},
    {"", "cpp-field-case-style", "STYLE",
     "Generate C++ fields using selected case style. Supported STYLE values: * "
     "'unchanged' - leave unchanged (default) * 'upper' - schema snake_case "
     "emits UpperCamel; * 'lower' - schema snake_case emits lowerCamel."},
    {"", "cpp-std", "CPP_STD",
     "Generate a C++ code using features of selected C++ standard. Supported "
     "CPP_STD values: * 'c++0x' - generate code compatible with old compilers; "
     "'c++11' - use C++11 code generator (default); * 'c++17' - use C++17 "
     "features in generated code (experimental)."},
    {"", "cpp-static-reflection", "",
     "When using C++17, generate extra code to provide compile-time (static) "
     "reflection of Flatbuffers types. Requires --cpp-std to be \"c++17\" or "
     "higher."},
    {"", "object-prefix", "PREFIX",
     "Customize class prefix for C++ object-based API."},
    {"", "object-suffix", "SUFFIX",
     "Customize class suffix for C++ object-based API. Default Value is "
     "\"T\"."},
    {"", "go-namespace", "", "Generate the overriding namespace in Golang."},
    {"", "go-import", "IMPORT",
     "Generate the overriding import for flatbuffers in Golang (default is "
     "\"github.com/google/flatbuffers/go\")."},
    {"", "go-module-name", "",
     "Prefix local import paths of generated go code with the module name"},
    {"", "raw-binary", "",
     "Allow binaries without file_identifier to be read. This may crash flatc "
     "given a mismatched schema."},
    {"", "size-prefixed", "", "Input binaries are size prefixed buffers."},
    {"", "proto-namespace-suffix", "SUFFIX",
     "Add this namespace to any flatbuffers generated from protobufs."},
    {"", "oneof-union", "", "Translate .proto oneofs to flatbuffer unions."},
    {"", "keep-proto-id", "", "Keep protobuf field ids in generated fbs file."},
    {"", "proto-id-gap", "",
     "Action that should be taken when a gap between protobuf ids found. "
     "Supported values: * "
     "'nop' - do not care about gap * 'warn' - A warning message will be shown "
     "about the gap in protobuf ids"
     "(default) "
     "* 'error' - An error message will be shown and the fbs generation will "
     "be "
     "interrupted."},
    {"", "grpc", "", "Generate GRPC interfaces for the specified languages."},
    {"", "schema", "", "Serialize schemas instead of JSON (use with -b)."},
    {"", "bfbs-filenames", "PATH",
     "Sets the root path where reflection filenames in reflection.fbs are "
     "relative to. The 'root' is denoted with  `//`. E.g. if PATH=/a/b/c "
     "then /a/d/e.fbs will be serialized as //../d/e.fbs. (PATH defaults to "
     "the "
     "directory of the first provided schema file."},
    {"", "bfbs-absolute-paths", "",
     "Uses absolute paths instead of relative paths in the BFBS output."},
    {"", "bfbs-comments", "", "Add doc comments to the binary schema files."},
    {"", "bfbs-builtins", "",
     "Add builtin attributes to the binary schema files."},
    {"", "bfbs-gen-embed", "",
     "Generate code to embed the bfbs schema to the source."},
    {"", "conform", "FILE",
     "Specify a schema the following schemas should be an evolution of. Gives "
     "errors if not."},
    {"", "conform-includes", "PATH",
     "Include path for the schema given with --conform PATH"},
    {"", "filename-suffix", "SUFFIX",
     "The suffix appended to the generated file names (Default is "
     "'_generated')."},
    {"", "filename-ext", "EXT",
     "The extension appended to the generated file names. Default is "
     "language-specific (e.g., '.h' for C++)"},
    {"", "include-prefix", "PATH",
     "Prefix this PATH to any generated include statements."},
    {"", "keep-prefix", "",
     "Keep original prefix of schema include statement."},
    {"", "reflect-types", "",
     "Add minimal type reflection to code generation."},
    {"", "reflect-names", "", "Add minimal type/name reflection."},
    {"", "rust-serialize", "",
     "Implement serde::Serialize on generated Rust types."},
    {"", "rust-module-root-file", "",
     "Generate rust code in individual files with a module root file."},
    {"", "root-type", "T", "Select or override the default root_type."},
    {"", "require-explicit-ids", "",
     "When parsing schemas, require explicit ids (id: x)."},
    {"", "force-defaults", "",
     "Emit default values in binary output from JSON"},
    {"", "force-empty", "",
     "When serializing from object API representation, force strings and "
     "vectors to empty rather than null."},
    {"", "force-empty-vectors", "",
     "When serializing from object API representation, force vectors to empty "
     "rather than null."},
    {"", "flexbuffers", "",
     "Used with \"binary\" and \"json\" options, it generates data using "
     "schema-less FlexBuffers."},
    {"", "no-warnings", "", "Inhibit all warnings messages."},
    {"", "warnings-as-errors", "", "Treat all warnings as errors."},
    {"", "cs-global-alias", "",
     "Prepend \"global::\" to all user generated csharp classes and "
     "structs."},
    {"", "cs-gen-json-serializer", "",
     "Allows (de)serialization of JSON text in the Object API. (requires "
     "--gen-object-api)."},
    {"", "json-nested-bytes", "",
     "Allow a nested_flatbuffer field to be parsed as a vector of bytes "
     "in JSON, which is unsafe unless checked by a verifier afterwards."},
    {"", "ts-flat-files", "", "(deprecated) Alias for --gen-all."},
    {"", "ts-entry-points", "", "(deprecated) Alias for --gen-all."},
    {"", "annotate-sparse-vectors", "", "Don't annotate every vector element."},
    {"", "annotate", "SCHEMA",
     "Annotate the provided BINARY_FILE with the specified SCHEMA file."},
    {"", "no-leak-private-annotation", "",
     "Prevents multiple type of annotations within a Fbs SCHEMA file. "
     "Currently this is required to generate private types in Rust"},
    {"", "python-no-type-prefix-suffix", "",
     "Skip emission of Python functions that are prefixed with typenames"},
    {"", "python-typing", "", "Generate Python type annotations"},
    {"", "python-version", "", "Generate code for the given Python version."},
    {"", "python-decode-obj-api-strings", "",
     "Decode bytes to strings for the Python Object API"},
    {"", "python-gen-numpy", "", "Whether to generate numpy helpers."},
    {"", "ts-omit-entrypoint", "",
     "Omit emission of namespace entrypoint file"},
    {"", "ts-undefined-for-optionals", "",
     "Whether to generate undefined values instead of null values for missing "
     "optional keys"},
    {"", "file-names-only", "",
     "Print out generated file names without writing to the files"},
    {"", "grpc-filename-suffix", "SUFFIX",
     "The suffix for the generated file names (Default is '.fb')."},
    {"", "grpc-additional-header", "",
     "Additional headers to prepend to the generated files."},
    {"", "grpc-use-system-headers", "",
     "Use <> for headers included from the generated code."},
    {"", "grpc-search-path", "PATH", "Prefix to any gRPC includes."},
    {"", "grpc-python-typed-handlers", "",
     "The handlers will use the generated classes rather than raw bytes."},
    {"", "grpc-callback-api", "",
     "Generate gRPC code using the callback (reactor) API instead of legacy "
     "sync/async."},
};

auto cmp = [](FlatCOption a, FlatCOption b) { return a.long_opt < b.long_opt; };
static std::set<FlatCOption, decltype(cmp)> language_options(cmp);

static void AppendTextWrappedString(std::stringstream& ss,
                                    const std::string& text, size_t max_col,
                                    size_t start_col) {
  if (start_col >= max_col) {
    ss << text;
    return;
  }
  const size_t max_line_length = max_col - start_col;
  size_t pos = 0;
  while (text.length() - pos > max_line_length) {
    const size_t search_end = pos + max_line_length;
    const size_t found = text.rfind(' ', search_end);
    const size_t ideal_break_location =
        (found != std::string::npos && found >= pos) ? (found - pos)
                                                     : std::string::npos;
    const size_t length = std::min(max_line_length, ideal_break_location);
    ss << text.substr(pos, length) << "\n";
    ss << std::string(start_col, ' ');
    const bool skip_space =
        (ideal_break_location < max_line_length) || (text[pos + length] == ' ');
    pos += skip_space ? (length + 1) : length;
  }
  ss << text.substr(pos);
}

static void AppendOption(std::stringstream& ss, const FlatCOption& option,
                         size_t max_col, size_t min_col_for_description) {
  size_t chars = 2;
  ss << "  ";
  if (!option.short_opt.empty()) {
    chars += 2 + option.short_opt.length();
    ss << "-" << option.short_opt;
    if (!option.long_opt.empty()) {
      chars++;
      ss << ",";
    }
    ss << " ";
  }
  if (!option.long_opt.empty()) {
    chars += 3 + option.long_opt.length();
    ss << "--" << option.long_opt << " ";
  }
  if (!option.parameter.empty()) {
    chars += 1 + option.parameter.length();
    ss << option.parameter << " ";
  }
  size_t start_of_description = chars;
  if (start_of_description > min_col_for_description) {
    ss << "\n";
    start_of_description = min_col_for_description;
    ss << std::string(start_of_description, ' ');
  } else {
    while (start_of_description < min_col_for_description) {
      ss << " ";
      start_of_description++;
    }
  }
  if (!option.description.empty()) {
    std::string description = option.description;
    AppendTextWrappedString(ss, description, max_col, start_of_description);
  }
  ss << "\n";
}

static void AppendShortOption(std::stringstream& ss,
                              const FlatCOption& option) {
  if (!option.short_opt.empty()) {
    ss << "-" << option.short_opt;
    if (!option.long_opt.empty()) {
      ss << "|";
    }
  }
  if (!option.long_opt.empty()) {
    ss << "--" << option.long_opt;
  }
}

std::string FlatCompiler::GetShortUsageString(
    const std::string& program_name) const {
  std::stringstream ss;
  ss << "Usage: " << program_name << " [";

  bool first = true;
  for (const FlatCOption& option : language_options) {
    if (!first) ss << ", ";
    first = false;
    AppendShortOption(ss, option);
  }

  for (const FlatCOption& option : flatc_options) {
    if (!first) ss << ", ";
    first = false;
    AppendShortOption(ss, option);
  }

  ss << "]... FILE... [-- BINARY_FILE...]";
  std::string help = ss.str();
  std::stringstream ss_textwrap;
  AppendTextWrappedString(ss_textwrap, help, 80, 0);
  return ss_textwrap.str();
}

std::string FlatCompiler::GetUsageString(
    const std::string& program_name) const {
  std::stringstream ss;
  ss << "Usage: " << program_name
     << " [OPTION]... FILE... [-- BINARY_FILE...]\n";

  for (const FlatCOption& option : language_options) {
    AppendOption(ss, option, 80, 25);
  }
  ss << "\n";

  for (const FlatCOption& option : flatc_options) {
    AppendOption(ss, option, 80, 25);
  }
  ss << "\n";

  std::string files_description =
      "FILEs may be schemas (must end in .fbs), binary schemas (must end in "
      ".bfbs) or JSON files (conforming to preceding schema). BINARY_FILEs "
      "after the -- must be binary flatbuffer format files. Output files are "
      "named using the base file name of the input, and written to the current "
      "directory or the path given by -o. example: " +
      program_name + " -c -b schema1.fbs schema2.fbs data.json";
  AppendTextWrappedString(ss, files_description, 80, 0);
  ss << "\n";
  return ss.str();
}

void FlatCompiler::AnnotateBinaries(const uint8_t* binary_schema,
                                    const uint64_t binary_schema_size,
                                    const FlatCOptions& options) {
  const std::string& schema_filename = options.annotate_schema;
  if (binary_schema == nullptr || binary_schema_size == 0) {
    Error("could not parse a value binary schema from: " + schema_filename);
    return;
  }

  for (const std::string& filename : options.filenames) {
    std::string binary_contents;
    if (!flatbuffers::LoadFile(filename.c_str(), true, &binary_contents)) {
      Warn("unable to load binary file: " + filename);
      continue;
    }

    const flatbuffers::span<const uint8_t> binary(
        reinterpret_cast<const uint8_t*>(binary_contents.data()),
        binary_contents.size());
    const bool is_size_prefixed = options.opts.size_prefixed;

    flatbuffers::BinaryAnnotator binary_annotator(
        binary_schema, binary_schema_size, binary.data(), binary.size(),
        is_size_prefixed);

    auto annotations = binary_annotator.Annotate();

    flatbuffers::AnnotatedBinaryTextGenerator::Options text_gen_opts;
    text_gen_opts.include_vector_contents =
        options.annotate_include_vector_contents;

    // TODO(dbaileychess): Right now we just support a single text-based
    // output of the annotated binary schema, which we generate here. We
    // could output the raw annotations instead and have third-party tools
    // use them to generate their own output.
    flatbuffers::AnnotatedBinaryTextGenerator text_generator(
        text_gen_opts, annotations, binary.data(), binary.size());

    text_generator.Generate(filename, schema_filename);
  }
}

FlatCOptions FlatCompiler::ParseFromCommandLineArguments(int argc,
                                                         const char** argv) {
  FlatCOptions options;

  if (argc <= 0 || argv == nullptr) {
    Error("Need to provide at least one argument.");
    return options;
  }

  const flatbuffers::span<const char* const> args(argv,
                                                  static_cast<size_t>(argc));

  if (args.size() <= 1) {
    Error("Need to provide at least one argument.");
    return options;
  }

  options.program_name = args[0] != nullptr ? std::string(args[0]) : "";

  IDLOptions& opts = options.opts;

  size_t argi = 1;
  auto next_arg = [&](const std::string& error_msg, std::string* out) -> bool {
    if (argi + 1 >= args.size() || args[argi + 1] == nullptr) {
      Error(error_msg, true);
      return false;
    }
    ++argi;
    *out = args[argi];
    return true;
  };

  for (; argi < args.size(); argi++) {
    if (args[argi] == nullptr) {
      Error("null commandline argument", true);
      return options;
    }
    std::string arg = args[argi];
    if (!arg.empty() && arg[0] == '-') {
      if (options.filenames.size() && (arg.size() < 2 || arg[1] != '-')) {
        Error("invalid option location: " + arg, true);
        return options;
      }
      if (arg == "-o") {
        std::string val;
        if (!next_arg("missing path following: " + arg, &val)) return options;
        options.output_path =
            flatbuffers::ConCatPathFileName(flatbuffers::PosixPath(val), "");
      } else if (arg == "-I") {
        std::string val;
        if (!next_arg("missing path following: " + arg, &val)) return options;
        options.include_directories_storage.push_back(
            flatbuffers::PosixPath(val));
        options.include_directories.push_back(
            options.include_directories_storage.back().c_str());
      } else if (arg == "--bfbs-filenames") {
        if (!next_arg("missing path following: " + arg, &opts.project_root)) {
          return options;
        }
        if (!DirExists(opts.project_root.c_str())) {
          Error(arg + " is not a directory: " + opts.project_root);
          return options;
        }
      } else if (arg == "--conform") {
        std::string val;
        if (!next_arg("missing path following: " + arg, &val)) return options;
        options.conform_to_schema = flatbuffers::PosixPath(val);
      } else if (arg == "--conform-includes") {
        std::string val;
        if (!next_arg("missing path following: " + arg, &val)) return options;
        options.include_directories_storage.push_back(
            flatbuffers::PosixPath(val));
        options.conform_include_directories.push_back(
            options.include_directories_storage.back().c_str());
      } else if (arg == "--include-prefix") {
        std::string val;
        if (!next_arg("missing path following: " + arg, &val)) return options;
        opts.include_prefix =
            flatbuffers::ConCatPathFileName(flatbuffers::PosixPath(val), "");
      } else if (arg == "--keep-prefix") {
        opts.keep_prefix = true;
      } else if (arg == "--strict-json") {
        opts.strict_json = true;
      } else if (arg == "--allow-non-utf8") {
        opts.allow_non_utf8 = true;
      } else if (arg == "--natural-utf8") {
        opts.natural_utf8 = true;
      } else if (arg == "--go-namespace") {
        if (!next_arg("missing golang namespace" + arg, &opts.go_namespace)) {
          return options;
        }
      } else if (arg == "--go-import") {
        if (!next_arg("missing golang import" + arg, &opts.go_import)) {
          return options;
        }
      } else if (arg == "--go-module-name") {
        if (!next_arg("missing golang module name" + arg,
                      &opts.go_module_name)) {
          return options;
        }
      } else if (arg == "--defaults-json") {
        opts.output_default_scalars_in_json = true;
      } else if (arg == "--unknown-json") {
        opts.skip_unexpected_fields_in_json = true;
      } else if (arg == "--no-prefix") {
        opts.prefixed_enums = false;
      } else if (arg == "--cpp-minify-enums") {
        opts.cpp_minify_enums = true;
      } else if (arg == "--scoped-enums") {
        opts.prefixed_enums = false;
        opts.scoped_enums = true;
      } else if (arg == "--no-emit-min-max-enum-values") {
        opts.emit_min_max_enum_values = false;
      } else if (arg == "--no-union-value-namespacing") {
        opts.union_value_namespacing = false;
      } else if (arg == "--gen-mutable") {
        opts.mutable_buffer = true;
      } else if (arg == "--gen-name-strings") {
        opts.generate_name_strings = true;
      } else if (arg == "--gen-object-api") {
        opts.generate_object_based_api = true;
      } else if (arg == "--gen-compare") {
        opts.gen_compare = true;
      } else if (arg == "--gen-absl-hash") {
        opts.gen_absl_hash = true;
      } else if (arg == "--cpp-include") {
        std::string val;
        if (!next_arg("missing include following: " + arg, &val)) {
          return options;
        }
        opts.cpp_includes.push_back(val);
      } else if (arg == "--cpp-ptr-type") {
        if (!next_arg("missing type following: " + arg,
                      &opts.cpp_object_api_pointer_type)) {
          return options;
        }
      } else if (arg == "--cpp-str-type") {
        if (!next_arg("missing type following: " + arg,
                      &opts.cpp_object_api_string_type)) {
          return options;
        }
      } else if (arg == "--cpp-str-flex-ctor") {
        opts.cpp_object_api_string_flexible_constructor = true;
      } else if (arg == "--no-cpp-direct-copy") {
        opts.cpp_direct_copy = false;
      } else if (arg == "--cpp-field-case-style") {
        std::string val;
        if (!next_arg("missing case style following: " + arg, &val)) {
          return options;
        }
        if (val == "unchanged")
          opts.cpp_object_api_field_case_style =
              IDLOptions::CaseStyle_Unchanged;
        else if (val == "upper")
          opts.cpp_object_api_field_case_style = IDLOptions::CaseStyle_Upper;
        else if (val == "lower")
          opts.cpp_object_api_field_case_style = IDLOptions::CaseStyle_Lower;
        else {
          Error("unknown case style: " + val, true);
          return options;
        }
      } else if (arg == "--gen-nullable") {
        opts.gen_nullable = true;
      } else if (arg == "--java-package-prefix") {
        if (!next_arg("missing prefix following: " + arg,
                      &opts.java_package_prefix)) {
          return options;
        }
      } else if (arg == "--java-checkerframework") {
        opts.java_checkerframework = true;
      } else if (arg == "--gen-generated") {
        opts.gen_generated = true;
      } else if (arg == "--swift-implementation-only") {
        opts.swift_implementation_only = true;
      } else if (arg == "--gen-json-emit") {
        opts.gen_json_coders = true;
      } else if (arg == "--object-prefix") {
        if (!next_arg("missing prefix following: " + arg,
                      &opts.object_prefix)) {
          return options;
        }
      } else if (arg == "--object-suffix") {
        if (!next_arg("missing suffix following: " + arg,
                      &opts.object_suffix)) {
          return options;
        }
      } else if (arg == "--gen-all") {
        opts.generate_all = true;
        opts.include_dependence_headers = false;
      } else if (arg == "--gen-includes") {
        // Deprecated, remove this option some time in the future.
        Warn("warning: --gen-includes is deprecated (it is now default)\n");
      } else if (arg == "--no-includes") {
        opts.include_dependence_headers = false;
      } else if (arg == "--gen-onefile") {
        opts.one_file = true;
        opts.include_dependence_headers = false;
      } else if (arg == "--raw-binary") {
        options.raw_binary = true;
      } else if (arg == "--size-prefixed") {
        opts.size_prefixed = true;
      } else if (arg == "--") {  // Separator between text and binary inputs.
        options.binary_files_from = options.filenames.size();
      } else if (arg == "--proto-namespace-suffix") {
        if (!next_arg("missing namespace suffix" + arg,
                      &opts.proto_namespace_suffix)) {
          return options;
        }
      } else if (arg == "--oneof-union") {
        opts.proto_oneof_union = true;
      } else if (arg == "--keep-proto-id") {
        opts.keep_proto_id = true;
      } else if (arg == "--proto-id-gap") {
        std::string val;
        if (!next_arg("missing case style following: " + arg, &val)) {
          return options;
        }
        if (val == "nop")
          opts.proto_id_gap_action = IDLOptions::ProtoIdGapAction::NO_OP;
        else if (val == "warn")
          opts.proto_id_gap_action = IDLOptions::ProtoIdGapAction::WARNING;
        else if (val == "error")
          opts.proto_id_gap_action = IDLOptions::ProtoIdGapAction::ERROR;
        else {
          Error("unknown case style: " + val, true);
          return options;
        }
      } else if (arg == "--schema") {
        options.schema_binary = true;
      } else if (arg == "-M") {
        options.print_make_rules = true;
      } else if (arg == "--version") {
        printf("flatc version %s\n", FLATC_VERSION());
        exit(0);
      } else if (arg == "--help" || arg == "-h") {
        printf("%s\n", GetUsageString(options.program_name).c_str());
        exit(0);
      } else if (arg == "--grpc") {
        options.grpc_enabled = true;
      } else if (arg == "--bfbs-comments") {
        opts.binary_schema_comments = true;
      } else if (arg == "--bfbs-builtins") {
        opts.binary_schema_builtins = true;
      } else if (arg == "--bfbs-gen-embed") {
        opts.binary_schema_gen_embed = true;
      } else if (arg == "--bfbs-absolute-paths") {
        opts.binary_schema_absolute_paths = true;
      } else if (arg == "--reflect-types") {
        opts.mini_reflect = IDLOptions::kTypes;
      } else if (arg == "--reflect-names") {
        opts.mini_reflect = IDLOptions::kTypesAndNames;
      } else if (arg == "--rust-serialize") {
        opts.rust_serialize = true;
      } else if (arg == "--rust-module-root-file") {
        opts.rust_module_root_file = true;
      } else if (arg == "--require-explicit-ids") {
        opts.require_explicit_ids = true;
      } else if (arg == "--root-type") {
        if (!next_arg("missing type following: " + arg, &opts.root_type)) {
          return options;
        }
      } else if (arg == "--filename-suffix") {
        if (!next_arg("missing filename suffix: " + arg,
                      &opts.filename_suffix)) {
          return options;
        }
      } else if (arg == "--filename-ext") {
        if (!next_arg("missing filename extension: " + arg,
                      &opts.filename_extension)) {
          return options;
        }
      } else if (arg == "--force-defaults") {
        opts.force_defaults = true;
      } else if (arg == "--force-empty") {
        opts.set_empty_strings_to_null = false;
        opts.set_empty_vectors_to_null = false;
      } else if (arg == "--force-empty-vectors") {
        opts.set_empty_vectors_to_null = false;
      } else if (arg == "--java-primitive-has-method") {
        opts.java_primitive_has_method = true;
      } else if (arg == "--cs-gen-json-serializer") {
        opts.cs_gen_json_serializer = true;
      } else if (arg == "--flexbuffers") {
        opts.use_flexbuffers = true;
      } else if (arg == "--gen-jvmstatic") {
        opts.gen_jvmstatic = true;
      } else if (arg == "--no-warnings") {
        opts.no_warnings = true;
      } else if (arg == "--warnings-as-errors") {
        opts.warnings_as_errors = true;
      } else if (arg == "--cpp-std") {
        if (!next_arg("missing C++ standard specification" + arg,
                      &opts.cpp_std)) {
          return options;
        }
      } else if (arg.rfind("--cpp-std=", 0) == 0) {
        opts.cpp_std = arg.substr(std::string("--cpp-std=").size());
      } else if (arg == "--cpp-static-reflection") {
        opts.cpp_static_reflection = true;
      } else if (arg == "--cs-global-alias") {
        opts.cs_global_alias = true;
      } else if (arg == "--json-nested-bytes") {
        opts.json_nested_legacy_flatbuffers = true;
      } else if (arg == "--ts-flat-files") {
        // deprecated -- just enables generate_all
        Warn("--ts-flat-files is deprecated; use --gen-all instead.\n");
        opts.generate_all = true;
      } else if (arg == "--ts-entry-points") {
        // deprecated -- just enables generate_all
        Warn("--ts-entry-points is deprecated; use --gen-all instead.\n");
        opts.generate_all = true;
      } else if (arg == "--ts-no-import-ext") {
        opts.ts_no_import_ext = true;
      } else if (arg == "--no-leak-private-annotation") {
        opts.no_leak_private_annotations = true;
      } else if (arg == "--python-no-type-prefix-suffix") {
        opts.python_no_type_prefix_suffix = true;
      } else if (arg == "--python-typing") {
        opts.python_typing = true;
      } else if (arg.rfind("--python-version=", 0) == 0) {
        opts.python_version =
            arg.substr(std::string("--python-version=").size());
      } else if (arg == "--python-version") {
        if (!next_arg("missing value following: " + arg,
                      &opts.python_version)) {
          return options;
        }
      } else if (arg == "--python-decode-obj-api-strings") {
        opts.python_decode_obj_api_strings = true;
      } else if (arg == "--python-gen-numpy" ||
                 arg == "--python-gen-numpy=true") {
        opts.python_gen_numpy = true;
      } else if (arg == "--no-python-gen-numpy" ||
                 arg == "--python-gen-numpy=false") {
        opts.python_gen_numpy = false;
      } else if (arg == "--ts-omit-entrypoint") {
        opts.ts_omit_entrypoint = true;
      } else if (arg == "--ts-undefined-for-optionals") {
        opts.ts_undefined_for_optionals = true;
      } else if (arg == "--annotate-sparse-vectors") {
        options.annotate_include_vector_contents = false;
      } else if (arg == "--annotate") {
        std::string val;
        if (!next_arg("missing path following: " + arg, &val)) return options;
        options.annotate_schema = flatbuffers::PosixPath(val);
      } else if (arg == "--file-names-only") {
        options.file_names_only = true;
      } else if (arg == "--grpc-filename-suffix") {
        if (!next_arg("missing gRPC filename suffix: " + arg,
                      &opts.grpc_filename_suffix)) {
          return options;
        }
      } else if (arg.rfind("--grpc-filename-suffix=", 0) == 0) {
        opts.grpc_filename_suffix =
            arg.substr(std::string("--grpc-filename-suffix=").size());
      } else if (arg == "--grpc-additional-header") {
        std::string val;
        if (!next_arg("missing include following: " + arg, &val)) {
          return options;
        }
        opts.grpc_additional_headers.push_back(val);
      } else if (arg.rfind("--grpc-additional-header=", 0) == 0) {
        opts.grpc_additional_headers.push_back(
            arg.substr(std::string("--grpc-additional-header=").size()));
      } else if (arg == "--grpc-search-path") {
        if (!next_arg("missing gRPC search path: " + arg,
                      &opts.grpc_search_path)) {
          return options;
        }
      } else if (arg.rfind("--grpc-search-path=", 0) == 0) {
        opts.grpc_search_path =
            arg.substr(std::string("--grpc-search-path=").size());
      } else if (arg == "--grpc-use-system-headers" ||
                 arg == "--grpc-use-system-headers=true") {
        opts.grpc_use_system_headers = true;
      } else if (arg == "--no-grpc-use-system-headers" ||
                 arg == "--grpc-use-system-headers=false") {
        opts.grpc_use_system_headers = false;
      } else if (arg == "--grpc-python-typed-handlers" ||
                 arg == "--grpc-python-typed-handlers=true") {
        opts.grpc_python_typed_handlers = true;
      } else if (arg == "--no-grpc-python-typed-handlers" ||
                 arg == "--grpc-python-typed-handlers=false") {
        opts.grpc_python_typed_handlers = false;
      } else if (arg == "--grpc-callback-api" ||
                 arg == "--grpc-callback-api=true") {
        opts.grpc_callback_api = true;
      } else if (arg == "--no-grpc-callback-api" ||
                 arg == "--grpc-callback-api=false") {
        opts.grpc_callback_api = false;
      } else {
        if (arg == "--proto") {
          opts.proto_mode = true;
        }

        auto code_generator_it = code_generators_.find(arg);
        if (code_generator_it == code_generators_.end() ||
            !code_generator_it->second) {
          Error("unknown commandline argument: " + arg, true);
          return options;
        }

        std::shared_ptr<CodeGenerator> code_generator =
            code_generator_it->second;

        // TODO(derekbailey): remove in favor of just checking if
        // generators.empty().
        options.any_generator = true;
        opts.lang_to_generate |= code_generator->Language();

        auto is_binary_schema = code_generator->SupportsBfbsGeneration();
        opts.binary_schema_comments = is_binary_schema;
        options.requires_bfbs = is_binary_schema;
        options.generators.push_back(std::move(code_generator));
      }
    } else {
      options.filenames.push_back(flatbuffers::PosixPath(arg));
    }
  }

  ValidateOptions(options);

  return options;
}

void FlatCompiler::ValidateOptions(const FlatCOptions& options) {
  const IDLOptions& opts = options.opts;

  if (!options.filenames.size()) {
    Error("missing input files", false, true);
    return;
  }

  if (opts.proto_mode && options.any_generator) {
    Warn("cannot generate code directly from .proto files", true);
  } else if (!options.any_generator && options.conform_to_schema.empty() &&
             options.annotate_schema.empty()) {
    Error("no options: specify at least one generator.", true);
    return;
  }

  if (opts.cs_gen_json_serializer && !opts.generate_object_based_api) {
    Error(
        "--cs-gen-json-serializer requires --gen-object-api to be set as "
        "well.");
    return;
  }
}

flatbuffers::Parser FlatCompiler::GetConformParser(
    const FlatCOptions& options) {
  flatbuffers::Parser conform_parser;
  std::string err;
  std::string warn;
  const ConformLoadStatus status =
      LoadConformSchema(options, &conform_parser, &err, &warn);
  if (status == ConformLoadStatus::ERROR_WITH_USAGE) {
    Error(err);
  } else if (status == ConformLoadStatus::ERROR_NO_USAGE) {
    Error(err, false, false);
  } else if (!warn.empty()) {
    Warn(warn, false);
  }
  return conform_parser;
}

std::unique_ptr<Parser> FlatCompiler::GenerateCode(const FlatCOptions& options,
                                                   Parser& conform_parser) {
  std::unique_ptr<Parser> parser =
      std::unique_ptr<Parser>(new Parser(options.opts));

  auto parse_file = [&](flatbuffers::Parser& target_parser,
                        const std::string& fname, const std::string& text,
                        const std::vector<const char*>& inc_dirs) -> bool {
    if (!ParseFileIntoParser(target_parser, fname, text, inc_dirs)) {
      Error(target_parser.error_, false, false);
      return false;
    }
    if (!target_parser.error_.empty()) {
      Warn(target_parser.error_, false);
    }
    return true;
  };

  for (auto file_it = options.filenames.begin();
       file_it != options.filenames.end(); ++file_it) {
    IDLOptions opts = options.opts;

    auto& filename = *file_it;
    std::string contents;
    if (!flatbuffers::LoadFile(filename.c_str(), true, &contents)) {
      Error("unable to load file: " + filename);
      return nullptr;
    }

    bool is_binary = static_cast<size_t>(file_it - options.filenames.begin()) >=
                     options.binary_files_from;
    auto ext = flatbuffers::GetExtension(filename);
    const bool is_schema = ext == "fbs" || ext == "proto";
    if (is_schema && opts.project_root.empty()) {
      opts.project_root = StripFileName(filename);
    }
    const bool is_binary_schema = ext == reflection::SchemaExtension();
    if (is_binary) {
      const flatbuffers::span<const uint8_t> binary_data(
          reinterpret_cast<const uint8_t*>(contents.data()), contents.size());
      std::string binary_error;
      size_t push_size = binary_data.size();
      if (!ValidateBinaryFlatBuffer(binary_data, filename, *parser,
                                    opts.size_prefixed, options.raw_binary,
                                    &push_size, &binary_error)) {
        Error(binary_error);
        return nullptr;
      }
      parser->builder_.Clear();
      const size_t pad = (sizeof(flatbuffers::largest_scalar_t) -
                          (push_size % sizeof(flatbuffers::largest_scalar_t))) %
                         sizeof(flatbuffers::largest_scalar_t);
      if (pad) parser->builder_.Pad(pad);
      parser->builder_.PushFlatBuffer(binary_data.data(), push_size);
    } else {
      // Check if file contains 0 bytes.
      if (!opts.use_flexbuffers && !is_binary_schema &&
          contents.find('\0') != std::string::npos) {
        Error("input file appears to be binary: " + filename, true);
        return nullptr;
      }
      if (is_schema || is_binary_schema) {
        // If we're processing multiple schemas, make sure to start each
        // one from scratch. If it depends on previous schemas it must do
        // so explicitly using an include.
        parser.reset(new Parser(opts));
      }
      // Try to parse the file contents (binary schema/flexbuffer/textual
      // schema)
      if (is_binary_schema) {
        if (!parser->Deserialize(
                reinterpret_cast<const uint8_t*>(contents.data()),
                contents.size())) {
          Error("failed to load binary schema: " + filename, false, false);
          return nullptr;
        }
      } else if (opts.use_flexbuffers) {
        if (opts.lang_to_generate == IDLOptions::kJson) {
          const flatbuffers::span<const uint8_t> flex_data(
              reinterpret_cast<const uint8_t*>(contents.data()),
              contents.size());
          std::vector<uint8_t> reuse_tracker;
          if (!flexbuffers::VerifyBuffer(flex_data.data(), flex_data.size(),
                                         &reuse_tracker)) {
            Error("flexbuffers file failed to verify: " + filename, false);
            return nullptr;
          }
          parser->flex_root_ =
              flexbuffers::GetRoot(flex_data.data(), flex_data.size());
        } else {
          parser->flex_builder_.Clear();
          if (!parse_file(*parser, filename, contents,
                          options.include_directories)) {
            return nullptr;
          }
        }
      } else {
        if (!parse_file(*parser, filename, contents,
                        options.include_directories)) {
          return nullptr;
        }
        if (!is_schema && !parser->builder_.GetSize()) {
          // If a file doesn't end in .fbs, it must be json/binary. Ensure we
          // didn't just parse a schema with a different extension.
          Error("input file is neither json nor a .fbs (schema) file: " +
                    filename,
                true);
          return nullptr;
        }
      }
      if ((is_schema || is_binary_schema) &&
          !options.conform_to_schema.empty()) {
        auto err = parser->ConformTo(conform_parser);
        if (!err.empty()) {
          Error("schemas don\'t conform: " + err, false);
          return nullptr;
        }
      }
      if (parser->HasCircularStructDependency()) {
        Error("schema has circular struct dependencies: " + filename, false);
        return nullptr;
      }
      if (options.schema_binary || opts.binary_schema_gen_embed) {
        parser->Serialize();
      }
      if (options.schema_binary) {
        parser->file_extension_ = reflection::SchemaExtension();
      }
    }
    std::string filebase =
        flatbuffers::StripPath(flatbuffers::StripExtension(filename));

    // If one of the generators uses bfbs, serialize the parser and get
    // the serialized buffer and length.
    const uint8_t* bfbs_buffer = nullptr;
    int64_t bfbs_length = 0;
    if (options.requires_bfbs) {
      parser->Serialize();
      bfbs_buffer = parser->builder_.GetBufferPointer();
      bfbs_length = static_cast<int64_t>(parser->builder_.GetSize());
    }

    for (const std::shared_ptr<CodeGenerator>& code_generator :
         options.generators) {
      if (!code_generator) {
        Error("null code generator", false, false);
        return nullptr;
      }
      if (options.print_make_rules) {
        std::string make_rule;
        const CodeGenerator::Status status = code_generator->GenerateMakeRule(
            *parser, options.output_path, filename, make_rule);
        if (status == CodeGenerator::Status::OK && !make_rule.empty()) {
#ifndef FLATBUFFERS_PREFER_PRINTF
          printf("%s\n",
                 flatbuffers::WordWrap(make_rule, 80, " ", " \\").c_str());
#else
          printf("%s\n", make_rule.c_str());
#endif
        } else {
          Error("Cannot generate make rule for " +
                code_generator->LanguageName());
          return nullptr;
        }
      } else {
        if (!options.output_path.empty()) {
          flatbuffers::EnsureDirExists(options.output_path);
        }

        // Prefer bfbs generators if present.
        if (code_generator->SupportsBfbsGeneration()) {
          CodeGenOptions code_gen_options;
          code_gen_options.output_path = options.output_path;
          code_gen_options.file_saver = options.opts.file_saver;

          if (bfbs_buffer == nullptr || bfbs_length <= 0) {
            Error("Unable to generate " + code_generator->LanguageName() +
                  " for " + filebase + " using bfbs generator.");
            return nullptr;
          }
          const CodeGenerator::Status status = code_generator->GenerateCode(
              bfbs_buffer, bfbs_length, code_gen_options);
          if (status != CodeGenerator::Status::OK) {
            Error("Unable to generate " + code_generator->LanguageName() +
                  " for " + filebase + code_generator->status_detail +
                  " using bfbs generator.");
            return nullptr;
          }
        } else {
          if ((!code_generator->IsSchemaOnly() ||
               (is_schema || is_binary_schema)) &&
              code_generator->GenerateCode(*parser, options.output_path,
                                           filebase) !=
                  CodeGenerator::Status::OK) {
            Error("Unable to generate " + code_generator->LanguageName() +
                  " for " + filebase + code_generator->status_detail);
            return nullptr;
          }
        }
      }

      if (options.grpc_enabled) {
        const CodeGenerator::Status status = code_generator->GenerateGrpcCode(
            *parser, options.output_path, filebase);

        if (status == CodeGenerator::Status::NOT_IMPLEMENTED) {
          Warn("GRPC interface generator not implemented for " +
               code_generator->LanguageName());
        } else if (status == CodeGenerator::Status::ERROR) {
          Error("Unable to generate GRPC interface for " +
                code_generator->LanguageName());
          return nullptr;
        }
      }
    }

    if (!opts.root_type.empty()) {
      if (!parser->SetRootType(opts.root_type.c_str())) {
        Error("unknown root type: " + opts.root_type);
        return nullptr;
      } else if (parser->root_struct_def_ && parser->root_struct_def_->fixed) {
        Error("root type must be a table");
        return nullptr;
      }
    }

    // We do not want to generate code for the definitions in this file
    // in any files coming up next.
    parser->MarkGenerated();
  }

  return parser;
}

int FlatCompiler::Compile(const FlatCOptions& options) {
  // TODO(derekbailey): change to std::optional<Parser>
  Parser conform_parser;
  {
    std::string err;
    std::string warn;
    const ConformLoadStatus status =
        LoadConformSchema(options, &conform_parser, &err, &warn);
    if (status == ConformLoadStatus::ERROR_WITH_USAGE) {
      Error(err);
      return -1;
    } else if (status == ConformLoadStatus::ERROR_NO_USAGE) {
      Error(err, false, false);
      return -1;
    } else if (!warn.empty()) {
      Warn(warn, false);
    }
  }

  // TODO(derekbailey): split to own method.
  if (!options.annotate_schema.empty()) {
    const std::string ext = flatbuffers::GetExtension(options.annotate_schema);
    if (!(ext == reflection::SchemaExtension() || ext == "fbs")) {
      Error("Expected a `.bfbs` or `.fbs` schema, got: " +
            options.annotate_schema);
      return -1;
    }

    const bool is_binary_schema = ext == reflection::SchemaExtension();

    std::string schema_contents;
    if (!flatbuffers::LoadFile(options.annotate_schema.c_str(),
                               /*binary=*/is_binary_schema, &schema_contents)) {
      Error("unable to load schema: " + options.annotate_schema);
      return -1;
    }

    const uint8_t* binary_schema = nullptr;
    uint64_t binary_schema_size = 0;

    IDLOptions binary_opts;
    binary_opts.lang_to_generate |= flatbuffers::IDLOptions::kBinary;
    Parser parser(binary_opts);

    if (is_binary_schema) {
      binary_schema = reinterpret_cast<const uint8_t*>(schema_contents.data());
      binary_schema_size = schema_contents.size();
    } else {
      // If we need to generate the .bfbs file from the provided schema file
      // (.fbs)
      if (!ParseFileIntoParser(parser, options.annotate_schema, schema_contents,
                               options.include_directories)) {
        Error(parser.error_, false, false);
        return -1;
      }
      if (!parser.error_.empty()) {
        Warn(parser.error_, false);
      }
      parser.Serialize();

      binary_schema = parser.builder_.GetBufferPointer();
      binary_schema_size = parser.builder_.GetSize();
    }

    if (binary_schema == nullptr || !binary_schema_size) {
      Error("could not parse a value binary schema from: " +
            options.annotate_schema);
      return -1;
    }

    // Annotate the provided files with the binary_schema.
    AnnotateBinaries(binary_schema, binary_schema_size, options);

    // We don't support doing anything else after annotating a binary.
    return 0;
  }

  if (options.generators.empty() && options.conform_to_schema.empty()) {
    Error("No generator registered");
    return -1;
  }

  std::unique_ptr<Parser> parser = GenerateCode(options, conform_parser);
  if (!parser) {
    return -1;
  }

  for (const auto& code_generator : options.generators) {
    if (code_generator && code_generator->SupportsRootFileGeneration()) {
      code_generator->GenerateRootFile(*parser, options.output_path);
    }
  }

  return 0;
}

bool FlatCompiler::RegisterCodeGenerator(
    const FlatCOption& option, std::shared_ptr<CodeGenerator> code_generator) {
  if (!code_generator) {
    Error("null code generator", false, false);
    return false;
  }

  if (!option.short_opt.empty() &&
      code_generators_.find("-" + option.short_opt) != code_generators_.end()) {
    Error("multiple generators registered under: -" + option.short_opt, false,
          false);
    return false;
  }

  if (!option.short_opt.empty()) {
    code_generators_["-" + option.short_opt] = code_generator;
  }

  if (!option.long_opt.empty() &&
      code_generators_.find("--" + option.long_opt) != code_generators_.end()) {
    Error("multiple generators registered under: --" + option.long_opt, false,
          false);
    return false;
  }

  if (!option.long_opt.empty()) {
    code_generators_["--" + option.long_opt] = code_generator;
  }

  language_options.insert(option);

  return true;
}

}  // namespace flatbuffers
