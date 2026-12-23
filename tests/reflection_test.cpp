#include "reflection_test.h"

#include <limits>

#include "flatbuffers/minireflect.h"
#include "flatbuffers/reflection.h"
#include "flatbuffers/reflection_generated.h"
#include "flatbuffers/verifier.h"
#include "monster_test.h"
#include "monster_test_generated.h"
#include "test_assert.h"
#include "tests/arrays_test_generated.h"

namespace flatbuffers {
namespace tests {

using namespace MyGame::Example;

template <typename T>
static bool MutateReflectionScalar(const void* table_ptr, voffset_t field,
                                   T value) {
  auto* table = const_cast<Table*>(reinterpret_cast<const Table*>(table_ptr));
  auto* address = table->GetAddressOf(field);
  if (!address) return false;
  WriteScalar<T>(address, value);
  return true;
}

static void ReflectionMalformedIndexTest(const std::string& bfbsfile,
                                         const uint8_t* flatbuf,
                                         size_t flatbuf_size) {
  // Invalid field IDs must not index beyond the field-to-ID mapping.
  {
    std::string malformed = bfbsfile;
    auto* schema = GetMutableRoot<reflection::Schema>(&malformed[0]);
    auto object = schema->objects()->LookupByKey("MyGame.Example.Stat");
    TEST_NOTNULL(object);
    auto field = object->fields()->Get(object->fields()->size() - 1);
    TEST_ASSERT(MutateReflectionScalar<uint16_t>(
        field, reflection::Field::VT_ID, 0xffff));
    TEST_EQ(field->id(), 0xffff);

    std::vector<uint32_t> mapping;
    TEST_EQ(reflection_internal::BuildFieldIdMap(object, mapping), false);
    TEST_EQ(mapping.size(), 0U);

    std::vector<uint16_t> ids;
    flatbuffers::ForAllFields(
        object, false,
        [&ids](const reflection::Field* item) { ids.push_back(item->id()); });
    TEST_EQ(ids.size(), 0U);
  }

  // An invalid object index must reject reflection verification and produce a
  // safe fallback when formatting a reflected value.
  {
    std::string malformed = bfbsfile;
    auto* schema = GetMutableRoot<reflection::Schema>(&malformed[0]);
    auto object = schema->root_table();
    auto field = object->fields()->LookupByKey("pos");
    TEST_NOTNULL(field);
    TEST_EQ(field->type()->base_type(), reflection::Obj);
    TEST_ASSERT(MutateReflectionScalar<int32_t>(
        field->type(), reflection::Type::VT_INDEX,
        (std::numeric_limits<int32_t>::max)()));

    Verifier schema_verifier(reinterpret_cast<const uint8_t*>(malformed.data()),
                             malformed.size());
    TEST_ASSERT(reflection::VerifySchemaBuffer(schema_verifier));
    TEST_EQ(flatbuffers::Verify(*schema, *schema->root_table(), flatbuf,
                                flatbuf_size),
            false);
    TEST_EQ_STR(flatbuffers::GetAnyValueS(reflection::Obj, flatbuf, schema,
                                          (std::numeric_limits<int32_t>::max)())
                    .c_str(),
                "(unknown object)");
  }

  // CopyTable must reject invalid encoded BaseType values before dispatching
  // on the enum or using the value as a type-size index.
  {
    std::string malformed = bfbsfile;
    auto* schema = GetMutableRoot<reflection::Schema>(&malformed[0]);
    auto field = schema->root_table()->fields()->LookupByKey("hp");
    TEST_NOTNULL(field);
    TEST_ASSERT(MutateReflectionScalar<int8_t>(
        field->type(), reflection::Type::VT_BASE_TYPE, 127));

    Verifier schema_verifier(reinterpret_cast<const uint8_t*>(malformed.data()),
                             malformed.size());
    TEST_ASSERT(reflection::VerifySchemaBuffer(schema_verifier));
    auto* malformed_schema = GetRoot<reflection::Schema>(malformed.data());
    FlatBufferBuilder builder;
    auto copied =
        CopyTable(builder, *malformed_schema, *malformed_schema->root_table(),
                  *GetAnyRoot(flatbuf), false);
    TEST_EQ(copied.o, 0U);
    TEST_EQ(builder.GetSize(), 0U);
  }

  // CopyTable must also reject invalid vector element types before
  // interpreting them as reflection enums.
  {
    std::string malformed = bfbsfile;
    auto* schema = GetMutableRoot<reflection::Schema>(&malformed[0]);
    auto field =
        schema->root_table()->fields()->LookupByKey("testarrayoftables");
    TEST_NOTNULL(field);
    TEST_ASSERT(MutateReflectionScalar<int8_t>(
        field->type(), reflection::Type::VT_ELEMENT, 127));

    Verifier schema_verifier(reinterpret_cast<const uint8_t*>(malformed.data()),
                             malformed.size());
    TEST_ASSERT(reflection::VerifySchemaBuffer(schema_verifier));
    auto* malformed_schema = GetRoot<reflection::Schema>(malformed.data());
    FlatBufferBuilder builder;
    auto copied =
        CopyTable(builder, *malformed_schema, *malformed_schema->root_table(),
                  *GetAnyRoot(flatbuf), false);
    TEST_EQ(copied.o, 0U);
    TEST_EQ(builder.GetSize(), 0U);
  }

  // CopyTable must reject an invalid schema object index before any lookup.
  {
    std::string malformed = bfbsfile;
    auto* schema = GetMutableRoot<reflection::Schema>(&malformed[0]);
    auto field = schema->root_table()->fields()->LookupByKey("pos");
    TEST_NOTNULL(field);
    TEST_ASSERT(MutateReflectionScalar<int32_t>(
        field->type(), reflection::Type::VT_INDEX,
        (std::numeric_limits<int32_t>::max)()));

    Verifier schema_verifier(reinterpret_cast<const uint8_t*>(malformed.data()),
                             malformed.size());
    TEST_ASSERT(reflection::VerifySchemaBuffer(schema_verifier));
    auto* malformed_schema = GetRoot<reflection::Schema>(malformed.data());
    FlatBufferBuilder builder;
    auto copied =
        CopyTable(builder, *malformed_schema, *malformed_schema->root_table(),
                  *GetAnyRoot(flatbuf), false);
    TEST_EQ(copied.o, 0U);
    TEST_EQ(builder.GetSize(), 0U);
  }

  // The union verifier must reject an invalid enum index before lookup.
  {
    std::string malformed = bfbsfile;
    auto* schema = GetMutableRoot<reflection::Schema>(&malformed[0]);
    auto field = schema->root_table()->fields()->LookupByKey("test");
    TEST_NOTNULL(field);
    TEST_EQ(field->type()->base_type(), reflection::Union);
    TEST_ASSERT(MutateReflectionScalar<int32_t>(
        field->type(), reflection::Type::VT_INDEX,
        (std::numeric_limits<int32_t>::max)()));

    Verifier schema_verifier(reinterpret_cast<const uint8_t*>(malformed.data()),
                             malformed.size());
    TEST_ASSERT(reflection::VerifySchemaBuffer(schema_verifier));
    TEST_EQ(flatbuffers::Verify(*schema, *schema->root_table(), flatbuf,
                                flatbuf_size),
            false);
  }

  // Optional union_type metadata must be present for a non-NONE union value.
  {
    std::string malformed = bfbsfile;
    auto* schema = GetMutableRoot<reflection::Schema>(&malformed[0]);
    const auto* union_field =
        schema->root_table()->fields()->LookupByKey("test");
    TEST_NOTNULL(union_field);
    if (!union_field) return;
    const auto* enum_def = schema->enums()->Get(union_field->type()->index());
    TEST_NOTNULL(enum_def);
    if (!enum_def) return;
    const auto* monster = MyGame::Example::GetMonster(flatbuf);
    const auto* enum_val =
        enum_def->values()->Get(static_cast<uoffset_t>(monster->test_type()));
    TEST_NOTNULL(enum_val);
    if (!enum_val) return;
    auto* enum_val_table =
        reinterpret_cast<Table*>(const_cast<reflection::EnumVal*>(enum_val));
    auto* vtable = const_cast<uint8_t*>(enum_val_table->GetVTable());
    WriteScalar<voffset_t>(vtable + reflection::EnumVal::VT_UNION_TYPE, 0);

    Verifier schema_verifier(reinterpret_cast<const uint8_t*>(malformed.data()),
                             malformed.size());
    TEST_ASSERT(reflection::VerifySchemaBuffer(schema_verifier));
    TEST_EQ(flatbuffers::Verify(*schema, *schema->root_table(), flatbuf,
                                flatbuf_size),
            false);
  }

  // CopyTable rejects missing required reflection fields before dereferencing
  // their types or mutating the builder.
  {
    std::string malformed = bfbsfile;
    auto* schema = GetMutableRoot<reflection::Schema>(&malformed[0]);
    const auto* field = schema->root_table()->fields()->LookupByKey("name");
    TEST_NOTNULL(field);
    if (!field) return;
    auto* field_table =
        reinterpret_cast<Table*>(const_cast<reflection::Field*>(field));
    auto* vtable = const_cast<uint8_t*>(field_table->GetVTable());
    WriteScalar<voffset_t>(vtable + reflection::Field::VT_TYPE, 0);

    FlatBufferBuilder builder;
    auto copied = CopyTable(builder, *schema, *schema->root_table(),
                            *GetAnyRoot(flatbuf), false);
    TEST_EQ(copied.o, 0U);
    TEST_EQ(builder.GetSize(), 0U);
  }

  // CopyTable rejects an object with its required fields vector absent.
  {
    std::string malformed = bfbsfile;
    auto* schema = GetMutableRoot<reflection::Schema>(&malformed[0]);
    auto* object_table = reinterpret_cast<Table*>(
        const_cast<reflection::Object*>(schema->root_table()));
    auto* vtable = const_cast<uint8_t*>(object_table->GetVTable());
    WriteScalar<voffset_t>(vtable + reflection::Object::VT_FIELDS, 0);

    FlatBufferBuilder builder;
    auto copied =
        CopyTable(builder, *schema, *schema->root_table(), *GetAnyRoot(flatbuf),
                  false);
    TEST_EQ(copied.o, 0U);
    TEST_EQ(builder.GetSize(), 0U);
  }

  // Object-vector verification must check its schema object index too.
  {
    std::string malformed = bfbsfile;
    auto* schema = GetMutableRoot<reflection::Schema>(&malformed[0]);
    auto field =
        schema->root_table()->fields()->LookupByKey("testarrayoftables");
    TEST_NOTNULL(field);
    TEST_EQ(field->type()->element(), reflection::Obj);
    TEST_ASSERT(MutateReflectionScalar<int32_t>(
        field->type(), reflection::Type::VT_INDEX,
        (std::numeric_limits<int32_t>::max)()));

    Verifier schema_verifier(reinterpret_cast<const uint8_t*>(malformed.data()),
                             malformed.size());
    TEST_ASSERT(reflection::VerifySchemaBuffer(schema_verifier));
    TEST_EQ(flatbuffers::Verify(*schema, *schema->root_table(), flatbuf,
                                flatbuf_size),
            false);
  }
}

void ReflectionTest(const std::string& tests_data_path, uint8_t* flatbuf,
                    size_t length) {
  // Invalid enum values must not index outside the type-size table.
  static_assert(GetTypeSize(static_cast<reflection::BaseType>(
                    reflection::MaxBaseType + 1)) == 0,
                "Out-of-range base types have no serialized size");
  volatile int out_of_range_base_type = reflection::MaxBaseType + 1;
  TEST_EQ(
      GetTypeSize(static_cast<reflection::BaseType>(out_of_range_base_type)),
      0U);
  TEST_EQ_STR(reflection::EnumNameBaseType(reflection::MaxBaseType),
              "MaxBaseType");
  TEST_EQ_STR(reflection::EnumNameBaseType(static_cast<reflection::BaseType>(
                  reflection::MaxBaseType + 1)),
              "");
  TEST_EQ_STR(reflection::EnumNameAdvancedFeatures(
                  reflection::DefaultVectorsAndStrings),
              "DefaultVectorsAndStrings");
  TEST_EQ_STR(reflection::EnumNameAdvancedFeatures(
                  static_cast<reflection::AdvancedFeatures>(3)),
              "");
  // Load a binary schema.
  std::string bfbsfile;
  TEST_EQ(flatbuffers::LoadFile((tests_data_path + "monster_test.bfbs").c_str(),
                                true, &bfbsfile),
          true);

  // Verify it, just in case:
  flatbuffers::Verifier verifier(
      reinterpret_cast<const uint8_t*>(bfbsfile.c_str()), bfbsfile.length());
  TEST_EQ(reflection::VerifySchemaBuffer(verifier), true);
  ReflectionMalformedIndexTest(bfbsfile, flatbuf, length);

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

  // Generic vector access keeps valid values and rejects indexes past the
  // vector extent without computing an out-of-range element address.
  const auto any_inventory_field = fields->LookupByKey("inventory");
  auto inventory = flatbuffers::GetFieldAnyV(root, *any_inventory_field);
  const auto typed_inventory = GetMonster(flatbuf)->inventory();
  TEST_NOTNULL(inventory);
  TEST_EQ(inventory->size(), typed_inventory->size());
  for (flatbuffers::uoffset_t i = 0; i < inventory->size(); ++i) {
    TEST_EQ(flatbuffers::GetAnyVectorElemI(
                inventory, any_inventory_field->type()->element(), i),
            typed_inventory->Get(i));
  }
  const auto inventory_size = static_cast<size_t>(inventory->size());
  const auto first_inventory_address =
      flatbuffers::GetAnyVectorElemAddressOf<uint8_t>(inventory, 0, 1);
  TEST_NOTNULL(first_inventory_address);
  TEST_EQ(*first_inventory_address, typed_inventory->Get(0));
  TEST_EQ(flatbuffers::GetAnyVectorElemAddressOf<uint8_t>(inventory,
                                                          inventory_size, 1),
          static_cast<uint8_t*>(nullptr));
  TEST_EQ(
      flatbuffers::GetAnyVectorElemI(
          inventory, any_inventory_field->type()->element(), inventory_size),
      0);
  TEST_EQ(
      flatbuffers::GetAnyVectorElemF(
          inventory, any_inventory_field->type()->element(), inventory_size),
      0.0);
  TEST_EQ_STR(
      flatbuffers::GetAnyVectorElemS(
          inventory, any_inventory_field->type()->element(), inventory_size)
          .c_str(),
      "");
  const auto any_strings_field = fields->LookupByKey("testarrayofstring");
  const auto any_strings = flatbuffers::GetFieldAnyV(root, *any_strings_field);
  const auto typed_strings = GetMonster(flatbuf)->testarrayofstring();
  TEST_EQ(any_strings->size(), typed_strings->size());
  for (flatbuffers::uoffset_t i = 0; i < any_strings->size(); ++i) {
    const auto string_element =
        flatbuffers::GetAnyVectorElemPointer<flatbuffers::String>(any_strings,
                                                                  i);
    TEST_NOTNULL(string_element);
    TEST_EQ_STR(string_element->c_str(), typed_strings->Get(i)->c_str());
  }
  TEST_EQ(flatbuffers::GetAnyVectorElemPointer<flatbuffers::String>(
              any_strings, static_cast<size_t>(any_strings->size())),
          static_cast<flatbuffers::String*>(nullptr));

  flatbuffers::SetAnyVectorElemI(
      inventory, any_inventory_field->type()->element(), inventory_size, 99);
  TEST_EQ(flatbuffers::GetAnyVectorElemI(
              inventory, any_inventory_field->type()->element(), 0),
          typed_inventory->Get(0));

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
#ifdef NDEBUG
  rinventory->Mutate(110, 100);
  TEST_EQ(rinventory->Get(10), 50);
#endif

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
#ifdef NDEBUG
  // Out-of-range mutable-vector operations are ignored in release builds.
  rtestarrayofstring->MutateOffset(3, string_ptr);
  TEST_EQ_STR(rtestarrayofstring->Get(2)->c_str(), "hank");
#endif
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
    flatbuffers::ForAllFields(stat_object, /*reverse=*/false,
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
    flatbuffers::ForAllFields(stat_object, /*reverse=*/true,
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
    flatbuffers::ForAllFields(root_table, /*reverse=*/false,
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
    flatbuffers::ForAllFields(root_table, /*reverse=*/true,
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

}  // namespace tests
}  // namespace flatbuffers
