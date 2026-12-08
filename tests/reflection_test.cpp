#include "reflection_test.h"

#include <cstring>
#include <limits>

#include "../src/bfbs_view.h"
#include "flatbuffers/bounded_access.h"
#include "flatbuffers/idl.h"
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
  {
    Parser service_parser;
    TEST_ASSERT(service_parser.Parse(
        "namespace example; table Request {} table Response {} "
        "rpc_service TestService { TestCall(Request):Response; }"));
    service_parser.Serialize();
    flatbuffers::BfbsView bounded_schema;
    TEST_ASSERT(flatbuffers::BfbsView::Create(
        service_parser.builder_.GetBufferPointer(),
        service_parser.builder_.GetSize(), bounded_schema));
    bounded::TableView service;
    TEST_ASSERT(
        bounded_schema.FindServiceByName("example.TestService", service));
    TEST_ASSERT(service.valid());
    bounded::TableView call;
    TEST_ASSERT(bounded_schema.FindRpcCallByName("example.TestService",
                                                 "TestCall", call));
    TEST_ASSERT(call.valid());
    if (call.valid()) {
      bounded::StringView call_name;
      TEST_ASSERT(call.GetString(reflection::RPCCall::VT_NAME, call_name));
      const char* call_name_data = nullptr;
      size_t call_name_length = 0;
      TEST_ASSERT(call_name.GetSpan(call_name_data, call_name_length));
      TEST_ASSERT(std::string(call_name_data, call_name_length) == "TestCall");
    }
    TEST_ASSERT(bounded_schema.FindRpcCallByName("example.TestService",
                                                 "Missing", call));
    TEST_ASSERT(!call.valid());

    Parser no_service_parser;
    TEST_ASSERT(no_service_parser.Parse("namespace example; table Item {}"));
    no_service_parser.Serialize();
    flatbuffers::BfbsView no_service_schema;
    TEST_ASSERT(flatbuffers::BfbsView::Create(
        no_service_parser.builder_.GetBufferPointer(),
        no_service_parser.builder_.GetSize(), no_service_schema));
    TEST_ASSERT(no_service_schema.FindServiceByName("Missing", service));
    TEST_ASSERT(!service.valid());
  }

  // Verify it, just in case:
  flatbuffers::Verifier verifier(
      reinterpret_cast<const uint8_t*>(bfbsfile.c_str()), bfbsfile.length());
  TEST_EQ(reflection::VerifySchemaBuffer(verifier), true);

  // Make sure the schema is what we expect it to be.
  auto& schema = *reflection::GetSchema(bfbsfile.c_str());
  Parser bounded_schema_parser;
  TEST_ASSERT(bounded_schema_parser.Deserialize(
      reinterpret_cast<const uint8_t*>(bfbsfile.data()), bfbsfile.size()));
  Parser pointer_schema_parser;
  TEST_ASSERT(pointer_schema_parser.Deserialize(&schema));
  const auto* schema_files = schema.fbs_files();
  TEST_NOTNULL(schema_files);
  if (schema_files) TEST_ASSERT(schema_files->size() > 0);
  TEST_EQ(bounded_schema_parser.files_included_per_file_.size(),
          pointer_schema_parser.files_included_per_file_.size());
  for (const auto& source_file :
       bounded_schema_parser.files_included_per_file_) {
    const auto pointer_file =
        pointer_schema_parser.files_included_per_file_.find(source_file.first);
    TEST_ASSERT(pointer_file !=
                pointer_schema_parser.files_included_per_file_.end());
    if (pointer_file == pointer_schema_parser.files_included_per_file_.end())
      continue;
    TEST_EQ(source_file.second.size(), pointer_file->second.size());
    auto bounded_include = source_file.second.begin();
    auto pointer_include = pointer_file->second.begin();
    for (; bounded_include != source_file.second.end();
         ++bounded_include, ++pointer_include) {
      TEST_EQ(bounded_include->filename, pointer_include->filename);
    }
  }
  TEST_EQ(bounded_schema_parser.structs_.vec.size(),
          pointer_schema_parser.structs_.vec.size());
  for (size_t index = 0; index < bounded_schema_parser.structs_.vec.size();
       ++index) {
    const auto* bounded_struct = bounded_schema_parser.structs_.vec[index];
    const auto* pointer_struct = pointer_schema_parser.structs_.vec[index];
    TEST_EQ(bounded_struct->name, pointer_struct->name);
    TEST_EQ(bounded_struct->fields.vec.size(),
            pointer_struct->fields.vec.size());
    for (size_t field_index = 0;
         field_index < bounded_struct->fields.vec.size(); ++field_index) {
      const auto* bounded_field = bounded_struct->fields.vec[field_index];
      const auto* pointer_field = pointer_struct->fields.vec[field_index];
      TEST_EQ(bounded_field->name, pointer_field->name);
      TEST_EQ(bounded_field->value.type.base_type,
              pointer_field->value.type.base_type);
      TEST_EQ(bounded_field->value.type.element,
              pointer_field->value.type.element);
      TEST_EQ(bounded_field->value.type.fixed_length,
              pointer_field->value.type.fixed_length);
      TEST_EQ(bounded_field->value.offset, pointer_field->value.offset);
      TEST_EQ(bounded_field->padding, pointer_field->padding);
      TEST_EQ(bounded_field->key, pointer_field->key);
      TEST_EQ(bounded_field->presence, pointer_field->presence);
      TEST_EQ(bounded_field->deprecated, pointer_field->deprecated);
      TEST_EQ(bounded_field->shared, pointer_field->shared);
      TEST_EQ(bounded_field->flexbuffer, pointer_field->flexbuffer);
      TEST_EQ(bounded_field->offset64, pointer_field->offset64);
      TEST_EQ(bounded_field->native_inline, pointer_field->native_inline);
      TEST_EQ(bounded_field->value.constant, pointer_field->value.constant);
      TEST_ASSERT(bounded_field->doc_comment == pointer_field->doc_comment);
      TEST_EQ(bounded_field->attributes.dict.size(),
              pointer_field->attributes.dict.size());
      for (const auto& bounded_attribute : bounded_field->attributes.dict) {
        const auto pointer_attribute =
            pointer_field->attributes.dict.find(bounded_attribute.first);
        TEST_ASSERT(pointer_attribute != pointer_field->attributes.dict.end());
        if (pointer_attribute != pointer_field->attributes.dict.end()) {
          TEST_EQ(bounded_attribute.second->constant,
                  pointer_attribute->second->constant);
        }
      }
      TEST_EQ((bounded_field->value.type.struct_def == nullptr),
              (pointer_field->value.type.struct_def == nullptr));
      if (bounded_field->value.type.struct_def &&
          pointer_field->value.type.struct_def) {
        TEST_EQ(bounded_field->value.type.struct_def->name,
                pointer_field->value.type.struct_def->name);
      }
      TEST_EQ((bounded_field->value.type.enum_def == nullptr),
              (pointer_field->value.type.enum_def == nullptr));
      if (bounded_field->value.type.enum_def &&
          pointer_field->value.type.enum_def) {
        TEST_EQ(bounded_field->value.type.enum_def->name,
                pointer_field->value.type.enum_def->name);
      }
      TEST_EQ((bounded_field->nested_flatbuffer == nullptr),
              (pointer_field->nested_flatbuffer == nullptr));
      if (bounded_field->nested_flatbuffer &&
          pointer_field->nested_flatbuffer) {
        TEST_EQ(bounded_field->nested_flatbuffer->name,
                pointer_field->nested_flatbuffer->name);
      }
    }
  }
  TEST_EQ(bounded_schema_parser.enums_.vec.size(),
          pointer_schema_parser.enums_.vec.size());
  for (size_t index = 0; index < bounded_schema_parser.enums_.vec.size();
       ++index) {
    const auto* bounded_enum = bounded_schema_parser.enums_.vec[index];
    const auto* pointer_enum = pointer_schema_parser.enums_.vec[index];
    TEST_EQ(bounded_enum->name, pointer_enum->name);
    TEST_EQ(bounded_enum->is_union, pointer_enum->is_union);
    TEST_EQ(bounded_enum->underlying_type.base_type,
            pointer_enum->underlying_type.base_type);
    TEST_EQ(bounded_enum->underlying_type.element,
            pointer_enum->underlying_type.element);
    TEST_EQ(bounded_enum->underlying_type.fixed_length,
            pointer_enum->underlying_type.fixed_length);
    TEST_ASSERT(bounded_enum->doc_comment == pointer_enum->doc_comment);
    TEST_EQ(bounded_enum->attributes.dict.size(),
            pointer_enum->attributes.dict.size());
    for (const auto& bounded_attribute : bounded_enum->attributes.dict) {
      const auto pointer_attribute =
          pointer_enum->attributes.dict.find(bounded_attribute.first);
      TEST_ASSERT(pointer_attribute != pointer_enum->attributes.dict.end());
      if (pointer_attribute != pointer_enum->attributes.dict.end()) {
        TEST_EQ(bounded_attribute.second->constant,
                pointer_attribute->second->constant);
      }
    }
    TEST_EQ(bounded_enum->Vals().size(), pointer_enum->Vals().size());
    for (size_t value_index = 0; value_index < bounded_enum->Vals().size();
         ++value_index) {
      const auto* bounded_value = bounded_enum->Vals()[value_index];
      const auto* pointer_value = pointer_enum->Vals()[value_index];
      TEST_EQ(bounded_value->name, pointer_value->name);
      TEST_EQ_STR(bounded_enum->ToString(*bounded_value).c_str(),
                  pointer_enum->ToString(*pointer_value).c_str());
      TEST_EQ(bounded_value->union_type.base_type,
              pointer_value->union_type.base_type);
      TEST_EQ(bounded_value->union_type.element,
              pointer_value->union_type.element);
      TEST_EQ(bounded_value->union_type.fixed_length,
              pointer_value->union_type.fixed_length);
      TEST_ASSERT(bounded_value->doc_comment == pointer_value->doc_comment);
      TEST_EQ(bounded_value->attributes.dict.size(),
              pointer_value->attributes.dict.size());
      for (const auto& bounded_attribute : bounded_value->attributes.dict) {
        const auto pointer_attribute =
            pointer_value->attributes.dict.find(bounded_attribute.first);
        TEST_ASSERT(pointer_attribute != pointer_value->attributes.dict.end());
        if (pointer_attribute != pointer_value->attributes.dict.end()) {
          TEST_EQ(bounded_attribute.second->constant,
                  pointer_attribute->second->constant);
        }
      }
    }
  }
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
  TEST_EQ(flatbuffers::Verify(schema, *schema.root_table(), flatbuf, length, 0,
                              1000000),
          false);
  TEST_EQ(
      flatbuffers::Verify(schema, *schema.root_table(), flatbuf, length, 64, 0),
      false);
  for (size_t truncated_size = 0;
       truncated_size < sizeof(flatbuffers::uoffset_t); ++truncated_size) {
    TEST_EQ(flatbuffers::Verify(schema, *schema.root_table(), flatbuf,
                                truncated_size),
            false);
  }
  std::vector<uint8_t> invalid_root(flatbuf, flatbuf + length);
  flatbuffers::WriteScalar<flatbuffers::uoffset_t>(
      invalid_root.data(),
      (std::numeric_limits<flatbuffers::uoffset_t>::max)());
  TEST_EQ(flatbuffers::Verify(schema, *schema.root_table(), invalid_root.data(),
                              invalid_root.size()),
          false);
  std::vector<uint8_t> invalid_nested_offset(flatbuf, flatbuf + length);
  auto* mutable_root = flatbuffers::GetAnyRoot(invalid_nested_offset.data());
  auto* name_offset = mutable_root->GetAddressOf(Monster::VT_NAME);
  TEST_NOTNULL(name_offset);
  flatbuffers::WriteScalar<flatbuffers::uoffset_t>(
      name_offset, (std::numeric_limits<flatbuffers::uoffset_t>::max)());
  TEST_EQ(flatbuffers::Verify(schema, *schema.root_table(),
                              invalid_nested_offset.data(),
                              invalid_nested_offset.size()),
          false);
  std::vector<uint8_t> invalid_scalar_alignment(flatbuf, flatbuf + length);
  auto* alignment_root =
      flatbuffers::GetAnyRoot(invalid_scalar_alignment.data());
  auto* table_bytes = reinterpret_cast<uint8_t*>(alignment_root);
  const auto vtable_delta =
      flatbuffers::ReadScalar<flatbuffers::soffset_t>(table_bytes);
  auto* vtable = table_bytes - vtable_delta;
  auto* hp_vtable_entry = vtable + Monster::VT_HP;
  const auto hp_offset =
      flatbuffers::ReadScalar<flatbuffers::voffset_t>(hp_vtable_entry);
  TEST_ASSERT(hp_offset != 0);
  flatbuffers::WriteScalar<flatbuffers::voffset_t>(hp_vtable_entry,
                                                   hp_offset + 1);
  TEST_EQ(flatbuffers::Verify(schema, *schema.root_table(),
                              invalid_scalar_alignment.data(),
                              invalid_scalar_alignment.size()),
          false);
  std::vector<uint8_t> size_prefixed(sizeof(flatbuffers::uoffset_t) + length);
  flatbuffers::WriteScalar<flatbuffers::uoffset_t>(
      size_prefixed.data(), static_cast<flatbuffers::uoffset_t>(length));
  std::memcpy(size_prefixed.data() + sizeof(flatbuffers::uoffset_t), flatbuf,
              length);
  flatbuffers::bounded::TableView bounded_size_prefixed_root;
  TEST_EQ(flatbuffers::bounded::BufferView(size_prefixed.data(),
                                           size_prefixed.size())
              .GetRoot(bounded_size_prefixed_root, true),
          true);
  TEST_EQ(flatbuffers::VerifySizePrefixed(schema, *schema.root_table(),
                                          size_prefixed.data(),
                                          size_prefixed.size()),
          true);
  for (size_t truncated_size = 0;
       truncated_size < sizeof(flatbuffers::uoffset_t) * 2; ++truncated_size) {
    TEST_EQ(
        flatbuffers::VerifySizePrefixed(schema, *schema.root_table(),
                                        size_prefixed.data(), truncated_size),
        false);
  }
  flatbuffers::WriteScalar<flatbuffers::uoffset_t>(
      size_prefixed.data(),
      static_cast<flatbuffers::uoffset_t>(sizeof(flatbuffers::uoffset_t)));
  TEST_EQ(flatbuffers::VerifySizePrefixed(schema, *schema.root_table(),
                                          size_prefixed.data(),
                                          size_prefixed.size()),
          false);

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
  for (size_t i = 0; i < inventory->size(); ++i) {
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
  for (size_t i = 0; i < any_strings->size(); ++i) {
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
  const std::vector<uint8_t> original_resizingbuf = resizingbuf;
  TEST_ASSERT(!TrySetString(schema, "foreign pointer",
                            GetFieldS(root, name_field), &resizingbuf));
  TEST_ASSERT(resizingbuf == original_resizingbuf);

  // Reject a malformed root graph before changing any string bytes or offsets.
  std::vector<uint8_t> malformed_graph = resizingbuf;
  auto* malformed_root = flatbuffers::GetAnyRoot(malformed_graph.data());
  const auto* malformed_name = GetFieldS(*malformed_root, name_field);
  const std::vector<uint8_t> before_malformed_resize = malformed_graph;
  flatbuffers::WriteScalar(
      malformed_graph.data(),
      static_cast<flatbuffers::uoffset_t>(~flatbuffers::uoffset_t(0)));
  const std::vector<uint8_t> malformed_input = malformed_graph;
  TEST_ASSERT(!TrySetString(schema, "replacement with a different size",
                            malformed_name, &malformed_graph));
  TEST_ASSERT(malformed_graph == malformed_input);
  // The buffer is intentionally invalid after the root offset is changed.
  TEST_ASSERT(malformed_input != before_malformed_resize);

  std::vector<uint8_t> malformed_vector_graph = resizingbuf;
  auto* vector_graph_root =
      flatbuffers::GetAnyRoot(malformed_vector_graph.data());
  const auto* vector_graph_inventory =
      GetFieldV<uint8_t>(*vector_graph_root, *fields->LookupByKey("inventory"));
  const size_t vector_graph_count = vector_graph_inventory->size();
  flatbuffers::WriteScalar(
      malformed_vector_graph.data(),
      static_cast<flatbuffers::uoffset_t>(~flatbuffers::uoffset_t(0)));
  const std::vector<uint8_t> before_malformed_vector_resize =
      malformed_vector_graph;
  TEST_ASSERT(ResizeAnyVector(
                  schema, static_cast<uoffset_t>(vector_graph_count + 1),
                  reinterpret_cast<const VectorOfAny*>(vector_graph_inventory),
                  static_cast<uoffset_t>(vector_graph_count), sizeof(uint8_t),
                  &malformed_vector_graph) == nullptr);
  TEST_ASSERT(malformed_vector_graph == before_malformed_vector_resize);

  TEST_ASSERT(TrySetString(schema, "totally new string",
                           GetFieldS(**rroot, name_field), &resizingbuf));
  // Keep the legacy void API working on valid in-buffer strings.
  SetString(schema, "totally new string", GetFieldS(**rroot, name_field),
            &resizingbuf);
  // Here resizingbuf has changed, but rroot is still valid.
  TEST_EQ_STR(GetFieldS(**rroot, name_field)->c_str(), "totally new string");
  // Now lets extend a vector by 100 elements (10 -> 110).
  auto& inventory_field = *fields->LookupByKey("inventory");
  const std::vector<uint8_t> before_foreign_vector = resizingbuf;
  ResizeVector<uint8_t>(
      schema, 110, 50, GetFieldV<uint8_t>(root, inventory_field), &resizingbuf);
  TEST_ASSERT(resizingbuf == before_foreign_vector);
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
  {
    std::vector<uint8_t> rejected_destination;
    const uint8_t truncated_input[sizeof(uoffset_t) - 1] = {};
    TEST_NULL(flatbuffers::AddFlatBuffer(rejected_destination, truncated_input,
                                         sizeof(truncated_input)));
    TEST_EQ(rejected_destination.size(), 0);
    const auto string_buffer = stringfbb.GetBufferSpan();
    std::vector<uint8_t> malformed_input(string_buffer.begin(),
                                         string_buffer.end());
    flatbuffers::WriteScalar(
        malformed_input.data(),
        static_cast<uoffset_t>(malformed_input.size() - 1));
    TEST_NULL(flatbuffers::AddFlatBuffer(
        rejected_destination, malformed_input.data(), malformed_input.size()));
    TEST_EQ(rejected_destination.size(), 0);
  }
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
  bool rejected_truncated_view = false;
  for (size_t truncated_length = length; truncated_length > 0;
       --truncated_length) {
    if (truncated_length == length) continue;
    flatbuffers::bounded::TableView truncated_bounded_root;
    if (!flatbuffers::bounded::BufferView(flatbuf, truncated_length)
             .GetRoot(truncated_bounded_root)) {
      continue;
    }
    flatbuffers::FlatBufferBuilder rejected_fbb;
    const auto rejected_root = flatbuffers::CopyTable(
        rejected_fbb, schema, *root_table, truncated_bounded_root, true);
    if (!rejected_root.o) {
      TEST_EQ(rejected_fbb.GetSize(), 0U);
      rejected_truncated_view = true;
      break;
    }
  }
  TEST_ASSERT(rejected_truncated_view);

  flatbuffers::bounded::TableView bounded_root;
  TEST_ASSERT(
      flatbuffers::bounded::BufferView(flatbuf, length).GetRoot(bounded_root));
  flatbuffers::bounded::TableView invalid_bounded_root;
  TEST_EQ(flatbuffers::CopyTable(fbb, schema, *root_table, invalid_bounded_root,
                                 true)
              .o,
          0U);
  auto root_offset =
      flatbuffers::CopyTable(fbb, schema, *root_table, bounded_root, true);
  TEST_ASSERT(root_offset.o != 0);
  fbb.Finish(root_offset, MonsterIdentifier());
  // Compare the additive bounded API with the legacy API and validate both
  // copies semantically.
  flatbuffers::FlatBufferBuilder legacy_fbb;
  auto legacy_root_offset = flatbuffers::CopyTable(
      legacy_fbb, schema, *root_table, *flatbuffers::GetAnyRoot(flatbuf), true);
  legacy_fbb.Finish(legacy_root_offset, MonsterIdentifier());
  TEST_EQ(fbb.GetSize(), legacy_fbb.GetSize());
  TEST_EQ(std::memcmp(fbb.GetBufferPointer(), legacy_fbb.GetBufferPointer(),
                      fbb.GetSize()),
          0);
  AccessFlatBufferTest(fbb.GetBufferPointer(), fbb.GetSize());
  AccessFlatBufferTest(legacy_fbb.GetBufferPointer(), legacy_fbb.GetSize());

  // Callers retaining the BFBS bytes can use an extent-carrying schema path.
  size_t root_object_index = schema.objects()->size();
  for (size_t i = 0; i < schema.objects()->size(); ++i) {
    if (schema.objects()->Get(static_cast<uoffset_t>(i)) == root_table) {
      root_object_index = i;
      break;
    }
  }
  TEST_ASSERT(root_object_index < schema.objects()->size());
  size_t struct_object_index = schema.objects()->size();
  for (size_t i = 0; i < schema.objects()->size(); ++i) {
    if (schema.objects()->Get(static_cast<uoffset_t>(i))->is_struct()) {
      struct_object_index = i;
      break;
    }
  }
  TEST_ASSERT(struct_object_index < schema.objects()->size());
  flatbuffers::FlatBufferBuilder rejected_struct_fbb;
  TEST_EQ(flatbuffers::CopyTable(
              rejected_struct_fbb,
              reinterpret_cast<const uint8_t*>(bfbsfile.data()),
              bfbsfile.size(), struct_object_index, bounded_root, true)
              .o,
          0U);
  TEST_EQ(rejected_struct_fbb.GetSize(), 0U);
  flatbuffers::FlatBufferBuilder bounded_schema_fbb;
  const auto bounded_schema_root = flatbuffers::CopyTable(
      bounded_schema_fbb, reinterpret_cast<const uint8_t*>(bfbsfile.data()),
      bfbsfile.size(), root_object_index, bounded_root, true);
  TEST_ASSERT(bounded_schema_root.o != 0);
  if (bounded_schema_root.o) {
    bounded_schema_fbb.Finish(bounded_schema_root, MonsterIdentifier());
    TEST_EQ(bounded_schema_fbb.GetSize(), fbb.GetSize());
    TEST_EQ(std::memcmp(bounded_schema_fbb.GetBufferPointer(),
                        fbb.GetBufferPointer(), fbb.GetSize()),
            0);
  }

  flatbuffers::FlatBufferBuilder rejected_schema_fbb;
  TEST_EQ(flatbuffers::CopyTable(rejected_schema_fbb, nullptr, 0,
                                 root_object_index, bounded_root, true)
              .o,
          0U);
  TEST_EQ(rejected_schema_fbb.GetSize(), 0U);
  TEST_EQ(flatbuffers::CopyTable(
              rejected_schema_fbb,
              reinterpret_cast<const uint8_t*>(bfbsfile.data()),
              bfbsfile.size(), schema.objects()->size(), bounded_root, true)
              .o,
          0U);
  TEST_EQ(rejected_schema_fbb.GetSize(), 0U);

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

}  // namespace tests
}  // namespace flatbuffers
