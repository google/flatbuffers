#include "reflection_test.h"

#include <vector>

#include "flatbuffers/idl.h"
#include "flatbuffers/minireflect.h"
#include "flatbuffers/reflection.h"
#include "flatbuffers/reflection_generated.h"
#include "flatbuffers/util.h"
#include "flatbuffers/verifier.h"
#include "monster_test.h"
#include "monster_test_generated.h"
#include "test_assert.h"
#include "tests/arrays_test_generated.h"

namespace flatbuffers {
namespace tests {

using namespace MyGame::Example;

void ReflectionTest(const std::string& tests_data_path, uint8_t* flatbuf,
                    size_t length) {
  // Load a binary schema.
  std::string bfbsfile;
  TEST_EQ(flatbuffers::LoadFile((tests_data_path + "monster_test.bfbs").c_str(),
                                true, &bfbsfile),
          true);

  // Verify it, just in case:
  flatbuffers::Verifier verifier(
      reinterpret_cast<const uint8_t*>(bfbsfile.c_str()), bfbsfile.length());
  TEST_EQ(reflection::VerifySchemaBuffer(verifier), true);

  // Make sure the schema is what we expect it to be.
  auto& schema = *reflection::GetSchema(bfbsfile.c_str());
  auto root_table = schema.root_table();

  // Check the declaration files.
  TEST_EQ_STR(root_table->name()->c_str(), "MyGame.Example.Monster");
  TEST_EQ_STR(root_table->declaration_file()->c_str(), "//monster_test.fbs");
  TEST_EQ_STR(
      schema.objects()->LookupByKey("TableA")->declaration_file()->c_str(),
      "//include_test/include_test1.fbs");
  TEST_EQ_STR(schema.objects()
                  ->LookupByKey("MyGame.OtherNameSpace.Unused")
                  ->declaration_file()
                  ->c_str(),
              "//include_test/sub/include_test2.fbs");
  TEST_EQ_STR(schema.enums()
                  ->LookupByKey("MyGame.OtherNameSpace.FromInclude")
                  ->declaration_file()
                  ->c_str(),
              "//include_test/sub/include_test2.fbs");

  // Check scheam filenames and their includes.
  TEST_EQ(schema.fbs_files()->size(), 3);

  const auto fbs0 = schema.fbs_files()->Get(0);
  TEST_EQ_STR(fbs0->filename()->c_str(), "//include_test/include_test1.fbs");
  const auto fbs0_includes = fbs0->included_filenames();
  TEST_EQ(fbs0_includes->size(), 2);

  // TODO(caspern): Should we force or disallow inclusion of self?
  TEST_EQ_STR(fbs0_includes->Get(0)->c_str(),
              "//include_test/include_test1.fbs");
  TEST_EQ_STR(fbs0_includes->Get(1)->c_str(),
              "//include_test/sub/include_test2.fbs");

  const auto fbs1 = schema.fbs_files()->Get(1);
  TEST_EQ_STR(fbs1->filename()->c_str(),
              "//include_test/sub/include_test2.fbs");
  const auto fbs1_includes = fbs1->included_filenames();
  TEST_EQ(fbs1_includes->size(), 2);
  TEST_EQ_STR(fbs1_includes->Get(0)->c_str(),
              "//include_test/include_test1.fbs");
  TEST_EQ_STR(fbs1_includes->Get(1)->c_str(),
              "//include_test/sub/include_test2.fbs");

  const auto fbs2 = schema.fbs_files()->Get(2);
  TEST_EQ_STR(fbs2->filename()->c_str(), "//monster_test.fbs");
  const auto fbs2_includes = fbs2->included_filenames();
  TEST_EQ(fbs2_includes->size(), 1);
  TEST_EQ_STR(fbs2_includes->Get(0)->c_str(),
              "//include_test/include_test1.fbs");

  // Check Root table fields
  auto fields = root_table->fields();
  auto hp_field_ptr = fields->LookupByKey("hp");
  TEST_NOTNULL(hp_field_ptr);
  auto& hp_field = *hp_field_ptr;
  TEST_EQ_STR(hp_field.name()->c_str(), "hp");
  TEST_EQ(hp_field.id(), 2);
  TEST_EQ(hp_field.type()->base_type(), reflection::Short);

  auto friendly_field_ptr = fields->LookupByKey("friendly");
  TEST_NOTNULL(friendly_field_ptr);
  TEST_NOTNULL(friendly_field_ptr->attributes());
  TEST_NOTNULL(friendly_field_ptr->attributes()->LookupByKey("priority"));

  // Make sure the table index is what we expect it to be.
  auto pos_field_ptr = fields->LookupByKey("pos");
  TEST_NOTNULL(pos_field_ptr);
  TEST_EQ(pos_field_ptr->type()->base_type(), reflection::Obj);
  auto pos_table_ptr = schema.objects()->Get(pos_field_ptr->type()->index());
  TEST_NOTNULL(pos_table_ptr);
  TEST_EQ_STR(pos_table_ptr->name()->c_str(), "MyGame.Example.Vec3");

  // Test nullability of fields: hp is a 0-default scalar, pos is a struct =>
  // optional, and name is a required string => not optional.
  TEST_EQ(hp_field.optional(), false);
  TEST_EQ(pos_field_ptr->optional(), true);
  TEST_EQ(fields->LookupByKey("name")->optional(), false);

  // Now use it to dynamically access a buffer.
  auto& root = *flatbuffers::GetAnyRoot(flatbuf);

  // Verify the buffer first using reflection based verification
  TEST_EQ(flatbuffers::Verify(schema, *schema.root_table(), flatbuf, length),
          true);

  auto hp = flatbuffers::GetFieldI<uint16_t>(root, hp_field);
  TEST_EQ(hp, 80);

  // Rather than needing to know the type, we can also get the value of
  // any field as an int64_t/double/string, regardless of what it actually is.
  auto hp_int64 = flatbuffers::GetAnyFieldI(root, hp_field);
  TEST_EQ(hp_int64, 80);
  auto hp_double = flatbuffers::GetAnyFieldF(root, hp_field);
  TEST_EQ(hp_double, 80.0);
  auto hp_string = flatbuffers::GetAnyFieldS(root, hp_field, &schema);
  TEST_EQ_STR(hp_string.c_str(), "80");

  // Get struct field through reflection
  auto pos_struct = flatbuffers::GetFieldStruct(root, *pos_field_ptr);
  TEST_NOTNULL(pos_struct);
  TEST_EQ(flatbuffers::GetAnyFieldF(*pos_struct,
                                    *pos_table_ptr->fields()->LookupByKey("z")),
          3.0f);

  auto test3_field = pos_table_ptr->fields()->LookupByKey("test3");
  auto test3_struct = flatbuffers::GetFieldStruct(*pos_struct, *test3_field);
  TEST_NOTNULL(test3_struct);
  auto test3_object = schema.objects()->Get(test3_field->type()->index());

  TEST_EQ(flatbuffers::GetAnyFieldF(*test3_struct,
                                    *test3_object->fields()->LookupByKey("a")),
          10);

  // We can also modify it.
  flatbuffers::SetField<uint16_t>(&root, hp_field, 200);
  hp = flatbuffers::GetFieldI<uint16_t>(root, hp_field);
  TEST_EQ(hp, 200);

  // We can also set fields generically:
  flatbuffers::SetAnyFieldI(&root, hp_field, 300);
  hp_int64 = flatbuffers::GetAnyFieldI(root, hp_field);
  TEST_EQ(hp_int64, 300);
  flatbuffers::SetAnyFieldF(&root, hp_field, 300.5);
  hp_int64 = flatbuffers::GetAnyFieldI(root, hp_field);
  TEST_EQ(hp_int64, 300);
  flatbuffers::SetAnyFieldS(&root, hp_field, "300");
  hp_int64 = flatbuffers::GetAnyFieldI(root, hp_field);
  TEST_EQ(hp_int64, 300);

  // Test buffer is valid after the modifications
  TEST_EQ(flatbuffers::Verify(schema, *schema.root_table(), flatbuf, length),
          true);

  // Reset it, for further tests.
  flatbuffers::SetField<uint16_t>(&root, hp_field, 80);

  // More advanced functionality: changing the size of items in-line!
  // First we put the FlatBuffer inside an std::vector.
  std::vector<uint8_t> resizingbuf(flatbuf, flatbuf + length);
  // Find the field we want to modify.
  auto& name_field = *fields->LookupByKey("name");
  // Get the root.
  // This time we wrap the result from GetAnyRoot in a smartpointer that
  // will keep rroot valid as resizingbuf resizes.
  auto rroot = flatbuffers::piv(flatbuffers::GetAnyRoot(resizingbuf.data()),
                                resizingbuf);
  SetString(schema, "totally new string", GetFieldS(**rroot, name_field),
            &resizingbuf);
  // Here resizingbuf has changed, but rroot is still valid.
  TEST_EQ_STR(GetFieldS(**rroot, name_field)->c_str(), "totally new string");
  // Now lets extend a vector by 100 elements (10 -> 110).
  auto& inventory_field = *fields->LookupByKey("inventory");
  auto rinventory = flatbuffers::piv(
      flatbuffers::GetFieldV<uint8_t>(**rroot, inventory_field), resizingbuf);
  flatbuffers::ResizeVector<uint8_t>(schema, 110, 50, *rinventory,
                                     &resizingbuf);
  // rinventory still valid, so lets read from it.
  TEST_EQ(rinventory->Get(10), 50);

  // For reflection uses not covered already, there is a more powerful way:
  // we can simply generate whatever object we want to add/modify in a
  // FlatBuffer of its own, then add that to an existing FlatBuffer:
  // As an example, let's add a string to an array of strings.
  // First, find our field:
  auto& testarrayofstring_field = *fields->LookupByKey("testarrayofstring");
  // Find the vector value:
  auto rtestarrayofstring = flatbuffers::piv(
      flatbuffers::GetFieldV<flatbuffers::Offset<flatbuffers::String>>(
          **rroot, testarrayofstring_field),
      resizingbuf);
  // It's a vector of 2 strings, to which we add one more, initialized to
  // offset 0.
  flatbuffers::ResizeVector<flatbuffers::Offset<flatbuffers::String>>(
      schema, 3, 0, *rtestarrayofstring, &resizingbuf);
  // Here we just create a buffer that contans a single string, but this
  // could also be any complex set of tables and other values.
  flatbuffers::FlatBufferBuilder stringfbb;
  stringfbb.Finish(stringfbb.CreateString("hank"));
  // Add the contents of it to our existing FlatBuffer.
  // We do this last, so the pointer doesn't get invalidated (since it is
  // at the end of the buffer):
  auto string_ptr = flatbuffers::AddFlatBuffer(
      resizingbuf, stringfbb.GetBufferPointer(), stringfbb.GetSize());
  // Finally, set the new value in the vector.
  rtestarrayofstring->MutateOffset(2, string_ptr);
  TEST_EQ_STR(rtestarrayofstring->Get(0)->c_str(), "bob");
  TEST_EQ_STR(rtestarrayofstring->Get(2)->c_str(), "hank");
  // Test integrity of all resize operations above.
  flatbuffers::Verifier resize_verifier(
      reinterpret_cast<const uint8_t*>(resizingbuf.data()), resizingbuf.size());
  TEST_EQ(VerifyMonsterBuffer(resize_verifier), true);

  // Test buffer is valid using reflection as well
  TEST_EQ(flatbuffers::Verify(schema, *schema.root_table(), resizingbuf.data(),
                              resizingbuf.size()),
          true);

  // As an additional test, also set it on the name field.
  // Note: unlike the name change above, this just overwrites the offset,
  // rather than changing the string in-place.
  SetFieldT(*rroot, name_field, string_ptr);
  TEST_EQ_STR(GetFieldS(**rroot, name_field)->c_str(), "hank");

  // Using reflection, rather than mutating binary FlatBuffers, we can also copy
  // tables and other things out of other FlatBuffers into a FlatBufferBuilder,
  // either part or whole.
  flatbuffers::FlatBufferBuilder fbb;
  auto root_offset = flatbuffers::CopyTable(
      fbb, schema, *root_table, *flatbuffers::GetAnyRoot(flatbuf), true);
  fbb.Finish(root_offset, MonsterIdentifier());
  // Test that it was copied correctly:
  AccessFlatBufferTest(fbb.GetBufferPointer(), fbb.GetSize());

  // Test buffer is valid using reflection as well
  TEST_EQ(flatbuffers::Verify(schema, *schema.root_table(),
                              fbb.GetBufferPointer(), fbb.GetSize()),
          true);
}

// Test that ForAllFields with reverse=true iterates fields in descending
// ID order. This exercises a fix for an operator precedence bug where the
// expression `size() - i + 1` was evaluated as `(size() - i) + 1` instead
// of the correct `size() - (i + 1)`, causing an out-of-bounds read.
void ForAllFieldsReverseTest(const std::string& tests_data_path) {
  // Load the binary schema.
  std::string bfbsfile;
  TEST_EQ(flatbuffers::LoadFile((tests_data_path + "monster_test.bfbs").c_str(),
                                true, &bfbsfile),
          true);

  // Verify the schema.
  flatbuffers::Verifier verifier(
      reinterpret_cast<const uint8_t*>(bfbsfile.c_str()), bfbsfile.length());
  TEST_EQ(reflection::VerifySchemaBuffer(verifier), true);

  auto& schema = *reflection::GetSchema(bfbsfile.c_str());

  // Use the Stat table which has 3 fields with sequential IDs:
  //   id:string   (id: 0)
  //   val:long     (id: 1)
  //   count:ushort (id: 2)
  auto stat_object = schema.objects()->LookupByKey("MyGame.Example.Stat");
  TEST_NOTNULL(stat_object);
  TEST_EQ(stat_object->fields()->size(), 3u);

  // Test forward iteration: fields should come in ascending ID order (0,1,2).
  {
    std::vector<uint16_t> forward_ids;
    flatbuffers::ForAllFields(
        stat_object, /*reverse=*/false,
        [&forward_ids](const reflection::Field* field) {
          forward_ids.push_back(field->id());
        });
    TEST_EQ(forward_ids.size(), 3u);
    TEST_EQ(forward_ids[0], 0);  // id
    TEST_EQ(forward_ids[1], 1);  // val
    TEST_EQ(forward_ids[2], 2);  // count
  }

  // Test reverse iteration: fields should come in descending ID order (2,1,0).
  // With the old buggy code `size() - i + 1`, at i=0 this would compute
  // index 3 - 0 + 1 = 4, which is out of bounds for a size-3 vector.
  {
    std::vector<uint16_t> reverse_ids;
    flatbuffers::ForAllFields(
        stat_object, /*reverse=*/true,
        [&reverse_ids](const reflection::Field* field) {
          reverse_ids.push_back(field->id());
        });
    TEST_EQ(reverse_ids.size(), 3u);
    TEST_EQ(reverse_ids[0], 2);  // count (highest ID first)
    TEST_EQ(reverse_ids[1], 1);  // val
    TEST_EQ(reverse_ids[2], 0);  // id (lowest ID last)
  }

  // Also test with the root Monster table which has many fields and
  // non-sequential definition order vs. ID order (e.g., pos=id:0, hp=id:2,
  // mana=id:1). This ensures the ID-to-index mapping works correctly.
  auto root_table = schema.root_table();
  TEST_NOTNULL(root_table);
  {
    std::vector<uint16_t> forward_ids;
    flatbuffers::ForAllFields(
        root_table, /*reverse=*/false,
        [&forward_ids](const reflection::Field* field) {
          forward_ids.push_back(field->id());
        });
    // Verify ascending order.
    for (size_t i = 1; i < forward_ids.size(); ++i) {
      TEST_ASSERT(forward_ids[i - 1] < forward_ids[i]);
    }
  }
  {
    std::vector<uint16_t> reverse_ids;
    flatbuffers::ForAllFields(
        root_table, /*reverse=*/true,
        [&reverse_ids](const reflection::Field* field) {
          reverse_ids.push_back(field->id());
        });
    // Verify descending order.
    for (size_t i = 1; i < reverse_ids.size(); ++i) {
      TEST_ASSERT(reverse_ids[i - 1] > reverse_ids[i]);
    }
  }
}

void MiniReflectFlatBuffersTest(uint8_t* flatbuf) {
  auto s =
      flatbuffers::FlatBufferToString(flatbuf, Monster::MiniReflectTypeTable());
  TEST_EQ_STR(
      s.c_str(),
      "{ "
      "pos: { x: 1.0, y: 2.0, z: 3.0, test1: 0.0, test2: Red, test3: "
      "{ a: 10, b: 20 } }, "
      "hp: 80, "
      "name: \"MyMonster\", "
      "inventory: [ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 ], "
      "test_type: Monster, "
      "test: { name: \"Fred\" }, "
      "test4: [ { a: 10, b: 20 }, { a: 30, b: 40 } ], "
      "testarrayofstring: [ \"bob\", \"fred\", \"bob\", \"fred\" ], "
      "testarrayoftables: [ { hp: 1000, name: \"Barney\" }, { name: \"Fred\" "
      "}, "
      "{ name: \"Wilma\" } ], "
      // TODO(wvo): should really print this nested buffer correctly.
      "testnestedflatbuffer: [ 124, 0, 0, 0, 77, 79, 78, 83, 0, 0, 114, 0, 16, "
      "0, 0, 0, 4, 0, 6, 0, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "
      "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "
      "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "
      "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "
      "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 12, 0, 114, 0, 0, 0, 0, 0, 0, 0, "
      "8, 0, 0, 0, 0, 0, 192, 127, 13, 0, 0, 0, 78, 101, 115, 116, 101, 100, "
      "77, 111, 110, 115, 116, 101, 114, 0, 0, 0 ], "
      "testarrayofstring2: [ \"jane\", \"mary\" ], "
      "testarrayofsortedstruct: [ { id: 0, distance: 0 }, "
      "{ id: 2, distance: 20 }, { id: 3, distance: 30 }, "
      "{ id: 4, distance: 40 } ], "
      "flex: [ 210, 4, 5, 2 ], "
      "test5: [ { a: 10, b: 20 }, { a: 30, b: 40 } ], "
      "vector_of_enums: [ Blue, Green ], "
      "scalar_key_sorted_tables: [ { id: \"miss\" } ], "
      "nan_default: nan "
      "}");

  Test test(16, 32);
  Vec3 vec(1, 2, 3, 1.5, Color_Red, test);
  flatbuffers::FlatBufferBuilder vec_builder;
  vec_builder.Finish(vec_builder.CreateStruct(vec));
  auto vec_buffer = vec_builder.Release();
  auto vec_str = flatbuffers::FlatBufferToString(vec_buffer.data(),
                                                 Vec3::MiniReflectTypeTable());
  TEST_EQ_STR(vec_str.c_str(),
              "{ x: 1.0, y: 2.0, z: 3.0, test1: 1.5, test2: Red, test3: { a: "
              "16, b: 32 } }");
}

void MiniReflectFixedLengthArrayTest() {
  // VS10 does not support typed enums, exclude from tests
#if !defined(_MSC_VER) || _MSC_VER >= 1700
  flatbuffers::FlatBufferBuilder fbb;
  MyGame::Example::ArrayStruct aStruct(2, 12, 1);
  auto aTable = MyGame::Example::CreateArrayTable(fbb, &aStruct);
  fbb.Finish(aTable);

  auto flatbuf = fbb.Release();
  auto s = flatbuffers::FlatBufferToString(
      flatbuf.data(), MyGame::Example::ArrayTableTypeTable());
  TEST_EQ_STR(
      "{ "
      "a: { a: 2.0, "
      "b: [ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 ], "
      "c: 12, "
      "d: [ { a: [ 0, 0 ], b: A, c: [ A, A ], d: [ 0, 0 ] }, "
      "{ a: [ 0, 0 ], b: A, c: [ A, A ], d: [ 0, 0 ] } ], "
      "e: 1, f: [ 0, 0 ] } "
      "}",
      s.c_str());
#endif
}

namespace {

static DetachedBuffer BuildMinimalTableBuffer() {
  FlatBufferBuilder fbb;
  const auto start = fbb.StartTable();
  fbb.Finish(Offset<Table>(fbb.EndTable(start)));
  return fbb.Release();
}

static DetachedBuffer BuildSingleFieldSchemaBuffer(
    const std::string& obj_name, const std::string& field_name,
    reflection::BaseType base_type,
    reflection::BaseType element = reflection::None, uint16_t field_id = 0,
    uint16_t field_offset = 4, bool is_struct = false, int32_t bytesize = 0,
    int32_t minalign = 1) {
  FlatBufferBuilder sbuilder;
  const auto f_type =
      reflection::CreateType(sbuilder, base_type, element, -1, 0, 4, 0);
  const auto f_name = sbuilder.CreateString(field_name);
  const auto f_off = reflection::CreateField(sbuilder, f_name, f_type, field_id,
                                             field_offset);
  std::vector<Offset<reflection::Field>> fields_vec{f_off};
  const auto fields = sbuilder.CreateVectorOfSortedTables(&fields_vec);
  const auto o_name = sbuilder.CreateString(obj_name);
  const auto obj_off = reflection::CreateObject(
      sbuilder, o_name, fields, is_struct, minalign, bytesize);
  std::vector<Offset<reflection::Object>> objs_vec{obj_off};
  const auto objects = sbuilder.CreateVectorOfSortedTables(&objs_vec);
  std::vector<Offset<reflection::Enum>> enums_vec;
  const auto enums = sbuilder.CreateVectorOfSortedTables(&enums_vec);
  const auto schema_off =
      reflection::CreateSchema(sbuilder, objects, enums, 0, 0, obj_off);
  reflection::FinishSchemaBuffer(sbuilder, schema_off);
  return sbuilder.Release();
}

}  // namespace

void ReflectionVerifierHardeningTest() {
  const auto valid_schema_buf =
      BuildSingleFieldSchemaBuffer("SafeNs.Root", "x", reflection::Int);
  Verifier sv(valid_schema_buf.data(), valid_schema_buf.size());
  TEST_EQ(reflection::VerifySchemaBuffer(sv), true);
  const auto* valid_schema = reflection::GetSchema(valid_schema_buf.data());
  const auto minimal_buf = BuildMinimalTableBuffer();
  TEST_EQ(flatbuffers::Verify(*valid_schema, *valid_schema->root_table(),
                              minimal_buf.data(), minimal_buf.size()),
          true);

  // 1) Null and sub-minimum buffers must fail closed without OOB reads.
  const uint8_t tiny[7] = {4, 0, 0, 0, 0, 0, 0};
  TEST_EQ(flatbuffers::Verify(*valid_schema, *valid_schema->root_table(),
                              nullptr, 0),
          false);
  TEST_EQ(flatbuffers::Verify(*valid_schema, *valid_schema->root_table(), tiny,
                              sizeof(tiny)),
          false);
  TEST_EQ(flatbuffers::VerifySizePrefixed(
              *valid_schema, *valid_schema->root_table(), nullptr, 0),
          false);
  TEST_EQ(flatbuffers::VerifySizePrefixed(
              *valid_schema, *valid_schema->root_table(), tiny, sizeof(tiny)),
          false);
  {
    FlatBufferBuilder sp_fbb;
    const auto sp_start = sp_fbb.StartTable();
    sp_fbb.FinishSizePrefixed(Offset<Table>(sp_fbb.EndTable(sp_start)));
    TEST_EQ(flatbuffers::VerifySizePrefixed(
                *valid_schema, *valid_schema->root_table(),
                sp_fbb.GetBufferPointer(), sp_fbb.GetSize()),
            true);
    std::vector<uint8_t> bad_sp(
        sp_fbb.GetBufferPointer(),
        sp_fbb.GetBufferPointer() + sp_fbb.GetSize());
    WriteScalar<uoffset_t>(bad_sp.data(),
                           static_cast<uoffset_t>(bad_sp.size() + 16));
    TEST_EQ(flatbuffers::VerifySizePrefixed(
                *valid_schema, *valid_schema->root_table(), bad_sp.data(),
                bad_sp.size()),
            false);
  }

  // 2) VerifyObject must fail closed on None, table-level Array, and
  // MaxBaseType sentinel values even in -DNDEBUG builds.
  for (const auto bad_type :
       {reflection::None, reflection::Array, reflection::MaxBaseType}) {
    const auto bad_schema_buf =
        BuildSingleFieldSchemaBuffer("SafeNs.Root", "x", bad_type);
    const auto* bad_schema = reflection::GetSchema(bad_schema_buf.data());
    TEST_EQ(flatbuffers::Verify(*bad_schema, *bad_schema->root_table(),
                                minimal_buf.data(), minimal_buf.size()),
            false);
  }

  // 3) Out-of-bounds vtable field_offset on String / Vector / Obj must be
  // rejected before dereferencing Table::GetPointer.
  {
    // Hand-crafted 20-byte buffer:
    // [0..3]: root uoffset = 12 (table at byte 12)
    // [4..9]: vtable: vsize = 6, table_size = 8, slot[0] = 0x1000 (OOB!)
    // [10..11]: padding
    // [12..15]: soffset to vtable = 8 (12 - 8 = 4)
    // [16..19]: table payload = 0
    const uint8_t oob_vtable_buf[20] = {
        12, 0, 0, 0, 6, 0, 8, 0, 0x00, 0x10,
        0,  0, 8, 0, 0, 0, 0, 0, 0,    0};
    for (const auto ptr_type : {reflection::String, reflection::Vector}) {
      const auto sbuf = BuildSingleFieldSchemaBuffer(
          "SafeNs.Root", "f", ptr_type, reflection::UByte);
      const auto* sc = reflection::GetSchema(sbuf.data());
      TEST_EQ(flatbuffers::Verify(*sc, *sc->root_table(), oob_vtable_buf,
                                  sizeof(oob_vtable_buf)),
              false);
    }
  }

  // 4) Union vector with present values vector and missing _type vector must
  // return false instead of dereferencing a null type_vec.
  {
    FlatBufferBuilder sbuilder;
    const auto u_name = sbuilder.CreateString("U");
    const auto none_name = sbuilder.CreateString("NONE");
    const auto item_name = sbuilder.CreateString("Item");
    const auto str_type =
        reflection::CreateType(sbuilder, reflection::String);
    const auto ev0 = reflection::CreateEnumVal(sbuilder, none_name, 0);
    const auto ev1 =
        reflection::CreateEnumVal(sbuilder, item_name, 1, str_type);
    std::vector<Offset<reflection::EnumVal>> evs{ev0, ev1};
    const auto ev_vec = sbuilder.CreateVector(evs);
    const auto utype_t =
        reflection::CreateType(sbuilder, reflection::UType, reflection::None, 0);
    const auto enum_off =
        reflection::CreateEnum(sbuilder, u_name, ev_vec, true, utype_t);
    std::vector<Offset<reflection::Enum>> enums_vec{enum_off};
    const auto enums = sbuilder.CreateVectorOfSortedTables(&enums_vec);

    const auto f_utype_name = sbuilder.CreateString("u_type");
    const auto f_utype_type = reflection::CreateType(
        sbuilder, reflection::Vector, reflection::UType, 0);
    const auto f_utype =
        reflection::CreateField(sbuilder, f_utype_name, f_utype_type, 0, 4);
    const auto f_uval_name = sbuilder.CreateString("u");
    const auto f_uval_type = reflection::CreateType(
        sbuilder, reflection::Vector, reflection::Union, 0);
    const auto f_uval =
        reflection::CreateField(sbuilder, f_uval_name, f_uval_type, 1, 6);
    std::vector<Offset<reflection::Field>> fvec{f_utype, f_uval};
    const auto fields = sbuilder.CreateVectorOfSortedTables(&fvec);
    const auto root_name = sbuilder.CreateString("Root");
    const auto root_obj =
        reflection::CreateObject(sbuilder, root_name, fields, false, 4, 0);
    std::vector<Offset<reflection::Object>> ovec{root_obj};
    const auto objects = sbuilder.CreateVectorOfSortedTables(&ovec);
    const auto sc_off =
        reflection::CreateSchema(sbuilder, objects, enums, 0, 0, root_obj);
    reflection::FinishSchemaBuffer(sbuilder, sc_off);
    const auto uvec_schema_buf = sbuilder.Release();
    const auto* uvec_schema = reflection::GetSchema(uvec_schema_buf.data());

    // Build table with slot 6 (u values vector) populated as empty vector, but
    // slot 4 (u_type vector) omitted.
    FlatBufferBuilder dbuilder;
    std::vector<Offset<String>> empty_offsets;
    const auto vals_off = dbuilder.CreateVector(empty_offsets);
    const auto tstart = dbuilder.StartTable();
    dbuilder.AddOffset(6, vals_off);
    dbuilder.Finish(Offset<Table>(dbuilder.EndTable(tstart)));
    TEST_EQ(flatbuffers::Verify(*uvec_schema, *uvec_schema->root_table(),
                                dbuilder.GetBufferPointer(),
                                dbuilder.GetSize()),
            false);
  }

  // 5) Zero-size struct in schema must fail closed without division by zero.
  {
    const auto bad_struct_schema = BuildSingleFieldSchemaBuffer(
        "SafeNs.BadStruct", "x", reflection::Int, reflection::None, 0, 0,
        /*is_struct=*/true, /*bytesize=*/0, /*minalign=*/4);
    const auto* sc = reflection::GetSchema(bad_struct_schema.data());
    TEST_EQ(flatbuffers::Verify(*sc, *sc->root_table(), minimal_buf.data(),
                                minimal_buf.size()),
            false);
  }

  // 6) ForAllFields must reject out-of-bounds and duplicate field IDs without
  // writing past field_to_id_map.
  {
    const auto oob_id_schema = BuildSingleFieldSchemaBuffer(
        "SafeNs.BadId", "x", reflection::Int, reflection::None,
        /*field_id=*/4096);
    const auto* sc = reflection::GetSchema(oob_id_schema.data());
    size_t visited = 0;
    flatbuffers::ForAllFields(
        sc->root_table(), /*reverse=*/false,
        [&visited](const reflection::Field*) { ++visited; });
    TEST_EQ(visited, 0u);
  }
}

void BfbsDeserializeHardeningTest() {
  TEST_EQ(flatbuffers::IsSchemaIdentifier(" Monster"), false);
  TEST_EQ(flatbuffers::IsSchemaIdentifier("Monster_1"), true);
  TEST_EQ(flatbuffers::IsSchemaIdentifier("1Monster"), false);
  TEST_EQ(flatbuffers::IsSchemaIdentifier("Bad/Field"), false);

  TEST_EQ(flatbuffers::IsQualifiedSchemaIdentifier("MyGame.Example.Monster"),
          true);
  TEST_EQ(flatbuffers::IsQualifiedSchemaIdentifier("Monster"), true);
  TEST_EQ(flatbuffers::IsQualifiedSchemaIdentifier("/tmp/escape.Victim"),
          false);
  TEST_EQ(flatbuffers::IsQualifiedSchemaIdentifier("../escape.Victim"), false);
  TEST_EQ(flatbuffers::IsQualifiedSchemaIdentifier("MyGame..Monster"), false);
  TEST_EQ(flatbuffers::IsQualifiedSchemaIdentifier("C:Escape.Victim"), false);
  TEST_EQ(flatbuffers::IsQualifiedSchemaIdentifier("Back\\Slash.Victim"),
          false);

  TEST_EQ(flatbuffers::IsSafeRelativeSubpath("."), true);
  TEST_EQ(flatbuffers::IsSafeRelativeSubpath("MyGame/Example"), true);
  TEST_EQ(flatbuffers::IsSafeRelativeSubpath("Monster.lua"), true);
  TEST_EQ(flatbuffers::IsSafeRelativeSubpath(""), false);
  TEST_EQ(flatbuffers::IsSafeRelativeSubpath("/abs/path"), false);
  TEST_EQ(flatbuffers::IsSafeRelativeSubpath("../escape"), false);
  TEST_EQ(flatbuffers::IsSafeRelativeSubpath("MyGame/../escape"), false);
  TEST_EQ(flatbuffers::IsSafeRelativeSubpath("C:/escape"), false);

  // Sub-minimum binary schema buffers must fail without OOB reads.
  {
    const uint8_t tiny_bfbs[6] = {'B', 'F', 'B', 'S', 0, 0};
    Parser p;
    TEST_EQ(p.Deserialize(nullptr, 0), false);
    TEST_EQ(p.Deserialize(tiny_bfbs, sizeof(tiny_bfbs)), false);
  }

  // Valid qualified identifier control must deserialize cleanly.
  {
    const auto good_bfbs = BuildSingleFieldSchemaBuffer(
        "SafeNs.SubNs.SafeTable", "safe_field", reflection::Int);
    Verifier v(good_bfbs.data(), good_bfbs.size());
    TEST_EQ(reflection::VerifySchemaBuffer(v), true);
    Parser p;
    TEST_EQ(p.Deserialize(good_bfbs.data(), good_bfbs.size()), true);
  }

  // Crafted binary schemas that pass flatbuffer structural verification but
  // embed path-traversal or invalid identifiers must be rejected.
  const char* const bad_object_names[] = {
      "/abs/escape.Victim",    "../escape.Victim",
      "SafeNs/../Victim",      "SafeNs..Victim",
      "Drive:Escape.Victim",   "Back\\Slash.Victim",
      ".LeadingDot",           "TrailingDot.",
  };
  for (const char* bad_name : bad_object_names) {
    const auto bad_bfbs =
        BuildSingleFieldSchemaBuffer(bad_name, "ok_field", reflection::Int);
    Verifier v(bad_bfbs.data(), bad_bfbs.size());
    TEST_EQ(reflection::VerifySchemaBuffer(v), true);
    Parser p;
    TEST_EQ(p.Deserialize(bad_bfbs.data(), bad_bfbs.size()), false);
  }

  // Invalid field names and out-of-bounds field IDs must also be rejected.
  {
    const auto bad_field_bfbs = BuildSingleFieldSchemaBuffer(
        "SafeNs.Table", "../bad_field", reflection::Int);
    Verifier v(bad_field_bfbs.data(), bad_field_bfbs.size());
    TEST_EQ(reflection::VerifySchemaBuffer(v), true);
    Parser p;
    TEST_EQ(p.Deserialize(bad_field_bfbs.data(), bad_field_bfbs.size()), false);
  }
  {
    const auto bad_id_bfbs = BuildSingleFieldSchemaBuffer(
        "SafeNs.Table", "ok_field", reflection::Int, reflection::None,
        /*field_id=*/99);
    Verifier v(bad_id_bfbs.data(), bad_id_bfbs.size());
    TEST_EQ(reflection::VerifySchemaBuffer(v), true);
    Parser p;
    TEST_EQ(p.Deserialize(bad_id_bfbs.data(), bad_id_bfbs.size()), false);
  }
  {
    FlatBufferBuilder sbuilder;
    const auto f_type = reflection::CreateType(sbuilder, reflection::Int);
    const auto f0_name = sbuilder.CreateString("a");
    const auto f1_name = sbuilder.CreateString("b");
    const auto f0 = reflection::CreateField(sbuilder, f0_name, f_type, 0, 4);
    const auto f1 = reflection::CreateField(sbuilder, f1_name, f_type, 0, 6);
    std::vector<Offset<reflection::Field>> fvec{f0, f1};
    const auto fields = sbuilder.CreateVectorOfSortedTables(&fvec);
    const auto o_name = sbuilder.CreateString("SafeNs.DupIds");
    const auto obj_off =
        reflection::CreateObject(sbuilder, o_name, fields, false, 4, 0);
    std::vector<Offset<reflection::Object>> ovec{obj_off};
    const auto objects = sbuilder.CreateVectorOfSortedTables(&ovec);
    std::vector<Offset<reflection::Enum>> evec;
    const auto enums = sbuilder.CreateVectorOfSortedTables(&evec);
    const auto sc_off =
        reflection::CreateSchema(sbuilder, objects, enums, 0, 0, obj_off);
    reflection::FinishSchemaBuffer(sbuilder, sc_off);
    const auto dup_bfbs = sbuilder.Release();

    Verifier v(dup_bfbs.data(), dup_bfbs.size());
    TEST_EQ(reflection::VerifySchemaBuffer(v), true);
    Parser p;
    TEST_EQ(p.Deserialize(dup_bfbs.data(), dup_bfbs.size()), false);

    const auto* sc = reflection::GetSchema(dup_bfbs.data());
    size_t visited = 0;
    flatbuffers::ForAllFields(
        sc->root_table(), /*reverse=*/false,
        [&visited](const reflection::Field*) { ++visited; });
    TEST_EQ(visited, 0u);
  }
}

}  // namespace tests
}  // namespace flatbuffers
