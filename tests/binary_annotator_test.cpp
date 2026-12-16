#include "binary_annotator_test.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "annotated_binary_text_gen.h"
#include "binary_annotator.h"
#include "flatbuffers/flatbuffers.h"
#include "flatbuffers/idl.h"
#include "flatbuffers/reflection.h"
#include "flatbuffers/reflection_generated.h"
#include "flatbuffers/util.h"
#include "test_assert.h"

namespace flatbuffers {
namespace tests {
namespace {

template <typename T>
void WriteLE(std::vector<uint8_t>& buf, const size_t offset, const T value) {
  const T le = EndianScalar(value);
  TEST_ASSERT(offset + sizeof(T) <= buf.size());
  std::memcpy(&buf[offset], &le, sizeof(T));
}

bool HasRegionStatus(const std::map<uint64_t, BinarySection>& sections,
                     const BinaryRegionStatus status) {
  for (const auto& entry : sections) {
    for (const BinaryRegion& region : entry.second.regions) {
      if (region.comment.status == status) {
        return true;
      }
    }
  }
  return false;
}

std::vector<uint8_t> CompileSchemaToBfbs(const char* schema_text) {
  Parser parser;
  TEST_EQ(parser.Parse(schema_text), true);
  parser.Serialize();
  const span<const uint8_t> buf = binary_annotator_internal::MakeSafeSpan(
      parser.builder_.GetBufferPointer(),
      static_cast<uint64_t>(parser.builder_.GetSize()));
  std::vector<uint8_t> out(buf.size());
  for (size_t i = 0; i < buf.size(); ++i) {
    out[i] = buf[i];
  }
  return out;
}

void SafeBuffersHelpersTest() {
  using namespace binary_annotator_internal;

  const uint8_t sample[8] = {0x01, 0x02, 0x03, 0x04, 0x42, 0x00, 0x7F, 0xFF};

  // MakeSafeSpan boundary checks.
  TEST_EQ(MakeSafeSpan(nullptr, static_cast<uint64_t>(8)).size(),
          static_cast<size_t>(0));
  TEST_EQ(MakeSafeSpan(sample, static_cast<uint64_t>(0)).size(),
          static_cast<size_t>(0));
  TEST_EQ(MakeSafeSpan(sample, static_cast<int64_t>(-16)).size(),
          static_cast<size_t>(0));
  TEST_EQ(MakeSafeSpan(sample, static_cast<int64_t>(0)).size(),
          static_cast<size_t>(0));
  const span<const uint8_t> s =
      MakeSafeSpan(sample, static_cast<uint64_t>(sizeof(sample)));
  TEST_EQ(s.size(), sizeof(sample));

  // CheckedAdd overflow checks.
  uint64_t sum = 0;
  const uint64_t u64_max = (std::numeric_limits<uint64_t>::max)();
  TEST_EQ(CheckedAdd(10, 20, &sum), true);
  TEST_EQ(sum, static_cast<uint64_t>(30));
  TEST_EQ(CheckedAdd(u64_max, 0, &sum), true);
  TEST_EQ(sum, u64_max);
  TEST_EQ(CheckedAdd(u64_max, 1, &sum), false);
  TEST_EQ(CheckedAdd(u64_max - 3, 4, &sum), false);

  // CheckedMul overflow checks.
  uint64_t prod = 0;
  TEST_EQ(CheckedMul(0, u64_max, &prod), true);
  TEST_EQ(prod, static_cast<uint64_t>(0));
  TEST_EQ(CheckedMul(u64_max, 0, &prod), true);
  TEST_EQ(prod, static_cast<uint64_t>(0));
  TEST_EQ(CheckedMul(static_cast<uint64_t>(1) << 62, 4, &prod), false);
  TEST_EQ(CheckedMul(u64_max, 2, &prod), false);

  // IsValidRange checks including wraparound and full-buffer reads.
  TEST_EQ(IsValidRange(s, 0, 8), true);
  TEST_EQ(IsValidRange(s, 8, 0), true);
  TEST_EQ(IsValidRange(s, 8, 1), false);
  TEST_EQ(IsValidRange(s, 7, 2), false);
  TEST_EQ(IsValidRange(s, u64_max - 1, 4), false);
  TEST_EQ(IsValidRange(s, 1, u64_max), false);

  // ReadScalarFromSpan checks including non-canonical bool normalization.
  const auto u32 = ReadScalarFromSpan<uint32_t>(s, 0);
  TEST_EQ(u32.has_value(), true);
  TEST_EQ(u32.value(), static_cast<uint32_t>(0x04030201U));

  const auto non_canonical_bool = ReadScalarFromSpan<bool>(s, 4);
  TEST_EQ(non_canonical_bool.has_value(), true);
  TEST_EQ(non_canonical_bool.value(), true);

  const auto false_bool = ReadScalarFromSpan<bool>(s, 5);
  TEST_EQ(false_bool.has_value(), true);
  TEST_EQ(false_bool.value(), false);

  // Out-of-bounds and wraparound scalar reads return nullopt.
  TEST_EQ(ReadScalarFromSpan<uint32_t>(s, 5).has_value(), false);
  TEST_EQ(ReadScalarFromSpan<uint32_t>(s, 8).has_value(), false);
  TEST_EQ(ReadScalarFromSpan<uint32_t>(s, u64_max - 1).has_value(), false);

  // SafeGetTypeSize rejects out-of-range BaseType enum values.
  TEST_EQ(SafeGetTypeSize(reflection::Int), static_cast<uint64_t>(4));
  TEST_EQ(SafeGetTypeSize(static_cast<reflection::BaseType>(-1)),
          static_cast<uint64_t>(0));
  TEST_EQ(SafeGetTypeSize(static_cast<reflection::BaseType>(127)),
          static_cast<uint64_t>(0));
}

void NullAndTruncatedInputsTest() {
  const std::vector<uint8_t> valid_bfbs = CompileSchemaToBfbs(
      "table Root { x: int32; name: string; } root_type Root;");
  const std::vector<uint8_t> dummy_binary(16, 0);

  // Null / empty / truncated bfbs must not dereference bfbs in constructor.
  {
    BinaryAnnotator annotator(nullptr, 0, dummy_binary.data(),
                              dummy_binary.size(), false);
    TEST_EQ(annotator.Annotate().empty(), true);
  }
  {
    BinaryAnnotator annotator(nullptr, 64, dummy_binary.data(),
                              dummy_binary.size(), false);
    TEST_EQ(annotator.Annotate().empty(), true);
  }
  {
    const uint8_t truncated_bfbs[2] = {0x10, 0x00};
    BinaryAnnotator annotator(truncated_bfbs, sizeof(truncated_bfbs),
                              dummy_binary.data(), dummy_binary.size(), false);
    TEST_EQ(annotator.Annotate().empty(), true);
  }

  // Null schema and missing root table must return empty cleanly.
  {
    BinaryAnnotator annotator(nullptr, "", dummy_binary.data(),
                              dummy_binary.size(), false);
    TEST_EQ(annotator.Annotate().empty(), true);
  }
  {
    const reflection::Schema* schema = reflection::GetSchema(valid_bfbs.data());
    BinaryAnnotator annotator(schema, "NonExistentTable", dummy_binary.data(),
                              dummy_binary.size(), false);
    TEST_EQ(annotator.Annotate().empty(), true);
  }

  // Null binary and too-short binary return empty cleanly.
  {
    BinaryAnnotator annotator(valid_bfbs.data(), valid_bfbs.size(), nullptr, 64,
                              false);
    TEST_EQ(annotator.Annotate().empty(), true);
  }
  // Buffers shorter than FLATBUFFERS_MIN_BUFFER_SIZE (12 bytes) return empty.
  {
    const uint8_t short_bin[8] = {0x04, 0x00, 0x00, 0x00,
                                  0x00, 0x00, 0x00, 0x00};
    BinaryAnnotator annotator(valid_bfbs.data(), valid_bfbs.size(), short_bin,
                              sizeof(short_bin), false);
    TEST_EQ(annotator.Annotate().empty(), true);
  }

  // Minimal FLATBUFFERS_MIN_BUFFER_SIZE (12-byte) size-prefixed buffers: must
  // not dereference empty Optional or underflow offset-1 in FixMissingSections.
  {
    std::vector<uint8_t> bin(FLATBUFFERS_MIN_BUFFER_SIZE, 0);
    WriteLE<uint64_t>(bin, 0, bin.size());
    BinaryAnnotator annotator(valid_bfbs.data(), valid_bfbs.size(), bin.data(),
                              bin.size(), /*is_size_prefixed=*/true);
    const auto sections = annotator.Annotate();
    TEST_EQ(sections.empty(), false);
  }
  {
    std::vector<uint8_t> bin(FLATBUFFERS_MIN_BUFFER_SIZE, 0xFF);
    BinaryAnnotator annotator(valid_bfbs.data(), valid_bfbs.size(), bin.data(),
                              bin.size(), /*is_size_prefixed=*/true);
    const auto sections = annotator.Annotate();
    TEST_EQ(sections.empty(), false);
    TEST_EQ(HasRegionStatus(sections,
                            BinaryRegionStatus::ERROR_OFFSET_OUT_OF_BINARY),
            true);
  }
}

void Vector64OverflowAndOffset64WraparoundTest() {
  const std::vector<uint8_t> bfbs = CompileSchemaToBfbs(
      "table Root64 {\n"
      "  big_vec: [uint32] (vector64);\n"
      "  far_str: string (offset64);\n"
      "}\n"
      "root_type Root64;\n");

  // Case 1: Vector64 with length = (1ULL << 62), so length * sizeof(uint32_t)
  // overflows uint64_t to 0. Must be rejected as ERROR_LENGTH_TOO_LONG.
  {
    std::vector<uint8_t> bin(48, 0);
    // Header: root table at offset 16.
    WriteLE<uint32_t>(bin, 0, 16);
    // VTable at offset 8 (size = 8, table_size = 16, field 0 at +4, field 1
    // absent).
    WriteLE<uint16_t>(bin, 8, 8);
    WriteLE<uint16_t>(bin, 10, 16);
    WriteLE<uint16_t>(bin, 12, 4);
    WriteLE<uint16_t>(bin, 14, 0);
    // Root table at offset 16: vtable soffset = 8 -> vtable at 8.
    WriteLE<int32_t>(bin, 16, 8);
    // Field 0 (big_vec, offset64) at offset 20: relative offset = 12 -> 32.
    WriteLE<uint64_t>(bin, 20, 12);
    // Vector64 length at offset 32: 1ULL << 62 (times 4 wraps to 0).
    WriteLE<uint64_t>(bin, 32, static_cast<uint64_t>(1) << 62);

    BinaryAnnotator annotator(bfbs.data(), bfbs.size(), bin.data(), bin.size(),
                              false);
    const auto sections = annotator.Annotate();
    TEST_EQ(
        HasRegionStatus(sections, BinaryRegionStatus::ERROR_LENGTH_TOO_LONG),
        true);
  }

  // Case 2: offset64 relative offset that wraps uint64_t addition back to
  // offset 16 (root table) or 4 (inside buffer). Must be rejected as
  // ERROR_OFFSET_OUT_OF_BINARY.
  {
    std::vector<uint8_t> bin(36, 0);
    // Header: root table at offset 16.
    WriteLE<uint32_t>(bin, 0, 16);
    // VTable at offset 8 (size = 8, table_size = 16, field 0 absent, field 1 at
    // +4).
    WriteLE<uint16_t>(bin, 8, 8);
    WriteLE<uint16_t>(bin, 10, 16);
    WriteLE<uint16_t>(bin, 12, 0);
    WriteLE<uint16_t>(bin, 14, 4);
    // Root table at offset 16: vtable soffset = 8 -> vtable at 8.
    WriteLE<int32_t>(bin, 16, 8);
    // Field 1 (far_str, offset64) at offset 20: value such that 20 + value == 4
    // modulo 2^64.
    const uint64_t wrap_offset =
        static_cast<uint64_t>(0) - static_cast<uint64_t>(16);
    WriteLE<uint64_t>(bin, 20, wrap_offset);

    BinaryAnnotator annotator(bfbs.data(), bfbs.size(), bin.data(), bin.size(),
                              false);
    const auto sections = annotator.Annotate();
    TEST_EQ(HasRegionStatus(sections,
                            BinaryRegionStatus::ERROR_OFFSET_OUT_OF_BINARY),
            true);
  }
}

void UnionNoneAndShortTableUnderflowTest() {
  // Case 1: VerifySchemaBuffer-valid .bfbs where a union field references an
  // enum value with union_type == nullptr (allowed by reflection.fbs because
  // EnumVal.union_type is optional). On unpatched master, BuildUnion()
  // dereferences enum_val->union_type()->base_type() unconditionally.
  {
    FlatBufferBuilder fbb;

    auto none_val = reflection::CreateEnumValDirect(fbb, "NONE", /*value=*/0,
                                                    /*union_type=*/0);
    std::vector<Offset<reflection::EnumVal>> enum_vals;
    enum_vals.push_back(none_val);
    auto utype_underlying = reflection::CreateType(fbb, reflection::UType);
    auto plain_enum = reflection::CreateEnumDirect(
        fbb, "PlainUnion", &enum_vals, /*is_union=*/true, utype_underlying);

    auto item_type_type =
        reflection::CreateType(fbb, reflection::UType, reflection::None, 0);
    auto item_type_field = reflection::CreateFieldDirect(
        fbb, "item_type", item_type_type, /*id=*/0, /*offset=*/4);
    auto item_type =
        reflection::CreateType(fbb, reflection::Union, reflection::None, 0);
    auto item_field = reflection::CreateFieldDirect(fbb, "item", item_type,
                                                    /*id=*/1, /*offset=*/6);
    std::vector<Offset<reflection::Field>> holder_fields;
    holder_fields.push_back(item_type_field);
    holder_fields.push_back(item_field);
    auto holder_obj = reflection::CreateObjectDirect(
        fbb, "Holder", &holder_fields, /*is_struct=*/false, /*minalign=*/4,
        /*bytesize=*/12);

    std::vector<Offset<reflection::Object>> objects;
    objects.push_back(holder_obj);
    std::vector<Offset<reflection::Enum>> enums;
    enums.push_back(plain_enum);
    auto schema_off = reflection::CreateSchemaDirect(
        fbb, &objects, &enums, nullptr, nullptr, holder_obj);
    reflection::FinishSchemaBuffer(fbb, schema_off);

    Verifier schema_verifier(fbb.GetBufferPointer(), fbb.GetSize());
    TEST_EQ(reflection::VerifySchemaBuffer(schema_verifier), true);

    std::vector<uint8_t> bin(32, 0);
    WriteLE<uint32_t>(bin, 0, 16);  // root table at 16
    // VTable at 8: size=8, table_size=12, field 0 (item_type)=4, field 1
    // (item)=8.
    WriteLE<uint16_t>(bin, 8, 8);
    WriteLE<uint16_t>(bin, 10, 12);
    WriteLE<uint16_t>(bin, 12, 4);
    WriteLE<uint16_t>(bin, 14, 8);
    WriteLE<int32_t>(bin, 16, 8);   // vtable soffset
    bin[20] = 0;                    // item_type = NONE (0, null union_type)
    WriteLE<uint32_t>(bin, 24, 4);  // item uoffset -> 28 (inside binary)

    BinaryAnnotator annotator(fbb.GetBufferPointer(), fbb.GetSize(), bin.data(),
                              bin.size(), false);
    const auto sections = annotator.Annotate();
    TEST_EQ(sections.empty(), false);
  }

  // Case 2: Short table_size (4) with an unknown vtable field at offset +8.
  // Previously underflowed table_end_offset - field_offset in BuildTable to
  // UINT64_MAX - 3 and emitted a spurious ERROR_INCOMPLETE_BINARY region.
  {
    const std::vector<uint8_t> bfbs = CompileSchemaToBfbs(
        "table Payload { a: int32; }\n"
        "union AnyPayload { Payload }\n"
        "table Holder {\n"
        "  item: AnyPayload;\n"
        "}\n"
        "root_type Holder;\n");

    std::vector<uint8_t> bin(32, 0);
    WriteLE<uint32_t>(bin, 0, 20);  // root table at 20
    // VTable at 8: size=12 (4 fields), table_size=4 (shorter than unknown
    // field).
    WriteLE<uint16_t>(bin, 8, 12);
    WriteLE<uint16_t>(bin, 10, 4);
    WriteLE<uint16_t>(bin, 12, 4);  // field 0 (item_type)
    WriteLE<uint16_t>(bin, 14, 0);  // field 1 (item absent)
    WriteLE<uint16_t>(bin, 16,
                      8);  // unknown field id 2 at offset +8 (> table_size)
    WriteLE<uint16_t>(bin, 18, 0);
    WriteLE<int32_t>(bin, 20, 12);  // vtable soffset -> 8

    BinaryAnnotator annotator(bfbs.data(), bfbs.size(), bin.data(), bin.size(),
                              false);
    const auto sections = annotator.Annotate();
    TEST_EQ(sections.empty(), false);
    TEST_EQ(
        HasRegionStatus(sections, BinaryRegionStatus::ERROR_INCOMPLETE_BINARY),
        false);
  }
}

void MalformedSchemaCycleAndBoundsTest() {
  // Craft a verified .bfbs schema whose struct contains itself (cyclic struct),
  // plus out-of-range type index and sparse field IDs.
  FlatBufferBuilder fbb;

  // Object 0: cyclic struct "LoopStruct" with field 0 of type Obj(index=0)
  // and field 1 of type Array(element=Obj, index=0, fixed_length=2).
  auto self_type =
      reflection::CreateType(fbb, reflection::Obj, reflection::None, 0);
  auto self_field =
      reflection::CreateFieldDirect(fbb, "self", self_type, /*id=*/0,
                                    /*offset=*/0);
  auto arr_type =
      reflection::CreateType(fbb, reflection::Array, reflection::Obj, 0, 2);
  auto arr_field = reflection::CreateFieldDirect(fbb, "arr", arr_type, /*id=*/1,
                                                 /*offset=*/0);
  std::vector<Offset<reflection::Field>> struct_fields;
  struct_fields.push_back(self_field);
  struct_fields.push_back(arr_field);
  auto loop_struct = reflection::CreateObjectDirect(
      fbb, "LoopStruct", &struct_fields, /*is_struct=*/true, /*minalign=*/4,
      /*bytesize=*/-4);

  // Object 1: root table "Root" with:
  // - field id 0: inline LoopStruct (index 0)
  // - field id 5 (sparse ID > fields.size()): Obj with out-of-range index 99
  auto f0_type =
      reflection::CreateType(fbb, reflection::Obj, reflection::None, 0);
  auto f0 = reflection::CreateFieldDirect(fbb, "loop", f0_type, /*id=*/0,
                                          /*offset=*/4);
  auto f5_type =
      reflection::CreateType(fbb, reflection::Obj, reflection::None, 99);
  auto f5 = reflection::CreateFieldDirect(fbb, "bad_obj", f5_type, /*id=*/5,
                                          /*offset=*/14);
  std::vector<Offset<reflection::Field>> root_fields;
  root_fields.push_back(f0);
  root_fields.push_back(f5);
  auto root_obj = reflection::CreateObjectDirect(
      fbb, "Root", &root_fields, /*is_struct=*/false, /*minalign=*/4,
      /*bytesize=*/12);

  std::vector<Offset<reflection::Object>> objects;
  objects.push_back(loop_struct);
  objects.push_back(root_obj);
  std::vector<Offset<reflection::Enum>> enums;
  auto schema_off = reflection::CreateSchemaDirect(fbb, &objects, &enums,
                                                   nullptr, nullptr, root_obj);
  reflection::FinishSchemaBuffer(fbb, schema_off);

  std::vector<uint8_t> bin(40, 0);
  WriteLE<uint32_t>(bin, 0, 24);  // root table at 24
  // VTable at 8: size=16 (6 fields), table_size=12
  WriteLE<uint16_t>(bin, 8, 16);
  WriteLE<uint16_t>(bin, 10, 12);
  WriteLE<uint16_t>(bin, 12, 4);  // id 0 -> +4 (LoopStruct)
  WriteLE<uint16_t>(bin, 22, 8);  // id 5 -> +8 (bad_obj index 99)
  WriteLE<int32_t>(bin, 24, 16);  // vtable soffset -> 8
  WriteLE<uint32_t>(bin, 32, 4);  // bad_obj uoffset -> 36

  BinaryAnnotator annotator(fbb.GetBufferPointer(), fbb.GetSize(), bin.data(),
                            bin.size(), false);
  const auto sections = annotator.Annotate();
  TEST_EQ(sections.empty(), false);

  // Verify the vtable section has no duplicate or out-of-order region offsets
  // when sparse field IDs (0 and 5) are present alongside unknown vtable slots.
  const auto vtable_it = sections.find(8);
  TEST_ASSERT(vtable_it != sections.end());
  TEST_EQ(vtable_it->second.type, BinarySectionType::VTable);
  std::set<uint64_t> seen_vtable_offsets;
  uint64_t prev_offset = 0;
  bool has_prev = false;
  for (const BinaryRegion& region : vtable_it->second.regions) {
    TEST_EQ(seen_vtable_offsets.insert(region.offset).second, true);
    if (has_prev) {
      TEST_ASSERT(region.offset > prev_offset);
    }
    prev_offset = region.offset;
    has_prev = true;
  }
}

void CyclicTableTest() {
  // Case 1: Self-referencing table via wrapping offset64 in BuildTable().
  // Reflection schema verification permits offset64=true on any Field. On
  // unpatched master, field_offset + offset64 wraps to table_offset (16)
  // before table 16 is recorded in sections_, causing infinite recursion and
  // stack overflow.
  {
    FlatBufferBuilder fbb;
    auto next_type =
        reflection::CreateType(fbb, reflection::Obj, reflection::None, 0);
    auto next_field = reflection::CreateFieldDirect(
        fbb, "next", next_type, /*id=*/0, /*offset=*/4,
        /*default_integer=*/0, /*default_real=*/0.0, /*deprecated=*/false,
        /*required=*/false, /*key=*/false, /*attributes=*/nullptr,
        /*documentation=*/nullptr, /*optional=*/false, /*padding=*/0,
        /*offset64=*/true);
    std::vector<Offset<reflection::Field>> fields;
    fields.push_back(next_field);
    auto node_obj = reflection::CreateObjectDirect(
        fbb, "CyclicNode", &fields, /*is_struct=*/false, /*minalign=*/8,
        /*bytesize=*/12);
    std::vector<Offset<reflection::Object>> objects;
    objects.push_back(node_obj);
    std::vector<Offset<reflection::Enum>> enums;
    auto schema_off = reflection::CreateSchemaDirect(
        fbb, &objects, &enums, nullptr, nullptr, node_obj);
    reflection::FinishSchemaBuffer(fbb, schema_off);

    Verifier schema_verifier(fbb.GetBufferPointer(), fbb.GetSize());
    TEST_EQ(reflection::VerifySchemaBuffer(schema_verifier), true);

    std::vector<uint8_t> bin(36, 0);
    WriteLE<uint32_t>(bin, 0, 16);  // root table at 16
    // VTable at 8: size=6, table_size=12, field 0 (next) at +4.
    WriteLE<uint16_t>(bin, 8, 6);
    WriteLE<uint16_t>(bin, 10, 12);
    WriteLE<uint16_t>(bin, 12, 4);
    WriteLE<int32_t>(bin, 16, 8);  // vtable soffset -> 8
    // Field 0 at offset 20: 20 + (0 - 4) == 16 modulo 2^64 (self-cycle).
    WriteLE<uint64_t>(bin, 20,
                      static_cast<uint64_t>(0) - static_cast<uint64_t>(4));

    BinaryAnnotator annotator(fbb.GetBufferPointer(), fbb.GetSize(), bin.data(),
                              bin.size(), false);
    const auto sections = annotator.Annotate();
    TEST_EQ(sections.empty(), false);
    TEST_EQ(HasRegionStatus(sections,
                            BinaryRegionStatus::ERROR_OFFSET_OUT_OF_BINARY),
            true);
  }

  // Case 2: Indirect 2-table cycle A(40) -> B(52) -> vector64(20) -> A(40).
  // On unpatched master, B's wrapping vector64 offset reaches vector 20, whose
  // element 0 points back to grandparent table A(40) !=
  // parent_table_offset(52), bypassing master's single-hop cycle check and
  // overflowing the stack.
  {
    FlatBufferBuilder fbb;
    auto next_type =
        reflection::CreateType(fbb, reflection::Obj, reflection::None, 0);
    auto next_field = reflection::CreateFieldDirect(fbb, "next", next_type,
                                                    /*id=*/0, /*offset=*/4);
    auto items_type =
        reflection::CreateType(fbb, reflection::Vector64, reflection::Obj, 0);
    auto items_field = reflection::CreateFieldDirect(
        fbb, "items", items_type, /*id=*/1, /*offset=*/8,
        /*default_integer=*/0, /*default_real=*/0.0, /*deprecated=*/false,
        /*required=*/false, /*key=*/false, /*attributes=*/nullptr,
        /*documentation=*/nullptr, /*optional=*/false, /*padding=*/0,
        /*offset64=*/true);
    std::vector<Offset<reflection::Field>> fields;
    fields.push_back(next_field);
    fields.push_back(items_field);
    auto node_obj = reflection::CreateObjectDirect(
        fbb, "VecCycle", &fields, /*is_struct=*/false, /*minalign=*/8,
        /*bytesize=*/16);
    std::vector<Offset<reflection::Object>> objects;
    objects.push_back(node_obj);
    std::vector<Offset<reflection::Enum>> enums;
    auto schema_off = reflection::CreateSchemaDirect(
        fbb, &objects, &enums, nullptr, nullptr, node_obj);
    reflection::FinishSchemaBuffer(fbb, schema_off);

    Verifier schema_verifier(fbb.GetBufferPointer(), fbb.GetSize());
    TEST_EQ(reflection::VerifySchemaBuffer(schema_verifier), true);

    std::vector<uint8_t> bin(72, 0);
    WriteLE<uint32_t>(bin, 0, 40);  // root table A at 40
    // VTable A at 4: size=8, table_size=12, field 0 (next)=4, field 1 absent.
    WriteLE<uint16_t>(bin, 4, 8);
    WriteLE<uint16_t>(bin, 6, 12);
    WriteLE<uint16_t>(bin, 8, 4);
    WriteLE<uint16_t>(bin, 10, 0);
    // VTable B at 12: size=8, table_size=16, field 0 absent, field 1 (items)=4.
    WriteLE<uint16_t>(bin, 12, 8);
    WriteLE<uint16_t>(bin, 14, 16);
    WriteLE<uint16_t>(bin, 16, 0);
    WriteLE<uint16_t>(bin, 18, 4);
    // Vector64 at 20: length=1 (uint64), element 0 at 28 -> +12 == 40 (A).
    WriteLE<uint64_t>(bin, 20, 1);
    WriteLE<uint32_t>(bin, 28, 12);
    // Table A at 40: vtable at 4 (soffset=36), next at 44 -> +8 == 52 (B).
    WriteLE<int32_t>(bin, 40, 36);
    WriteLE<uint32_t>(bin, 44, 8);
    // Table B at 52: vtable at 12 (soffset=40), items at 56 wraps to 20.
    WriteLE<int32_t>(bin, 52, 40);
    WriteLE<uint64_t>(bin, 56,
                      static_cast<uint64_t>(0) - static_cast<uint64_t>(36));

    BinaryAnnotator annotator(fbb.GetBufferPointer(), fbb.GetSize(), bin.data(),
                              bin.size(), false);
    const auto sections = annotator.Annotate();
    TEST_EQ(sections.empty(), false);
    TEST_EQ(HasRegionStatus(sections,
                            BinaryRegionStatus::ERROR_OFFSET_OUT_OF_BINARY),
            true);
  }
}

void EmptyUnionStructSectionTest() {
  // Craft a VerifySchemaBuffer-valid .bfbs with a 0-field struct inside a
  // union, plus a subsequent string field. On unpatched master, BuildUnion()
  // inserts a BinarySection with empty `regions` into `sections_`, causing
  // empty-vector `.back()` UB / crash in ContainsSection() and
  // FixMissingSections().
  FlatBufferBuilder fbb;

  // Object 0 ("EmptyStruct" < "Holder"): 0-field struct.
  std::vector<Offset<reflection::Field>> empty_fields;
  auto empty_struct = reflection::CreateObjectDirect(
      fbb, "EmptyStruct", &empty_fields, /*is_struct=*/true, /*minalign=*/1,
      /*bytesize=*/0);

  // Enum 0: union "EmptyUnion" with NONE (0) and EmptyStruct (1 -> obj 0).
  auto none_type = reflection::CreateType(fbb, reflection::None);
  auto none_val =
      reflection::CreateEnumValDirect(fbb, "NONE", /*value=*/0, none_type);
  auto struct_union_type =
      reflection::CreateType(fbb, reflection::Obj, reflection::None, 0);
  auto struct_val = reflection::CreateEnumValDirect(
      fbb, "EmptyStruct", /*value=*/1, struct_union_type);
  std::vector<Offset<reflection::EnumVal>> enum_vals;
  enum_vals.push_back(none_val);
  enum_vals.push_back(struct_val);
  auto utype_underlying = reflection::CreateType(fbb, reflection::UType);
  auto empty_union = reflection::CreateEnumDirect(
      fbb, "EmptyUnion", &enum_vals, /*is_union=*/true, utype_underlying);

  // Object 1 ("Holder"): u_type (0), u (1), tag (2, string).
  auto f0_type =
      reflection::CreateType(fbb, reflection::UType, reflection::None, 0);
  auto f0 = reflection::CreateFieldDirect(fbb, "u_type", f0_type, /*id=*/0,
                                          /*off=*/4);
  auto f1_type =
      reflection::CreateType(fbb, reflection::Union, reflection::None, 0);
  auto f1 =
      reflection::CreateFieldDirect(fbb, "u", f1_type, /*id=*/1, /*off=*/6);
  auto f2_type = reflection::CreateType(fbb, reflection::String);
  auto f2 =
      reflection::CreateFieldDirect(fbb, "tag", f2_type, /*id=*/2, /*off=*/8);
  std::vector<Offset<reflection::Field>> holder_fields;
  holder_fields.push_back(f0);
  holder_fields.push_back(f1);
  holder_fields.push_back(f2);
  auto holder_obj = reflection::CreateObjectDirect(
      fbb, "Holder", &holder_fields, /*is_struct=*/false, /*minalign=*/4,
      /*bytesize=*/16);

  std::vector<Offset<reflection::Object>> objects;
  objects.push_back(empty_struct);
  objects.push_back(holder_obj);
  std::vector<Offset<reflection::Enum>> enums;
  enums.push_back(empty_union);
  auto schema_off = reflection::CreateSchemaDirect(
      fbb, &objects, &enums, nullptr, nullptr, holder_obj);
  reflection::FinishSchemaBuffer(fbb, schema_off);

  Verifier schema_verifier(fbb.GetBufferPointer(), fbb.GetSize());
  TEST_EQ(reflection::VerifySchemaBuffer(schema_verifier), true);

  std::vector<uint8_t> bin(48, 0);
  WriteLE<uint32_t>(bin, 0, 16);  // root table at 16
  // VTable at 4: size=10 (3 fields), table_size=16, f0=+4, f1=+8, f2=+12.
  WriteLE<uint16_t>(bin, 4, 10);
  WriteLE<uint16_t>(bin, 6, 16);
  WriteLE<uint16_t>(bin, 8, 4);
  WriteLE<uint16_t>(bin, 10, 8);
  WriteLE<uint16_t>(bin, 12, 12);
  WriteLE<int32_t>(bin, 16, 12);  // vtable soffset -> 4
  bin[20] = 1;                    // u_type = EmptyStruct (1)
  WriteLE<uint32_t>(bin, 24, 8);  // u -> offset 32 (empty struct)
  WriteLE<uint32_t>(bin, 28, 8);  // tag -> offset 36 (triggers ContainsSection)
  WriteLE<uint32_t>(bin, 36, 3);  // "abc\0"
  bin[40] = 'a';
  bin[41] = 'b';
  bin[42] = 'c';
  bin[43] = '\0';

  BinaryAnnotator annotator(fbb.GetBufferPointer(), fbb.GetSize(), bin.data(),
                            bin.size(), false);
  const auto sections = annotator.Annotate();
  TEST_EQ(sections.empty(), false);
  for (const auto& entry : sections) {
    TEST_EQ(entry.second.regions.empty(), false);
  }
  const auto str_it = sections.find(36);
  TEST_ASSERT(str_it != sections.end());
  TEST_EQ(str_it->second.type, BinarySectionType::String);
}

void UnionVectorTypeOffsetAndErrorAdvanceTest() {
  const std::vector<uint8_t> bfbs = CompileSchemaToBfbs(
      "table Payload { a: int32; }\n"
      "union AnyItem { Payload }\n"
      "table Container {\n"
      "  items: [AnyItem];\n"
      "}\n"
      "root_type Container;\n");

  // Case 1: 32-bit union type-vector relative offset > 65535 (66000 = 0x101D0).
  // On unpatched master, ReadScalar<uint16_t>() truncates 66000 to 464,
  // reading realized_type=0 (NONE) and failing to annotate Payload at offset
  // 52.
  {
    std::vector<uint8_t> bin(70000, 0);
    WriteLE<uint32_t>(bin, 0, 16);  // root table at 16
    // VTable at 8: size=8, table_size=12, field 0 (items_type)=4, field 1
    // (items)=8.
    WriteLE<uint16_t>(bin, 8, 8);
    WriteLE<uint16_t>(bin, 10, 12);
    WriteLE<uint16_t>(bin, 12, 4);
    WriteLE<uint16_t>(bin, 14, 8);
    WriteLE<int32_t>(bin, 16, 8);       // vtable soffset -> 8
    WriteLE<uint32_t>(bin, 20, 66000);  // items_type -> 66020 (> 65535)
    WriteLE<uint32_t>(bin, 24, 8);      // items -> 32
    // items vector at 32: length=1, elem 0 at 36 -> +16 == 52 (Payload).
    WriteLE<uint32_t>(bin, 32, 1);
    WriteLE<uint32_t>(bin, 36, 16);
    // Payload vtable at 44: size=6, table_size=8, field 0 (a) at +4.
    WriteLE<uint16_t>(bin, 44, 6);
    WriteLE<uint16_t>(bin, 46, 8);
    WriteLE<uint16_t>(bin, 48, 4);
    // Payload table at 52: vtable at 44 (soffset=8), a=12345.
    WriteLE<int32_t>(bin, 52, 8);
    WriteLE<int32_t>(bin, 56, 12345);
    // items_type vector at 66020: length=1, type[0]=1 (Payload).
    WriteLE<uint32_t>(bin, 66020, 1);
    bin[66024] = 1;

    BinaryAnnotator annotator(bfbs.data(), bfbs.size(), bin.data(), bin.size(),
                              false);
    const auto sections = annotator.Annotate();
    const auto payload_it = sections.find(52);
    TEST_ASSERT(payload_it != sections.end());
    TEST_EQ(payload_it->second.type, BinarySectionType::Table);
    TEST_EQ(payload_it->second.name, std::string("Payload"));
  }

  // Case 2: Union type-vector with offset64 + Vector64 length prefix (8 bytes).
  // On unpatched master, ReadScalar<uint16_t>() truncates the 64-bit offset and
  // skips only sizeof(uint32_t)=4 bytes instead of sizeof(uint64_t)=8.
  {
    FlatBufferBuilder fbb;

    // Object names sorted: "Container" (index 0) < "Payload" (index 1).
    auto a_type = reflection::CreateType(fbb, reflection::Int);
    auto a_field =
        reflection::CreateFieldDirect(fbb, "a", a_type, /*id=*/0, /*offset=*/4);
    std::vector<Offset<reflection::Field>> payload_fields;
    payload_fields.push_back(a_field);
    auto payload_obj = reflection::CreateObjectDirect(
        fbb, "Payload", &payload_fields, /*is_struct=*/false, /*minalign=*/4,
        /*bytesize=*/8);

    auto none_type = reflection::CreateType(fbb, reflection::None);
    auto none_val =
        reflection::CreateEnumValDirect(fbb, "NONE", /*value=*/0, none_type);
    auto payload_union_type =
        reflection::CreateType(fbb, reflection::Obj, reflection::None, 1);
    auto payload_val = reflection::CreateEnumValDirect(
        fbb, "Payload", /*value=*/1, payload_union_type);
    std::vector<Offset<reflection::EnumVal>> enum_vals;
    enum_vals.push_back(none_val);
    enum_vals.push_back(payload_val);
    auto utype_underlying = reflection::CreateType(fbb, reflection::UType);
    auto any_item_enum = reflection::CreateEnumDirect(
        fbb, "AnyItem", &enum_vals, /*is_union=*/true, utype_underlying);

    auto items_type_vec_type =
        reflection::CreateType(fbb, reflection::Vector64, reflection::UType, 0);
    auto items_type_field = reflection::CreateFieldDirect(
        fbb, "items_type", items_type_vec_type, /*id=*/0, /*offset=*/4,
        /*default_integer=*/0, /*default_real=*/0.0, /*deprecated=*/false,
        /*required=*/false, /*key=*/false, /*attributes=*/nullptr,
        /*documentation=*/nullptr, /*optional=*/false, /*padding=*/0,
        /*offset64=*/true);
    auto items_vec_type =
        reflection::CreateType(fbb, reflection::Vector, reflection::Union, 0);
    auto items_field = reflection::CreateFieldDirect(
        fbb, "items", items_vec_type, /*id=*/1, /*offset=*/12);
    std::vector<Offset<reflection::Field>> container_fields;
    container_fields.push_back(items_type_field);
    container_fields.push_back(items_field);
    auto container_obj = reflection::CreateObjectDirect(
        fbb, "Container", &container_fields, /*is_struct=*/false,
        /*minalign=*/8, /*bytesize=*/16);

    std::vector<Offset<reflection::Object>> objects;
    objects.push_back(container_obj);
    objects.push_back(payload_obj);
    std::vector<Offset<reflection::Enum>> enums;
    enums.push_back(any_item_enum);
    auto schema_off = reflection::CreateSchemaDirect(
        fbb, &objects, &enums, nullptr, nullptr, container_obj);
    reflection::FinishSchemaBuffer(fbb, schema_off);

    Verifier schema_verifier(fbb.GetBufferPointer(), fbb.GetSize());
    TEST_EQ(reflection::VerifySchemaBuffer(schema_verifier), true);

    std::vector<uint8_t> bin(70000, 0);
    WriteLE<uint32_t>(bin, 0, 16);  // root table at 16
    // VTable at 8: size=8, table_size=16, field 0 (items_type, offset64)=4,
    // field 1 (items)=12.
    WriteLE<uint16_t>(bin, 8, 8);
    WriteLE<uint16_t>(bin, 10, 16);
    WriteLE<uint16_t>(bin, 12, 4);
    WriteLE<uint16_t>(bin, 14, 12);
    WriteLE<int32_t>(bin, 16, 8);       // vtable soffset -> 8
    WriteLE<uint64_t>(bin, 20, 66000);  // items_type (offset64) -> 66020
    WriteLE<uint32_t>(bin, 28, 8);      // items -> 36
    // items vector at 36: length=1, elem 0 at 40 -> +16 == 56 (Payload).
    WriteLE<uint32_t>(bin, 36, 1);
    WriteLE<uint32_t>(bin, 40, 16);
    // Payload vtable at 48: size=6, table_size=8, field 0 (a) at +4.
    WriteLE<uint16_t>(bin, 48, 6);
    WriteLE<uint16_t>(bin, 50, 8);
    WriteLE<uint16_t>(bin, 52, 4);
    // Payload table at 56: vtable at 48 (soffset=8), a=99.
    WriteLE<int32_t>(bin, 56, 8);
    WriteLE<int32_t>(bin, 60, 99);
    // items_type Vector64 at 66020: 8-byte length=1 (bytes +4..+7 are 0),
    // type[0]=1 (Payload) at +8 (66028).
    WriteLE<uint64_t>(bin, 66020, 1);
    bin[66028] = 1;

    BinaryAnnotator annotator(fbb.GetBufferPointer(), fbb.GetSize(), bin.data(),
                              bin.size(), false);
    const auto sections = annotator.Annotate();
    const auto payload_it = sections.find(56);
    TEST_ASSERT(payload_it != sections.end());
    TEST_EQ(payload_it->second.type, BinarySectionType::Table);
    TEST_EQ(payload_it->second.name, std::string("Payload"));
  }

  // Case 3a: Union vector error `continue` on out-of-binary element 0 must
  // still advance `offset += sizeof(uint32_t)` so element 1 is annotated.
  {
    std::vector<uint8_t> bin(80, 0);
    WriteLE<uint32_t>(bin, 0, 16);  // root table at 16
    WriteLE<uint16_t>(bin, 8, 8);
    WriteLE<uint16_t>(bin, 10, 12);
    WriteLE<uint16_t>(bin, 12, 4);
    WriteLE<uint16_t>(bin, 14, 8);
    WriteLE<int32_t>(bin, 16, 8);    // vtable soffset -> 8
    WriteLE<uint32_t>(bin, 20, 12);  // items_type -> 32
    WriteLE<uint32_t>(bin, 24, 16);  // items -> 40
    // items_type vector at 32: length=2, types = [1, 1].
    WriteLE<uint32_t>(bin, 32, 2);
    bin[36] = 1;
    bin[37] = 1;
    // items vector at 40: length=2, elem 0 (44) out-of-binary, elem 1 (48) ->
    // +16 == 64 (Payload).
    WriteLE<uint32_t>(bin, 40, 2);
    WriteLE<uint32_t>(bin, 44, 0xFFFFU);
    WriteLE<uint32_t>(bin, 48, 16);
    // Payload vtable at 56, table at 64.
    WriteLE<uint16_t>(bin, 56, 6);
    WriteLE<uint16_t>(bin, 58, 8);
    WriteLE<uint16_t>(bin, 60, 4);
    WriteLE<int32_t>(bin, 64, 8);
    WriteLE<int32_t>(bin, 68, 77);

    BinaryAnnotator annotator(bfbs.data(), bfbs.size(), bin.data(), bin.size(),
                              false);
    const auto sections = annotator.Annotate();

    const auto vec_it = sections.find(40);
    TEST_ASSERT(vec_it != sections.end());
    TEST_EQ(vec_it->second.regions.size(), static_cast<size_t>(3));
    TEST_EQ(vec_it->second.regions[0].offset, static_cast<uint64_t>(40));
    TEST_EQ(vec_it->second.regions[1].offset, static_cast<uint64_t>(44));
    TEST_EQ(vec_it->second.regions[1].comment.status,
            BinaryRegionStatus::ERROR_OFFSET_OUT_OF_BINARY);
    TEST_EQ(vec_it->second.regions[2].offset, static_cast<uint64_t>(48));
    TEST_EQ(vec_it->second.regions[2].comment.status, BinaryRegionStatus::OK);
    TEST_EQ(vec_it->second.regions[2].points_to_offset,
            static_cast<uint64_t>(64));

    const auto payload_it = sections.find(64);
    TEST_ASSERT(payload_it != sections.end());
    TEST_EQ(payload_it->second.type, BinarySectionType::Table);
    TEST_EQ(payload_it->second.name, std::string("Payload"));
  }

  // Case 3b: Union vector error `continue` on missing `realized_type` must
  // advance `offset += sizeof(uint32_t)` and emit distinct 4-byte regions.
  {
    std::vector<uint8_t> bin(80, 0);
    WriteLE<uint32_t>(bin, 0, 16);
    WriteLE<uint16_t>(bin, 8, 8);
    WriteLE<uint16_t>(bin, 10, 12);
    WriteLE<uint16_t>(bin, 12, 4);
    WriteLE<uint16_t>(bin, 14, 8);
    WriteLE<int32_t>(bin, 16, 8);
    WriteLE<uint32_t>(bin, 20, 56);  // items_type -> 76 (0 type bytes left)
    WriteLE<uint32_t>(bin, 24, 16);  // items -> 40
    WriteLE<uint32_t>(bin, 40, 2);
    WriteLE<uint32_t>(bin, 44, 12);  // valid union_offset 56
    WriteLE<uint32_t>(bin, 48, 16);  // valid union_offset 64
    WriteLE<uint32_t>(bin, 76, 2);   // truncated right after length prefix

    BinaryAnnotator annotator(bfbs.data(), bfbs.size(), bin.data(), bin.size(),
                              false);
    const auto sections = annotator.Annotate();

    const auto vec_it = sections.find(40);
    TEST_ASSERT(vec_it != sections.end());
    TEST_EQ(vec_it->second.regions.size(), static_cast<size_t>(3));
    TEST_EQ(vec_it->second.regions[0].offset, static_cast<uint64_t>(40));
    TEST_EQ(vec_it->second.regions[1].offset, static_cast<uint64_t>(44));
    TEST_EQ(vec_it->second.regions[1].length, static_cast<uint64_t>(4));
    TEST_EQ(vec_it->second.regions[1].comment.status,
            BinaryRegionStatus::ERROR_INCOMPLETE_BINARY);
    TEST_EQ(vec_it->second.regions[2].offset, static_cast<uint64_t>(48));
    TEST_EQ(vec_it->second.regions[2].length, static_cast<uint64_t>(4));
    TEST_EQ(vec_it->second.regions[2].comment.status,
            BinaryRegionStatus::ERROR_INCOMPLETE_BINARY);
  }
}

void ValidAnnotationAndTextGeneratorBoundsTest() {
  // Happy path: valid schema + valid binary produces clean annotations without
  // errors.
  const char* schema_text =
      "struct Vec2 { x: float; y: float; }\n"
      "table Item { id: int32; label: string; flag: bool; pos: Vec2; "
      "values: [uint16]; }\n"
      "root_type Item;\n";
  const std::vector<uint8_t> bfbs = CompileSchemaToBfbs(schema_text);

  Parser data_parser;
  TEST_EQ(data_parser.Parse(schema_text), true);
  TEST_EQ(data_parser.Parse(
              "{ id: 42, label: \"hello\", flag: true, pos: { x: 1.5, y: 2.5 },"
              " values: [10, 20, 30] }"),
          true);

  BinaryAnnotator valid_annotator(bfbs.data(), bfbs.size(),
                                  data_parser.builder_.GetBufferPointer(),
                                  data_parser.builder_.GetSize(), false);
  const auto valid_sections = valid_annotator.Annotate();
  TEST_EQ(valid_sections.empty(), false);
  TEST_EQ(HasRegionStatus(valid_sections,
                          BinaryRegionStatus::ERROR_OFFSET_OUT_OF_BINARY),
          false);
  TEST_EQ(HasRegionStatus(valid_sections,
                          BinaryRegionStatus::ERROR_INCOMPLETE_BINARY),
          false);

#ifndef FLATBUFFERS_NO_FILE_TESTS
  // Defensive bounds checks in AnnotatedBinaryTextGenerator with crafted
  // out-of-bounds / overflowing / non-canonical regions and max_bytes_per_line
  // == 0.
  const uint8_t small_bin[8] = {0x42, 0x41, 0x42, 0x43, 0x01, 0x02, 0x03, 0x04};
  std::map<uint64_t, BinarySection> crafted;
  BinarySection sec;
  sec.name = "crafted";
  sec.type = BinarySectionType::Unknown;

  // Non-canonical bool (0x42) at offset 0.
  BinaryRegion r_bool;
  r_bool.offset = 0;
  r_bool.length = 1;
  r_bool.type = BinaryRegionType::Bool;
  sec.regions.push_back(r_bool);

  // Overlong string region exceeding binary size (only 7 bytes remain).
  BinaryRegion r_str;
  r_str.offset = 1;
  r_str.length = 100;
  r_str.array_length = 100;
  r_str.type = BinaryRegionType::Char;
  sec.regions.push_back(r_str);

  // Overlong unknown array region exceeding binary size (only 6 bytes remain).
  BinaryRegion r_arr;
  r_arr.offset = 2;
  r_arr.length = 100;
  r_arr.array_length = 100;
  r_arr.type = BinaryRegionType::Unknown;
  sec.regions.push_back(r_arr);

  // Truncated scalar region at end of buffer.
  BinaryRegion r_trunc;
  r_trunc.offset = 6;
  r_trunc.length = 4;
  r_trunc.type = BinaryRegionType::Uint32;
  sec.regions.push_back(r_trunc);

  // Completely out-of-bounds and overflowing scalar region.
  BinaryRegion r_oob;
  r_oob.offset = (std::numeric_limits<uint64_t>::max)() - 2;
  r_oob.length = 8;
  r_oob.type = BinaryRegionType::Uint64;
  sec.regions.push_back(r_oob);

  crafted[0] = sec;

  std::string tmp_dir;
  std::string out_path = "binary_annotator_safe_buffers_test.afb";
  if (ReadEnvironmentVariable("TEST_TMPDIR", &tmp_dir) && !tmp_dir.empty()) {
    out_path = ConCatPathFileName(tmp_dir, out_path);
  }

  AnnotatedBinaryTextGenerator::Options opts;
  opts.max_bytes_per_line = 0;  // Must clamp to 1 instead of dividing by 0.
  {
    AnnotatedBinaryTextGenerator gen(opts, crafted, small_bin,
                                     static_cast<int64_t>(sizeof(small_bin)));
    TEST_EQ(gen.Generate("small.bin", "small.fbs", out_path), true);
    std::string contents;
    TEST_EQ(LoadFile(out_path.c_str(), false, &contents), true);
    TEST_ASSERT(contents.find("// Annotated Flatbuffer Binary") !=
                std::string::npos);
    // Non-canonical bool 0x42 must normalize to 1 (unpatched master prints
    // "0x42 (66)" or triggers UBSan invalid-bool-load).
    TEST_ASSERT(contents.find("0x42 (1)") != std::string::npos);
    // Out-of-bounds offset +0x08 must never be emitted.
    TEST_ASSERT(contents.find("+0x08") == std::string::npos);
    std::remove(out_path.c_str());
  }

  // With default max_bytes_per_line = 8, verify exact clamped output length
  // for overlong string (7 bytes) and unknown ASCII array (6 bytes).
  {
    AnnotatedBinaryTextGenerator::Options default_opts;
    AnnotatedBinaryTextGenerator gen(default_opts, crafted, small_bin,
                                     static_cast<int64_t>(sizeof(small_bin)));
    TEST_EQ(gen.Generate("small.bin", "small.fbs", out_path), true);
    std::string contents;
    TEST_EQ(LoadFile(out_path.c_str(), false, &contents), true);
    TEST_ASSERT(contents.find("0x42 (1)") != std::string::npos);
    const std::string expected_str_col(
        "| ABC\x01\x02\x03\x04              | "
        "unknown",
        32);
    TEST_ASSERT(contents.find(expected_str_col) != std::string::npos);
    TEST_ASSERT(contents.find("| BC....               | unknown") !=
                std::string::npos);
    TEST_ASSERT(contents.find("+0x08") == std::string::npos);
    std::remove(out_path.c_str());
  }

  // Negative binary_length and nullptr binary safely clamp to empty span.
  {
    AnnotatedBinaryTextGenerator gen(opts, crafted, nullptr, -16);
    TEST_EQ(gen.Generate("null.bin", "null.fbs", out_path), true);
    std::remove(out_path.c_str());
  }

  // Unwritable output path returns false instead of silently reporting success.
  {
    AnnotatedBinaryTextGenerator gen(opts, crafted, small_bin,
                                     static_cast<int64_t>(sizeof(small_bin)));
    TEST_EQ(gen.Generate("small.bin", "small.fbs",
                         "/nonexistent_flatbuffers_dir_xyz/out.afb"),
            false);
  }
#endif  // FLATBUFFERS_NO_FILE_TESTS
}

void DeepNestingRecursionLimitTest() {
  const std::vector<uint8_t> bfbs =
      CompileSchemaToBfbs("table Chain { next: Chain; } root_type Chain;");

  // Build an 80-node linked list of tables (exceeding kMaxRecursionDepth = 64)
  // sharing a single vtable at offset 4.
  constexpr size_t kNumNodes = 80;
  constexpr size_t kVTableOffset = 4;
  constexpr size_t kFirstNodeOffset = 12;
  constexpr size_t kNodeSize = 8;  // int32 soffset + uint32 next uoffset
  std::vector<uint8_t> bin(kFirstNodeOffset + kNumNodes * kNodeSize, 0);

  // Header: root table at kFirstNodeOffset.
  WriteLE<uint32_t>(bin, 0, static_cast<uint32_t>(kFirstNodeOffset));
  // Shared VTable at offset 4: vtable_size = 6, table_size = 8, field 0 at +4.
  WriteLE<uint16_t>(bin, kVTableOffset, 6);
  WriteLE<uint16_t>(bin, kVTableOffset + 2, 8);
  WriteLE<uint16_t>(bin, kVTableOffset + 4, 4);

  for (size_t i = 0; i < kNumNodes; ++i) {
    const size_t node_off = kFirstNodeOffset + i * kNodeSize;
    WriteLE<int32_t>(bin, node_off,
                     static_cast<int32_t>(node_off - kVTableOffset));
    if (i + 1 < kNumNodes) {
      // Field 0 is at node_off + 4; next node is at node_off + 8 -> delta = 4.
      WriteLE<uint32_t>(bin, node_off + 4, 4);
    }
  }

  BinaryAnnotator annotator(bfbs.data(), bfbs.size(), bin.data(), bin.size(),
                            false);
  const auto sections = annotator.Annotate();
  TEST_EQ(sections.empty(), false);
  // Count table sections (RootTable + Table); must be capped at 64.
  size_t table_sections = 0;
  for (const auto& entry : sections) {
    if (entry.second.type == BinarySectionType::RootTable ||
        entry.second.type == BinarySectionType::Table) {
      ++table_sections;
    }
  }
  TEST_ASSERT(table_sections > 0 && table_sections <= 64);
}

}  // namespace

void BinaryAnnotatorSafeBuffersTest() {
  SafeBuffersHelpersTest();
  NullAndTruncatedInputsTest();
  Vector64OverflowAndOffset64WraparoundTest();
  UnionNoneAndShortTableUnderflowTest();
  MalformedSchemaCycleAndBoundsTest();
  CyclicTableTest();
  EmptyUnionStructSectionTest();
  UnionVectorTypeOffsetAndErrorAdvanceTest();
  DeepNestingRecursionLimitTest();
  ValidAnnotationAndTextGeneratorBoundsTest();
}

}  // namespace tests
}  // namespace flatbuffers
