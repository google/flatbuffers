#include <stddef.h>
#include <stdint.h>

#include "../monster_test_generated.h"
#include "flatbuffers/bounded_flexbuffers.h"
#include "flatbuffers/flexbuffers.h"

namespace {

// Keep the generated FlatBuffer wrapping overhead bounded and focus mutations
// on the nested FlexBuffer verifier rather than allocation behavior.
const size_t kMaxNestedFlexBufferSize = 4096;

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size == 0 || size > kMaxNestedFlexBufferSize) return 0;

  const bool legacy_accepts = flexbuffers::VerifyBuffer(data, size);

  MyGame::Example::MonsterT monster;
  monster.name = "nested-flex-fuzz";
  const flatbuffers::bounded::BufferView input(data, size);
  monster.flex.reserve(size);
  for (size_t i = 0; i < size; ++i) {
    uint8_t byte;
    if (!input.GetByte(i, byte)) return 0;
    monster.flex.push_back(byte);
  }

  flatbuffers::FlatBufferBuilder builder;
  const auto root = MyGame::Example::CreateMonster(builder, &monster);
  MyGame::Example::FinishMonsterBuffer(builder, root);

  const auto* table = MyGame::Example::GetMonster(builder.GetBufferPointer());
  flatbuffers::Verifier verifier(builder.GetBufferPointer(), builder.GetSize());
  const bool generated_accepts =
      flexbuffers::VerifyNestedFlexBuffer(table->flex(), verifier);
  if (legacy_accepts != generated_accepts) __builtin_trap();
  return 0;
}
