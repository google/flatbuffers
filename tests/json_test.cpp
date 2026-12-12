#include "json_test.h"

#include "flatbuffers/flatbuffers.h"
#include "flatbuffers/idl.h"
#include "monster_test_bfbs_generated.h"
#include "monster_test_generated.h"
#include "optional_scalars_generated.h"
#include "test_assert.h"

namespace flatbuffers {
namespace tests {

using namespace MyGame::Example;

// Check stringify of an default enum value to json
void JsonDefaultTest(const std::string& tests_data_path) {
  // load FlatBuffer schema (.fbs) from disk
  std::string schemafile;
  TEST_EQ(flatbuffers::LoadFile((tests_data_path + "monster_test.fbs").c_str(),
                                false, &schemafile),
          true);
  // parse schema first, so we can use it to parse the data after
  flatbuffers::Parser parser;
  auto include_test_path =
      flatbuffers::ConCatPathFileName(tests_data_path, "include_test");
  const char* include_directories[] = {tests_data_path.c_str(),
                                       include_test_path.c_str(), nullptr};

  TEST_EQ(parser.Parse(schemafile.c_str(), include_directories), true);
  // create incomplete monster and store to json
  parser.opts.output_default_scalars_in_json = true;
  parser.opts.output_enum_identifiers = true;
  flatbuffers::FlatBufferBuilder builder;
  auto name = builder.CreateString("default_enum");
  MonsterBuilder color_monster(builder);
  color_monster.add_name(name);
  FinishMonsterBuffer(builder, color_monster.Finish());
  std::string jsongen;
  auto result = GenText(parser, builder.GetBufferPointer(), &jsongen);
  TEST_NULL(result);
  // default value of the "color" field is Blue
  TEST_EQ(std::string::npos != jsongen.find("color: \"Blue\""), true);
  // default value of the "testf" field is 3.14159
  TEST_EQ(std::string::npos != jsongen.find("testf: 3.14159"), true);
}

void BoundedJsonMalformedTableRegressionTest() {
  flatbuffers::Parser parser;
  const char schema[] =
      "table Child { value:uint (id:0); label:string (id:1); }"
      " table Root { value:uint (id:0); label:string (id:1); "
      "payload:[ubyte] (flexbuffer, id:2); nums:[uint] (id:3); "
      "labels:[string] (id:4); child:Child (id:5); "
      "children:[Child] (id:6); } root_type Root;";
  TEST_ASSERT(parser.Parse(schema));
  parser.opts.json_nested_flexbuffers = true;

  // Regression input found by ASan fuzzing: a malformed vector child table
  // points at truncated table metadata. Sized JSON conversion must reject it
  // before the legacy Table pointer readers inspect its fields.
  const uint8_t malformed[] = {
      0x18, 0x00, 0x00, 0x00, 0x00, 0xfe, 0x11, 0x00, 0x20, 0x01, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x00, 0x04, 0x00,
      0x12, 0x00, 0x00, 0x00, 0x5c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  std::string json;
  TEST_ASSERT(GenText(parser, malformed, sizeof(malformed), &json) != nullptr);
}

void BoundedJsonScalarVectorTest() {
  flatbuffers::Parser parser;
  const char schema[] =
      "table Root { count:uint = 7 (id:0); values:[uint] (id:1); } "
      "root_type Root;";
  TEST_ASSERT(parser.Parse(schema));

  const uint32_t values[] = {1, 2, 3};
  flatbuffers::FlatBufferBuilder builder;
  const auto vector = builder.CreateVector(values, 3);
  const auto start = builder.StartTable();
  builder.AddOffset(flatbuffers::FieldIndexToOffset(1), vector);
  const auto root = builder.EndTable(start);
  builder.Finish(flatbuffers::Offset<void>(root));

  std::string bounded_json;
  TEST_NULL(GenText(parser, builder.GetBufferPointer(), builder.GetSize(),
                    &bounded_json));
  std::string legacy_json;
  TEST_NULL(GenText(parser, builder.GetBufferPointer(), &legacy_json));
  TEST_EQ(bounded_json, legacy_json);

  parser.opts.output_default_scalars_in_json = true;
  bounded_json.clear();
  legacy_json.clear();
  TEST_NULL(GenText(parser, builder.GetBufferPointer(), builder.GetSize(),
                    &bounded_json));
  TEST_NULL(GenText(parser, builder.GetBufferPointer(), &legacy_json));
  TEST_EQ(bounded_json, legacy_json);

  std::string truncated_json;
  TEST_ASSERT(GenText(parser, builder.GetBufferPointer(), builder.GetSize() - 1,
                      &truncated_json) != nullptr);
}

void BoundedJsonStringVectorTest() {
  flatbuffers::Parser parser;
  const char schema[] =
      "table Root { values:[string] (id:0); } root_type Root;";
  TEST_ASSERT(parser.Parse(schema));

  flatbuffers::FlatBufferBuilder builder;
  const flatbuffers::Offset<flatbuffers::String> values[] = {
      builder.CreateString("first"), builder.CreateString("quote: \\\""),
      builder.CreateString("")};
  const auto vector = builder.CreateVector(values, 3);
  const auto start = builder.StartTable();
  builder.AddOffset(flatbuffers::FieldIndexToOffset(0), vector);
  const auto root = builder.EndTable(start);
  builder.Finish(flatbuffers::Offset<void>(root));

  std::string bounded_json;
  TEST_NULL(GenText(parser, builder.GetBufferPointer(), builder.GetSize(),
                    &bounded_json));
  std::string legacy_json;
  TEST_NULL(GenText(parser, builder.GetBufferPointer(), &legacy_json));
  TEST_EQ(bounded_json, legacy_json);

  std::string truncated_json;
  TEST_ASSERT(GenText(parser, builder.GetBufferPointer(), builder.GetSize() - 8,
                      &truncated_json) != nullptr);
}

void BoundedJsonTableVectorTest() {
  flatbuffers::Parser parser;
  const char schema[] =
      "table Child { name:string; values:[uint]; next:Child; } "
      "table Root { children:[Child]; } root_type Root;";
  TEST_ASSERT(parser.Parse(schema));

  flatbuffers::FlatBufferBuilder builder;
  const auto leaf_name = builder.CreateString("leaf");
  const auto leaf_start = builder.StartTable();
  builder.AddOffset(flatbuffers::FieldIndexToOffset(0), leaf_name);
  const flatbuffers::Offset<flatbuffers::Table> leaf_child(
      builder.EndTable(leaf_start));
  const uint32_t numbers[] = {4, 5};
  const auto child_values = builder.CreateVector(numbers, 2);
  const auto first_name = builder.CreateString("first");
  const auto first_start = builder.StartTable();
  builder.AddOffset(flatbuffers::FieldIndexToOffset(0), first_name);
  builder.AddOffset(flatbuffers::FieldIndexToOffset(1), child_values);
  builder.AddOffset(flatbuffers::FieldIndexToOffset(2), leaf_child);
  const flatbuffers::Offset<flatbuffers::Table> first_child(
      builder.EndTable(first_start));
  const auto second_name = builder.CreateString("second");
  const auto second_start = builder.StartTable();
  builder.AddOffset(flatbuffers::FieldIndexToOffset(0), second_name);
  const flatbuffers::Offset<flatbuffers::Table> second_child(
      builder.EndTable(second_start));
  const flatbuffers::Offset<flatbuffers::Table> children[] = {first_child,
                                                              second_child};
  const auto child_vector = builder.CreateVector(children, 2);
  const auto start = builder.StartTable();
  builder.AddOffset(flatbuffers::FieldIndexToOffset(0), child_vector);
  const auto root = builder.EndTable(start);
  builder.Finish(flatbuffers::Offset<void>(root));

  std::string bounded_json;
  TEST_NULL(GenText(parser, builder.GetBufferPointer(), builder.GetSize(),
                    &bounded_json));
  std::string legacy_json;
  TEST_NULL(GenText(parser, builder.GetBufferPointer(), &legacy_json));
  TEST_EQ(bounded_json, legacy_json);

  std::string truncated_json;
  TEST_ASSERT(GenText(parser, builder.GetBufferPointer(), builder.GetSize() - 8,
                      &truncated_json) != nullptr);
}

void BoundedJsonUnionVectorTest() {
  flatbuffers::Parser parser;
  const char schema[] =
      "table Leaf { name:string; } union Item { Leaf } "
      "table Root { items:[Item]; } root_type Root;";
  TEST_ASSERT(parser.Parse(schema));
  const auto* root_def = parser.structs_.Lookup("Root");
  TEST_ASSERT(root_def != nullptr);
  const auto* items_field = root_def->fields.Lookup("items");
  TEST_ASSERT(items_field != nullptr);
  TEST_ASSERT(items_field->sibling_union_field != nullptr);

  flatbuffers::FlatBufferBuilder builder;
  const auto leaf_name = builder.CreateString("table member");
  const auto leaf_start = builder.StartTable();
  builder.AddOffset(flatbuffers::FieldIndexToOffset(0), leaf_name);
  const flatbuffers::Offset<flatbuffers::Table> leaf(
      builder.EndTable(leaf_start));
  const uint8_t tags[] = {1};
  const auto type_vector = builder.CreateVector(tags, 1);
  const flatbuffers::Offset<void> values[] = {
      flatbuffers::Offset<void>(leaf.o)};
  const auto value_vector = builder.CreateVector(values, 1);
  const auto start = builder.StartTable();
  builder.AddOffset(items_field->sibling_union_field->value.offset,
                    type_vector);
  builder.AddOffset(items_field->value.offset, value_vector);
  const auto root = builder.EndTable(start);
  builder.Finish(flatbuffers::Offset<void>(root));

  std::string bounded_json;
  TEST_NULL(GenText(parser, builder.GetBufferPointer(), builder.GetSize(),
                    &bounded_json));
  std::string legacy_json;
  TEST_NULL(GenText(parser, builder.GetBufferPointer(), &legacy_json));
  TEST_EQ(bounded_json, legacy_json);

  std::string truncated_json;
  TEST_ASSERT(GenText(parser, builder.GetBufferPointer(), builder.GetSize() - 8,
                      &truncated_json) != nullptr);
}

void BoundedJsonFixedStructVectorTest() {
  flatbuffers::Parser parser;
  const char schema[] =
      "struct Point { x:int; y:int; } "
      "table Root { point:Point; points:[Point]; } root_type Root;";
  TEST_ASSERT(parser.Parse(schema));
  const char json[] = "{ point:{x:3,y:4}, points:[{x:1,y:2},{x:5,y:6}] }";
  TEST_ASSERT(parser.Parse(json));

  std::string bounded_json;
  TEST_NULL(GenText(parser, parser.builder_.GetBufferPointer(),
                    parser.builder_.GetSize(), &bounded_json));
  std::string legacy_json;
  TEST_NULL(GenText(parser, parser.builder_.GetBufferPointer(), &legacy_json));
  TEST_EQ(bounded_json, legacy_json);

  std::string truncated_json;
  TEST_ASSERT(GenText(parser, parser.builder_.GetBufferPointer(),
                      parser.builder_.GetSize() - 4,
                      &truncated_json) != nullptr);
}

void BoundedJsonFixedStructArrayTest() {
  flatbuffers::Parser parser;
  const char schema[] =
      "struct Point { coords:[int:2]; } "
      "table Root { point:Point; points:[Point]; } root_type Root;";
  TEST_ASSERT(parser.Parse(schema));
  const char json[] =
      "{ point:{coords:[3,4]}, points:[{coords:[1,2]},{coords:[5,6]}] }";
  TEST_ASSERT(parser.Parse(json));

  std::string bounded_json;
  TEST_NULL(GenText(parser, parser.builder_.GetBufferPointer(),
                    parser.builder_.GetSize(), &bounded_json));
  std::string legacy_json;
  TEST_NULL(GenText(parser, parser.builder_.GetBufferPointer(), &legacy_json));
  TEST_EQ(bounded_json, legacy_json);

  std::string truncated_json;
  TEST_ASSERT(GenText(parser, parser.builder_.GetBufferPointer(),
                      parser.builder_.GetSize() - 4,
                      &truncated_json) != nullptr);
}

void BoundedJsonNestedFixedStructTest() {
  flatbuffers::Parser parser;
  const char schema[] =
      "struct Inner { x:int; values:[short:2]; } "
      "struct Outer { prefix:ubyte; inner:Inner; tail:long; } "
      "table Root { item:Outer; items:[Outer]; } root_type Root;";
  TEST_ASSERT(parser.Parse(schema));
  const char json[] =
      "{item:{prefix:7,inner:{x:9,values:[2,3]},tail:11}, "
      "items:[{prefix:1,inner:{x:4,values:[5,6]},tail:8}]}";
  TEST_ASSERT(parser.Parse(json));

  std::string bounded_json;
  TEST_NULL(GenText(parser, parser.builder_.GetBufferPointer(),
                    parser.builder_.GetSize(), &bounded_json));
  std::string legacy_json;
  TEST_NULL(GenText(parser, parser.builder_.GetBufferPointer(), &legacy_json));
  TEST_EQ(bounded_json, legacy_json);

  std::string truncated_json;
  TEST_ASSERT(GenText(parser, parser.builder_.GetBufferPointer(),
                      parser.builder_.GetSize() - 4,
                      &truncated_json) != nullptr);
}

void BoundedJsonFixedStructArrayOfStructsTest() {
  flatbuffers::Parser parser;
  const char schema[] =
      "struct Pair { x:int; y:int; } "
      "struct Block { id:ubyte; points:[Pair:2]; } "
      "table Root { block:Block; blocks:[Block]; } root_type Root;";
  TEST_ASSERT(parser.Parse(schema));
  const char json[] =
      "{block:{id:3,points:[{x:1,y:2},{x:3,y:4}]}, "
      "blocks:[{id:5,points:[{x:6,y:7},{x:8,y:9}]}]}";
  TEST_ASSERT(parser.Parse(json));

  std::string bounded_json;
  TEST_NULL(GenText(parser, parser.builder_.GetBufferPointer(),
                    parser.builder_.GetSize(), &bounded_json));
  std::string legacy_json;
  TEST_NULL(GenText(parser, parser.builder_.GetBufferPointer(), &legacy_json));
  TEST_EQ(bounded_json, legacy_json);

  parser.opts.protobuf_ascii_alike = true;
  std::string bounded_ascii_json;
  TEST_NULL(GenText(parser, parser.builder_.GetBufferPointer(),
                    parser.builder_.GetSize(), &bounded_ascii_json));
  std::string legacy_ascii_json;
  TEST_NULL(
      GenText(parser, parser.builder_.GetBufferPointer(), &legacy_ascii_json));
  TEST_EQ(bounded_ascii_json, legacy_ascii_json);
  parser.opts.protobuf_ascii_alike = false;

  for (size_t available = 0; available <= parser.builder_.GetSize();
       ++available) {
    std::string prefix_json;
    const char* error = GenText(parser, parser.builder_.GetBufferPointer(),
                                available, &prefix_json);
    if (!error) TEST_EQ(prefix_json, legacy_json);
  }

  std::string truncated_json;
  TEST_ASSERT(GenText(parser, parser.builder_.GetBufferPointer(),
                      parser.builder_.GetSize() - 4,
                      &truncated_json) != nullptr);
}

void BoundedGenTextFromTableTest() {
  flatbuffers::Parser parser;
  const char schema[] =
      "struct Point { coords:[int:2]; } "
      "table Root { point:Point; value:int; } root_type Root;";
  TEST_ASSERT(parser.Parse(schema));
  TEST_ASSERT(parser.Parse("{point:{coords:[4,5]},value:6}"));
  const uint8_t* buffer = parser.builder_.GetBufferPointer();
  const auto* root = flatbuffers::GetRoot<flatbuffers::Table>(buffer);

  std::string bounded_json;
  TEST_NULL(GenTextFromTable(parser, buffer, parser.builder_.GetSize(), root,
                             "Root", &bounded_json));
  std::string legacy_json;
  TEST_NULL(GenTextFromTable(parser, root, "Root", &legacy_json));
  TEST_EQ(bounded_json, legacy_json);

  std::string truncated_json;
  TEST_ASSERT(GenTextFromTable(parser, buffer, parser.builder_.GetSize() - 4,
                               root, "Root", &truncated_json) != nullptr);
  uint8_t foreign_table[sizeof(flatbuffers::soffset_t)] = {};
  TEST_ASSERT(GenTextFromTable(parser, buffer, parser.builder_.GetSize(),
                               foreign_table, "Root",
                               &truncated_json) != nullptr);
}

void JsonNestedFlexbuffersTest(const std::string& tests_data_path) {
  std::string schemafile;
  TEST_EQ(flatbuffers::LoadFile((tests_data_path + "monster_test.fbs").c_str(),
                                false, &schemafile),
          true);
  flatbuffers::Parser parser;
  auto include_test_path =
      flatbuffers::ConCatPathFileName(tests_data_path, "include_test");
  const char* include_directories[] = {tests_data_path.c_str(),
                                       include_test_path.c_str(), nullptr};
  TEST_EQ(parser.Parse(schemafile.c_str(), include_directories), true);
  parser.opts.json_nested_flexbuffers = true;

  flexbuffers::Builder flex_builder;
  const size_t map_start = flex_builder.StartMap();
  flex_builder.Int("answer", 42);
  flex_builder.EndMap(map_start);
  flex_builder.Finish();

  flatbuffers::FlatBufferBuilder builder;
  const auto flex_vector = builder.CreateVector(flex_builder.GetBuffer());
  const auto monster_name = builder.CreateString("nested flexbuffer");
  MonsterBuilder monster(builder);
  monster.add_name(monster_name);
  monster.add_flex(flex_vector);
  FinishMonsterBuffer(builder, monster.Finish());

  std::string json;
  TEST_NULL(
      GenText(parser, builder.GetBufferPointer(), builder.GetSize(), &json));
  std::string legacy_json;
  TEST_NULL(GenText(parser, builder.GetBufferPointer(), &legacy_json));
  TEST_EQ(json, legacy_json);
  std::vector<uint8_t> size_prefixed(sizeof(flatbuffers::uoffset_t) +
                                     builder.GetSize());
  flatbuffers::WriteScalar<flatbuffers::uoffset_t>(
      size_prefixed.data(),
      static_cast<flatbuffers::uoffset_t>(builder.GetSize()));
  std::memcpy(size_prefixed.data() + sizeof(flatbuffers::uoffset_t),
              builder.GetBufferPointer(), builder.GetSize());
  parser.opts.size_prefixed = true;
  std::string size_prefixed_json;
  TEST_NULL(GenText(parser, size_prefixed.data(), size_prefixed.size(),
                    &size_prefixed_json));
  parser.opts.size_prefixed = false;
  TEST_EQ(size_prefixed_json, json);
  TEST_ASSERT(GenText(parser, size_prefixed.data(),
                      sizeof(flatbuffers::uoffset_t) - 1,
                      &size_prefixed_json) != nullptr);
  std::string expected_nested;
  flexbuffers::GetRoot(flex_builder.GetBuffer().data(),
                       flex_builder.GetBuffer().size())
      .ToString(true, parser.opts.strict_json, expected_nested);
  TEST_ASSERT(json.find("flex: " + expected_nested) != std::string::npos);

  builder.Clear();
  const std::vector<uint8_t> malformed_flex{0};
  const auto malformed_flex_vector = builder.CreateVector(malformed_flex);
  const auto malformed_name = builder.CreateString("malformed flexbuffer");
  MonsterBuilder malformed_monster(builder);
  malformed_monster.add_name(malformed_name);
  malformed_monster.add_flex(malformed_flex_vector);
  FinishMonsterBuffer(builder, malformed_monster.Finish());
  std::string malformed_json;
  const char* error =
      GenText(parser, builder.GetBufferPointer(), &malformed_json);
  TEST_ASSERT(error != nullptr);
  if (error) {
    TEST_EQ(std::string(error), std::string("invalid nested FlexBuffer"));
  }
  std::string bounded_malformed_json;
  const char* bounded_error =
      GenText(parser, builder.GetBufferPointer(), builder.GetSize(),
              &bounded_malformed_json);
  TEST_ASSERT(bounded_error != nullptr);
  if (bounded_error) {
    TEST_EQ(std::string(bounded_error),
            std::string("invalid nested FlexBuffer"));
  }

  std::vector<uint8_t> invalid_root(
      builder.GetBufferPointer(),
      builder.GetBufferPointer() + builder.GetSize());
  flatbuffers::WriteScalar<flatbuffers::uoffset_t>(
      invalid_root.data(),
      (std::numeric_limits<flatbuffers::uoffset_t>::max)());
  std::string invalid_root_json;
  const char* root_error = GenText(parser, invalid_root.data(),
                                   invalid_root.size(), &invalid_root_json);
  TEST_ASSERT(root_error != nullptr);
  if (root_error) {
    TEST_EQ(std::string(root_error), std::string("invalid FlatBuffer root"));
  }
}

void JsonNestedFlatbuffersTest(const std::string& tests_data_path) {
  std::string schemafile;
  TEST_EQ(flatbuffers::LoadFile((tests_data_path + "monster_test.fbs").c_str(),
                                false, &schemafile),
          true);
  flatbuffers::Parser parser;
  auto include_test_path =
      flatbuffers::ConCatPathFileName(tests_data_path, "include_test");
  const char* include_directories[] = {tests_data_path.c_str(),
                                       include_test_path.c_str(), nullptr};
  TEST_EQ(parser.Parse(schemafile.c_str(), include_directories), true);
  parser.opts.json_nested_flatbuffers = true;

  flatbuffers::FlatBufferBuilder nested_builder;
  auto nested_name = nested_builder.CreateString("nested");
  MonsterBuilder nested_monster(nested_builder);
  nested_monster.add_name(nested_name);
  FinishMonsterBuffer(nested_builder, nested_monster.Finish());

  flatbuffers::FlatBufferBuilder builder;
  const auto nested_buffer = builder.CreateVector(
      nested_builder.GetBufferPointer(), nested_builder.GetSize());
  const auto monster_name = builder.CreateString("nested flatbuffer");
  MonsterBuilder monster(builder);
  monster.add_name(monster_name);
  monster.add_testnestedflatbuffer(nested_buffer);
  FinishMonsterBuffer(builder, monster.Finish());
  std::string json;
  TEST_NULL(
      GenText(parser, builder.GetBufferPointer(), builder.GetSize(), &json));
  std::string legacy_json;
  TEST_NULL(GenText(parser, builder.GetBufferPointer(), &legacy_json));
  TEST_EQ(json, legacy_json);
  std::string expected_nested;
  TEST_NULL(
      GenText(parser, nested_builder.GetBufferPointer(), &expected_nested));
  TEST_ASSERT(expected_nested.find("\"nested\"") != std::string::npos);
  TEST_ASSERT(json.find("testnestedflatbuffer:") != std::string::npos);
  TEST_ASSERT(json.find("\"nested\"") != std::string::npos);

  builder.Clear();
  const std::vector<uint8_t> malformed_nested{0};
  const auto malformed_nested_buffer = builder.CreateVector(malformed_nested);
  const auto malformed_name = builder.CreateString("malformed flatbuffer");
  MonsterBuilder malformed_monster(builder);
  malformed_monster.add_name(malformed_name);
  malformed_monster.add_testnestedflatbuffer(malformed_nested_buffer);
  FinishMonsterBuffer(builder, malformed_monster.Finish());
  std::string malformed_json;
  const char* error =
      GenText(parser, builder.GetBufferPointer(), &malformed_json);
  TEST_ASSERT(error != nullptr);
  if (error) {
    TEST_EQ(std::string(error), std::string("invalid nested FlatBuffer"));
  }
  std::string bounded_malformed_json;
  const char* bounded_error =
      GenText(parser, builder.GetBufferPointer(), builder.GetSize(),
              &bounded_malformed_json);
  TEST_ASSERT(bounded_error != nullptr);
  if (bounded_error) {
    TEST_EQ(std::string(bounded_error),
            std::string("invalid nested FlatBuffer"));
  }
}

void JsonEnumsTest(const std::string& tests_data_path) {
  // load FlatBuffer schema (.fbs) from disk
  std::string schemafile;
  TEST_EQ(flatbuffers::LoadFile((tests_data_path + "monster_test.fbs").c_str(),
                                false, &schemafile),
          true);
  // parse schema first, so we can use it to parse the data after
  flatbuffers::Parser parser;
  auto include_test_path =
      flatbuffers::ConCatPathFileName(tests_data_path, "include_test");
  const char* include_directories[] = {tests_data_path.c_str(),
                                       include_test_path.c_str(), nullptr};
  parser.opts.output_enum_identifiers = true;
  TEST_EQ(parser.Parse(schemafile.c_str(), include_directories), true);
  flatbuffers::FlatBufferBuilder builder;
  auto name = builder.CreateString("bitflag_enum");
  MonsterBuilder color_monster(builder);
  color_monster.add_name(name);
  color_monster.add_color(Color(Color_Blue | Color_Red));
  FinishMonsterBuffer(builder, color_monster.Finish());
  std::string jsongen;
  auto result = GenText(parser, builder.GetBufferPointer(), &jsongen);
  TEST_NULL(result);
  TEST_EQ(std::string::npos != jsongen.find("color: \"Red Blue\""), true);
  // Test forward compatibility with 'output_enum_identifiers = true'.
  // Current Color doesn't have '(1u << 2)' field, let's add it.
  builder.Clear();
  std::string future_json;
  auto future_name = builder.CreateString("future bitflag_enum");
  MonsterBuilder future_color(builder);
  future_color.add_name(future_name);
  future_color.add_color(
      static_cast<Color>((1u << 2) | Color_Blue | Color_Red));
  FinishMonsterBuffer(builder, future_color.Finish());
  result = GenText(parser, builder.GetBufferPointer(), &future_json);
  TEST_NULL(result);
  TEST_EQ(std::string::npos != future_json.find("color: 13"), true);
}

void JsonOptionalTest(const std::string& tests_data_path,
                      bool default_scalars) {
  // load FlatBuffer schema (.fbs) and JSON from disk
  std::string schemafile;
  std::string jsonfile;
  TEST_EQ(
      flatbuffers::LoadFile((tests_data_path + "optional_scalars.fbs").c_str(),
                            false, &schemafile),
      true);
  TEST_EQ(flatbuffers::LoadFile((tests_data_path + "optional_scalars" +
                                 (default_scalars ? "_defaults" : "") + ".json")
                                    .c_str(),
                                false, &jsonfile),
          true);

  auto include_test_path =
      flatbuffers::ConCatPathFileName(tests_data_path, "include_test");
  const char* include_directories[] = {tests_data_path.c_str(),
                                       include_test_path.c_str(), nullptr};

  // parse schema first, so we can use it to parse the data after
  flatbuffers::Parser parser;
  parser.opts.output_default_scalars_in_json = default_scalars;
  TEST_EQ(parser.Parse(schemafile.c_str(), include_directories), true);
  TEST_EQ(parser.ParseJson(jsonfile.c_str()), true);

  // here, parser.builder_ contains a binary buffer that is the parsed data.

  // First, verify it, just in case:
  flatbuffers::Verifier verifier(parser.builder_.GetBufferPointer(),
                                 parser.builder_.GetSize());
  TEST_EQ(optional_scalars::VerifyScalarStuffBuffer(verifier), true);

  // to ensure it is correct, we now generate text back from the binary,
  // and compare the two:
  std::string jsongen;
  auto result = GenText(parser, parser.builder_.GetBufferPointer(), &jsongen);
  TEST_NULL(result);
  TEST_EQ_STR(jsongen.c_str(), jsonfile.c_str());
}

void ParseIncorrectMonsterJsonTest(const std::string& tests_data_path) {
  std::string schemafile;
  TEST_EQ(flatbuffers::LoadFile((tests_data_path + "monster_test.bfbs").c_str(),
                                true, &schemafile),
          true);
  flatbuffers::Parser parser;
  flatbuffers::Verifier verifier(
      reinterpret_cast<const uint8_t*>(schemafile.c_str()), schemafile.size());
  TEST_EQ(reflection::VerifySchemaBuffer(verifier), true);
  TEST_EQ(
      parser.Deserialize(reinterpret_cast<const uint8_t*>(schemafile.c_str()),
                         schemafile.size()),
      true);
  TEST_EQ(parser.ParseJson("{name:\"monster\"}"), true);
  TEST_EQ(parser.ParseJson(""), false);
  TEST_EQ(parser.ParseJson("{name: 1}"), false);
  TEST_EQ(parser.ParseJson("{name:+1}"), false);
  TEST_EQ(parser.ParseJson("{name:-1}"), false);
  TEST_EQ(parser.ParseJson("{name:-f}"), false);
  TEST_EQ(parser.ParseJson("{name:+f}"), false);
}

void JsonUnsortedArrayTest() {
  flatbuffers::Parser parser;
  TEST_EQ(parser.Deserialize(MyGame::Example::MonsterBinarySchema::data(),
                             MyGame::Example::MonsterBinarySchema::size()),
          true);
  auto jsonStr = R"(
  {
    "name": "lookupTest",
    "testarrayoftables": [
      { "name": "aaa" },
      { "name": "ccc" },
      { "name": "bbb" }
    ]
  }
  )";
  TEST_EQ(parser.ParseJson(jsonStr), true);
  auto monster = flatbuffers::GetRoot<MyGame::Example::Monster>(
      parser.builder_.GetBufferPointer());

  TEST_NOTNULL(monster->testarrayoftables()->LookupByKey("aaa"));
  TEST_NOTNULL(monster->testarrayoftables()->LookupByKey("bbb"));
  TEST_NOTNULL(monster->testarrayoftables()->LookupByKey("ccc"));
}

void JsonUnionStructTest() {
  // schema to parse data
  auto schema = R"(
struct MyStruct { field: int; }
union UnionWithStruct { MyStruct }
table JsonUnionStructTest { union_with_struct: UnionWithStruct; }
root_type JsonUnionStructTest;
)";
  // source text to parse and expected result of generation text back
  auto json_source = R"({
  union_with_struct_type: "MyStruct",
  union_with_struct: {
    field: 12345
  }
}
)";

  flatbuffers::Parser parser;
  // set output language to JSON, so we assure that is supported
  parser.opts.lang_to_generate = IDLOptions::kJson;
  // parse schema first, so we assure that output language is supported
  // and can use it to parse the data after
  TEST_EQ(true, parser.Parse(schema));
  TEST_EQ(true, parser.ParseJson(json_source));

  // now generate text back from the binary, and compare the two:
  std::string json_generated;
  auto generate_result =
      GenText(parser, parser.builder_.GetBufferPointer(), &json_generated);
  TEST_NULL(generate_result);
  TEST_EQ_STR(json_source, json_generated.c_str());

  std::string bounded_json;
  const char* bounded_error =
      GenText(parser, parser.builder_.GetBufferPointer(),
              parser.builder_.GetSize(), &bounded_json);
  TEST_NULL(bounded_error);
  TEST_EQ(bounded_json, json_generated);
}

}  // namespace tests
}  // namespace flatbuffers
