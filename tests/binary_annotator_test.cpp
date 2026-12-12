#include "binary_annotator.h"

#include "binary_annotator_test.h"
#include "monster_test_bfbs_generated.h"
#include "monster_test_generated.h"
#include "test_assert.h"

namespace flatbuffers {
namespace tests {

void BinaryAnnotatorHandlesMissingUnionTypeTest() {
  std::vector<uint8_t> schema_bytes(
      MyGame::Example::MonsterBinarySchema::data(),
      MyGame::Example::MonsterBinarySchema::data() +
          MyGame::Example::MonsterBinarySchema::size());
  const reflection::Schema* schema = reflection::GetSchema(schema_bytes.data());
  const reflection::EnumVal* monster_value = nullptr;
  for (uoffset_t i = 0; i < schema->enums()->size() && !monster_value; ++i) {
    const reflection::Enum* enum_def = schema->enums()->Get(i);
    if (enum_def->name()->str() != "MyGame.Example.Any") continue;
    for (uoffset_t j = 0; j < enum_def->values()->size(); ++j) {
      const reflection::EnumVal* value = enum_def->values()->Get(j);
      if (value->name()->str() == "Monster") {
        monster_value = value;
        break;
      }
    }
  }
  TEST_ASSERT(monster_value != nullptr);
  if (!monster_value) return;

  // EnumVal.union_type is optional in BFBS. Remove its vtable entry while
  // keeping the schema structurally valid, as can happen in input BFBS.
  const auto* enum_val_table = reinterpret_cast<const Table*>(monster_value);
  auto* vtable = const_cast<uint8_t*>(enum_val_table->GetVTable());
  WriteScalar<voffset_t>(vtable + reflection::EnumVal::VT_UNION_TYPE, 0);
  Verifier schema_verifier(schema_bytes.data(), schema_bytes.size());
  TEST_ASSERT(reflection::VerifySchemaBuffer(schema_verifier));

  FlatBufferBuilder builder;
  const auto union_object = MyGame::Example::CreateMonster(
      builder, nullptr, 150, 100, builder.CreateString("union object"));
  const auto root = MyGame::Example::CreateMonster(
      builder, nullptr, 150, 100, builder.CreateString("root"), 0,
      MyGame::Example::Color_Blue, MyGame::Example::Any_Monster,
      union_object.Union());
  MyGame::Example::FinishMonsterBuffer(builder, root);

  BinaryAnnotator annotator(schema_bytes.data(), schema_bytes.size(),
                            builder.GetBufferPointer(), builder.GetSize(),
                            false);
  TEST_ASSERT(!annotator.Annotate().empty());
}

}  // namespace tests
}  // namespace flatbuffers
