#ifndef TESTS_BINARY_ANNOTATOR_TEST_H
#define TESTS_BINARY_ANNOTATOR_TEST_H

#include "binary_annotator.h"
#include "flatbuffers/flatbuffers.h"
#include "flatbuffers/reflection_generated.h"
#include "test_assert.h"

namespace flatbuffers {
namespace tests {

// Regression test: a union-typed field may reference an enum whose values
// carry no union_type (VerifySchemaBuffer() does not check for this). Such a
// schema is a valid flatbuffer and used to crash the annotator with a null
// dereference in BuildUnion().
void BinaryAnnotatorNullUnionTypeTest() {
  // Build a reflection schema by hand:
  //   table M { t: ubyte (id 0); u: [union] E (id 1) }
  //   enum E { NONE = 0, A = 1 }   // a plain enum, no union members
  //   root_type M;
  FlatBufferBuilder fbb;

  const auto enum_val_none_name = fbb.CreateString("NONE");
  // EnumVal "NONE" (index 0) with NO union_type.
  const auto enum_val_none = reflection::CreateEnumVal(
      fbb, enum_val_none_name, 0);
  const auto enum_val_a_name = fbb.CreateString("A");
  // EnumVal "A" (index 1) with NO union_type: a plain enum value.
  const auto enum_val_a = reflection::CreateEnumVal(fbb, enum_val_a_name, 1);

  const auto enum_name = fbb.CreateString("E");
  const auto enum_vals = fbb.CreateVector(
      std::vector<Offset<reflection::EnumVal>> { enum_val_none, enum_val_a });
  const auto ubyte_type = reflection::CreateType(
      fbb, reflection::BaseType::UByte);
  // Enum E: a plain (non-union) enum with two values.
  const auto enumeration = reflection::CreateEnum(
      fbb, enum_name, enum_vals, /*is_union=*/false, ubyte_type);

  const auto union_type = reflection::CreateType(
      fbb, reflection::BaseType::Union, reflection::BaseType::None,
      /*index=*/0);
  const auto field_t_name = fbb.CreateString("t");
  const auto field_t_type = reflection::CreateType(
      fbb, reflection::BaseType::UByte);
  // The union type field, one ID below the union value field.
  const auto field_t = reflection::CreateField(
      fbb, field_t_name, field_t_type, /*id=*/0);
  const auto field_u_name = fbb.CreateString("u");
  // The union value field; its type references enum E (index 0).
  const auto field_u = reflection::CreateField(
      fbb, field_u_name, union_type, /*id=*/1);

  const auto object_name = fbb.CreateString("M");
  const auto fields = fbb.CreateVector(
      std::vector<Offset<reflection::Field>> { field_t, field_u });
  const auto object = reflection::CreateObject(fbb, object_name, fields);

  const auto objects = fbb.CreateVector(
      std::vector<Offset<reflection::Object>> { object });
  const auto enums = fbb.CreateVector(
      std::vector<Offset<reflection::Enum>> { enumeration });
  const auto schema_offset = reflection::CreateSchema(
      fbb, objects, enums, /*file_ident=*/0, /*file_ext=*/0,
      /*root_table=*/object);
  fbb.Finish(schema_offset, "BFBS");
  const auto schema = fbb.GetBufferPointer();
  const auto schema_size = fbb.GetSize();

  // A minimal binary: a root table whose vtable carries both fields, with the
  // union type byte set to the valid enum index 1 and a valid offset for the
  // union payload.
  // clang-format off
  const uint8_t binary[] = {
      0x0C, 0x00, 0x00, 0x00,  // [0]  root uoffset -> table at 12
      0x00, 0x00, 0x00, 0x00,  // [4]  padding (no file identifier)
      0x00, 0x00, 0x00, 0x00,  // [8]  padding
      0xEC, 0xFF, 0xFF, 0xFF,  // [12] soffset -20 -> vtable at 32
      0x01, 0x00, 0x00, 0x00,  // [16] t = 1 (valid enum value index)
      0x04, 0x00, 0x00, 0x00,  // [20] u = uoffset -> payload at 24
      0xAA, 0xBB, 0xCC, 0xDD,  // [24] union payload
      0x00, 0x00, 0x00, 0x00,  // [28] padding
      0x08, 0x00, 0x0C, 0x00,  // [32] vtable: size 8, table size 12
      0x04, 0x00, 0x08, 0x00,  // [36] vtable slots: t = 4, u = 8
  };
  // clang-format on

  flatbuffers::Verifier schema_verifier(schema, schema_size);
  TEST_EQ(reflection::VerifySchemaBuffer(schema_verifier), true);

  BinaryAnnotator annotator(
      schema, static_cast<const uint64_t>(schema_size), binary,
      static_cast<const uint64_t>(sizeof(binary)),
      /*is_size_prefixed=*/false);
  // Used to SIGSEGV in BuildUnion() on the null union_type.
  auto sections = annotator.Annotate();
  TEST_EQ(sections.empty(), false);
}

}  // namespace tests
}  // namespace flatbuffers

#endif  // TESTS_BINARY_ANNOTATOR_TEST_H
