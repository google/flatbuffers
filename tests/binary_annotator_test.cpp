#include "binary_annotator.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>

#include "binary_annotator_buffer.h"
#include "binary_annotator_test.h"
#include "monster_test_bfbs_generated.h"
#include "monster_test_generated.h"
#include "test_assert.h"

namespace flatbuffers {
namespace tests {
namespace {

static bool SameAnnotations(const std::map<uint64_t, BinarySection>& lhs,
                            const std::map<uint64_t, BinarySection>& rhs) {
  if (lhs.size() != rhs.size()) return false;
  auto left = lhs.begin();
  auto right = rhs.begin();
  for (; left != lhs.end(); ++left, ++right) {
    if (left->first != right->first ||
        left->second.name != right->second.name ||
        left->second.type != right->second.type ||
        left->second.regions.size() != right->second.regions.size()) {
      return false;
    }
    for (size_t i = 0; i < left->second.regions.size(); ++i) {
      const auto& a = left->second.regions[i];
      const auto& b = right->second.regions[i];
      if (a.offset != b.offset || a.length != b.length || a.type != b.type ||
          a.array_length != b.array_length ||
          a.points_to_offset != b.points_to_offset ||
          a.comment.status != b.comment.status ||
          a.comment.status_message != b.comment.status_message ||
          a.comment.type != b.comment.type ||
          a.comment.name != b.comment.name ||
          a.comment.default_value != b.comment.default_value ||
          a.comment.index != b.comment.index) {
        return false;
      }
    }
  }
  return true;
}

}  // namespace

void BinaryAnnotatorRejectsUnverifiedSchemaTest() {
  {
    const uint8_t prefix32[] = {4, 0, 0, 0};
    BinarySizePrefix prefix = {0};
    TEST_ASSERT(ReadBinarySizePrefix(
        bounded::BufferView(prefix32, sizeof(prefix32)), 0, prefix));
    TEST_EQ(prefix.width, sizeof(uoffset_t));

    const uint8_t prefix64[] = {8, 0, 0, 0, 0, 0, 0, 0};
    TEST_ASSERT(ReadBinarySizePrefix(
        bounded::BufferView(prefix64, sizeof(prefix64)), 0, prefix));
    TEST_EQ(prefix.width, sizeof(uoffset64_t));

    const uint8_t invalid_prefix[] = {5, 0, 0, 0};
    TEST_ASSERT(!ReadBinarySizePrefix(
        bounded::BufferView(invalid_prefix, sizeof(invalid_prefix)), 0,
        prefix));
    TEST_EQ(prefix.width, 0U);
  }

  const uint8_t binary[] = {0, 0, 0, 0};
  const uint8_t truncated_schema[] = {0};

  // A size-prefixed binary can be too short for the 64-bit prefix probe. The
  // missing optional result must not be treated as a zero-length prefix; the
  // 32-bit fallback remains bounded and the truncated root is rejected.
  BinaryAnnotator truncated_size_prefix(
      MyGame::Example::MonsterBinarySchema::data(),
      MyGame::Example::MonsterBinarySchema::size(), binary, sizeof(binary),
      true);
  TEST_ASSERT(truncated_size_prefix.Annotate().empty());

  BinaryAnnotator truncated(truncated_schema, sizeof(truncated_schema), binary,
                            sizeof(binary), false);
  TEST_ASSERT(truncated.Annotate().empty());

  BinaryAnnotator missing(nullptr, 0, binary, sizeof(binary), false);
  TEST_ASSERT(missing.Annotate().empty());

  // A nonzero declared extent does not make a null binary pointer readable.
  BinaryAnnotator null_binary(MyGame::Example::MonsterBinarySchema::data(),
                              MyGame::Example::MonsterBinarySchema::size(),
                              nullptr, sizeof(binary), false);
  TEST_ASSERT(null_binary.Annotate().empty());

  BinaryAnnotator short_binary(MyGame::Example::MonsterBinarySchema::data(),
                               MyGame::Example::MonsterBinarySchema::size(),
                               binary, 1, false);
  TEST_ASSERT(short_binary.Annotate().empty());

  FlatBufferBuilder builder;
  const auto name = builder.CreateString("bounded annotator");
  const auto root =
      MyGame::Example::CreateMonster(builder, nullptr, 150, 100, name);
  MyGame::Example::FinishMonsterBuffer(builder, root);
  BinaryAnnotator valid(MyGame::Example::MonsterBinarySchema::data(),
                        MyGame::Example::MonsterBinarySchema::size(),
                        builder.GetBufferPointer(), builder.GetSize(), false);
  const auto bounded_annotations = valid.Annotate();
  TEST_ASSERT(!bounded_annotations.empty());

  // Bounded object-name lookup agrees with the generated binary search for
  // every sorted key and returns a clean miss for an absent name.
  BfbsView verified_schema;
  TEST_ASSERT(BfbsView::Create(MyGame::Example::MonsterBinarySchema::data(),
                               MyGame::Example::MonsterBinarySchema::size(),
                               verified_schema));
  const reflection::Schema* generated_schema =
      reflection::GetSchema(MyGame::Example::MonsterBinarySchema::data());
  for (uoffset_t i = 0; i < generated_schema->objects()->size(); ++i) {
    const reflection::Object* expected = generated_schema->objects()->Get(i);
    const std::string object_name = expected->name()->str();
    const reflection::Object* actual = nullptr;
    TEST_ASSERT(verified_schema.FindObjectByName(object_name, actual));
    TEST_EQ(actual, expected);
  }
  const reflection::Object* absent_object = nullptr;
  TEST_ASSERT(verified_schema.FindObjectByName("NotInSchema", absent_object));
  TEST_ASSERT(absent_object == nullptr);

  // An explicitly selected root in the extent-aware path is resolved through
  // the verified BFBS object vector rather than generated pointer lookup.
  BinaryAnnotator named_root(
      MyGame::Example::MonsterBinarySchema::data(),
      MyGame::Example::MonsterBinarySchema::size(), "MyGame.Example.Monster",
      builder.GetBufferPointer(), builder.GetSize(), false);
  TEST_ASSERT(SameAnnotations(named_root.Annotate(), bounded_annotations));

  BinaryAnnotator missing_named_root(
      MyGame::Example::MonsterBinarySchema::data(),
      MyGame::Example::MonsterBinarySchema::size(), "Missing.Root",
      builder.GetBufferPointer(), builder.GetSize(), false);
  TEST_ASSERT(missing_named_root.Annotate().empty());
  bool root_offset_name_preserved = false;
  for (const auto& section : bounded_annotations) {
    for (const auto& region : section.second.regions) {
      if (region.comment.type == BinaryRegionCommentType::RootTableOffset &&
          region.comment.name == "MyGame.Example.Monster") {
        root_offset_name_preserved = true;
      }
    }
  }
  TEST_ASSERT(root_offset_name_preserved);

  // Structurally valid BFBS may still contain an invalid semantic type
  // index. The extent-aware annotator must reject it before any generated
  // index lookup can leave the verified schema vectors.
  std::vector<uint8_t> invalid_type_index(
      MyGame::Example::MonsterBinarySchema::data(),
      MyGame::Example::MonsterBinarySchema::data() +
          MyGame::Example::MonsterBinarySchema::size());
  const reflection::Schema* invalid_schema =
      reflection::GetSchema(invalid_type_index.data());
  uint8_t* type_index_address = nullptr;
  for (uoffset_t i = 0;
       i < invalid_schema->objects()->size() && !type_index_address; ++i) {
    const auto* fields = invalid_schema->objects()->Get(i)->fields();
    for (uoffset_t j = 0; j < fields->size() && !type_index_address; ++j) {
      const auto* type = fields->Get(j)->type();
      type_index_address = const_cast<uint8_t*>(
          reinterpret_cast<const Table*>(type)->GetAddressOf(
              reflection::Type::VT_INDEX));
    }
  }
  TEST_ASSERT(type_index_address != nullptr);
  if (type_index_address) {
    WriteScalar(type_index_address, (std::numeric_limits<int32_t>::max)());
    Verifier verifier(invalid_type_index.data(), invalid_type_index.size());
    TEST_ASSERT(reflection::VerifySchemaBuffer(verifier));
    BinaryAnnotator invalid_semantic_schema(
        invalid_type_index.data(), invalid_type_index.size(),
        builder.GetBufferPointer(), builder.GetSize(), false);
    TEST_ASSERT(invalid_semantic_schema.Annotate().empty());
  }

  // Union enum values carry a second family of object references. Ensure a
  // structurally valid schema cannot make BinaryAnnotator follow an invalid
  // union alternative index.
  std::vector<uint8_t> invalid_union_index(
      MyGame::Example::MonsterBinarySchema::data(),
      MyGame::Example::MonsterBinarySchema::data() +
          MyGame::Example::MonsterBinarySchema::size());
  const reflection::Schema* union_schema =
      reflection::GetSchema(invalid_union_index.data());
  uint8_t* union_index_address = nullptr;
  for (uoffset_t i = 0;
       i < union_schema->enums()->size() && !union_index_address; ++i) {
    const auto* values = union_schema->enums()->Get(i)->values();
    for (uoffset_t j = 0; j < values->size() && !union_index_address; ++j) {
      const auto* union_type = values->Get(j)->union_type();
      if (union_type && union_type->base_type() == reflection::BaseType::Obj) {
        union_index_address = const_cast<uint8_t*>(
            reinterpret_cast<const Table*>(union_type)
                ->GetAddressOf(reflection::Type::VT_INDEX));
      }
    }
  }
  TEST_ASSERT(union_index_address != nullptr);
  if (union_index_address) {
    WriteScalar(union_index_address, (std::numeric_limits<int32_t>::max)());
    Verifier verifier(invalid_union_index.data(), invalid_union_index.size());
    TEST_ASSERT(reflection::VerifySchemaBuffer(verifier));
    BinaryAnnotator invalid_union_schema(
        invalid_union_index.data(), invalid_union_index.size(),
        builder.GetBufferPointer(), builder.GetSize(), false);
    TEST_ASSERT(invalid_union_schema.Annotate().empty());
  }

  // The bounded BFBS root path must preserve every annotation produced from
  // the equivalent already-resolved generated Schema pointer.
  BinaryAnnotator legacy_schema(
      reflection::GetSchema(MyGame::Example::MonsterBinarySchema::data()), "",
      builder.GetBufferPointer(), builder.GetSize(), false);
  const auto legacy_annotations = legacy_schema.Annotate();
  TEST_ASSERT(SameAnnotations(bounded_annotations, legacy_annotations));

  // A BFBS can be structurally valid while a struct size is semantically
  // invalid. The vector-of-struct path must reject a negative size before
  // using it to derive binary regions.
  std::vector<uint8_t> invalid_struct_size(
      MyGame::Example::MonsterBinarySchema::data(),
      MyGame::Example::MonsterBinarySchema::data() +
          MyGame::Example::MonsterBinarySchema::size());
  const reflection::Schema* size_schema =
      reflection::GetSchema(invalid_struct_size.data());
  const reflection::Object* monster_object =
      size_schema->objects()->LookupByKey("MyGame.Example.Monster");
  TEST_ASSERT(monster_object != nullptr);
  const reflection::Field* test4_field = nullptr;
  if (monster_object) {
    for (uoffset_t i = 0; i < monster_object->fields()->size(); ++i) {
      const reflection::Field* field = monster_object->fields()->Get(i);
      if (field->name()->str() == "test4") {
        test4_field = field;
        break;
      }
    }
  }
  TEST_ASSERT(test4_field != nullptr);
  uint8_t* struct_size_address = nullptr;
  if (test4_field) {
    const reflection::Object* test_object = size_schema->objects()->Get(
        static_cast<uoffset_t>(test4_field->type()->index()));
    struct_size_address = const_cast<uint8_t*>(
        reinterpret_cast<const Table*>(test_object)
            ->GetAddressOf(reflection::Object::VT_BYTESIZE));
  }
  TEST_ASSERT(struct_size_address != nullptr);

  FlatBufferBuilder struct_builder;
  const auto struct_name = struct_builder.CreateString("struct vector");
  std::vector<MyGame::Example::Test> struct_values;
  struct_values.emplace_back(1, 2);
  const auto struct_vector =
      struct_builder.CreateVectorOfStructs(struct_values);
  MyGame::Example::MonsterBuilder monster_builder(struct_builder);
  monster_builder.add_name(struct_name);
  monster_builder.add_test4(struct_vector);
  const auto struct_root = monster_builder.Finish();
  MyGame::Example::FinishMonsterBuffer(struct_builder, struct_root);

  BinaryAnnotator valid_struct_schema(
      MyGame::Example::MonsterBinarySchema::data(),
      MyGame::Example::MonsterBinarySchema::size(),
      struct_builder.GetBufferPointer(), struct_builder.GetSize(), false);
  const auto valid_struct_annotations = valid_struct_schema.Annotate();
  BinaryAnnotator legacy_struct_schema(
      reflection::GetSchema(MyGame::Example::MonsterBinarySchema::data()), "",
      struct_builder.GetBufferPointer(), struct_builder.GetSize(), false);
  TEST_ASSERT(SameAnnotations(valid_struct_annotations,
                              legacy_struct_schema.Annotate()));
  TEST_ASSERT(!valid_struct_annotations.empty());

  // Cover bounded Type metadata on scalar and table vectors, plus a union
  // reference into the verified Enum.values vector. The BFBS-backed route must
  // produce the same annotations as the legacy resolved Schema route.
  FlatBufferBuilder union_builder;
  const std::vector<uint8_t> inventory_values = {1, 2, 3};
  const auto inventory = union_builder.CreateVector(inventory_values);
  const auto union_strings = union_builder.CreateVector(
      std::vector<Offset<String>>{union_builder.CreateString("one"),
                                  union_builder.CreateString("two")});
  const auto union_table = MyGame::Example::CreateTestSimpleTableWithEnum(
      union_builder, MyGame::Example::Color_Red);
  const auto union_name = union_builder.CreateString("union annotator");
  MyGame::Example::MonsterBuilder union_monster_builder(union_builder);
  union_monster_builder.add_name(union_name);
  union_monster_builder.add_inventory(inventory);
  union_monster_builder.add_testarrayofstring(union_strings);
  union_monster_builder.add_test_type(
      MyGame::Example::Any_TestSimpleTableWithEnum);
  union_monster_builder.add_test(union_table.Union());
  const auto union_root = union_monster_builder.Finish();
  MyGame::Example::FinishMonsterBuffer(union_builder, union_root);

  BinaryAnnotator bounded_union_schema(
      MyGame::Example::MonsterBinarySchema::data(),
      MyGame::Example::MonsterBinarySchema::size(),
      union_builder.GetBufferPointer(), union_builder.GetSize(), false);
  BinaryAnnotator legacy_union_schema(
      reflection::GetSchema(MyGame::Example::MonsterBinarySchema::data()), "",
      union_builder.GetBufferPointer(), union_builder.GetSize(), false);
  const auto bounded_union_annotations = bounded_union_schema.Annotate();
  TEST_ASSERT(!bounded_union_annotations.empty());
  TEST_ASSERT(SameAnnotations(bounded_union_annotations,
                              legacy_union_schema.Annotate()));

  // An invalid serialized union tag must be rejected before indexing the
  // BFBS Enum.values vector.
  std::vector<uint8_t> invalid_union_tag(
      union_builder.GetBufferPointer(),
      union_builder.GetBufferPointer() + union_builder.GetSize());
  const auto* invalid_union_root =
      MyGame::Example::GetMonster(invalid_union_tag.data());
  uint8_t* union_tag_address = const_cast<uint8_t*>(
      reinterpret_cast<const Table*>(invalid_union_root)
          ->GetAddressOf(MyGame::Example::Monster::VT_TEST_TYPE));
  TEST_ASSERT(union_tag_address != nullptr);
  if (union_tag_address) {
    WriteScalar(union_tag_address, uint8_t{255});
    BinaryAnnotator invalid_union_value(
        MyGame::Example::MonsterBinarySchema::data(),
        MyGame::Example::MonsterBinarySchema::size(), invalid_union_tag.data(),
        invalid_union_tag.size(), false);
    const auto invalid_annotations = invalid_union_value.Annotate();
    bool found_invalid_union_tag = false;
    for (const auto& section : invalid_annotations) {
      for (const auto& region : section.second.regions) {
        if (region.comment.status ==
            BinaryRegionStatus::ERROR_INVALID_UNION_TYPE) {
          found_invalid_union_tag = true;
        }
      }
    }
    TEST_ASSERT(found_invalid_union_tag);
  }

  if (struct_size_address) {
    WriteScalar(struct_size_address, int32_t{-1});
    Verifier verifier(invalid_struct_size.data(), invalid_struct_size.size());
    TEST_ASSERT(reflection::VerifySchemaBuffer(verifier));

    BinaryAnnotator invalid_struct_schema(
        invalid_struct_size.data(), invalid_struct_size.size(),
        struct_builder.GetBufferPointer(), struct_builder.GetSize(), false);
    TEST_ASSERT(invalid_struct_schema.Annotate().empty());
  }
}

}  // namespace tests
}  // namespace flatbuffers
