#include "alignment_test.h"

#include "flatbuffers/flatbuffer_builder.h"
#include "flatbuffers/util.h"
#include "test_assert.h"
#include "tests/alignment_test_generated.h"

namespace flatbuffers {
namespace tests {

void AlignmentTest() {
  FlatBufferBuilder builder;

  BadAlignmentLarge large;
  Offset<OuterLarge> outer_large = CreateOuterLarge(builder, &large);

  BadAlignmentSmall* small;
  Offset<Vector<const BadAlignmentSmall*>> small_offset =
      builder.CreateUninitializedVectorOfStructs(9, &small);
  (void)small;  // We do not have to write data to trigger the test failure

  Offset<BadAlignmentRoot> root =
      CreateBadAlignmentRoot(builder, outer_large, small_offset);

  builder.Finish(root);

  Verifier verifier(builder.GetBufferPointer(), builder.GetSize());
  TEST_ASSERT(verifier.VerifyBuffer<BadAlignmentRoot>(nullptr));

  // ============= Test Small Structs Vector misalignment ========

  builder.Clear();

  // creating 5 structs with 2 bytes each
  // 10 bytes in total for Vector data is needed
  std::vector<EvenSmallStruct> even_vector = {{2, 1}, {3, 1}, {4, 1}};
  std::vector<OddSmallStruct> odd_vector = {{6, 5, 4}, {9, 8, 7}, {1, 2, 3}};
  // CreateVectorOfStructs is used in the generated CreateSmallStructsDirect()
  // method, but we test it directly
  Offset<Vector<const EvenSmallStruct*>> even_structs_offset =
      builder.CreateVectorOfStructs<EvenSmallStruct>(even_vector);
  Offset<Vector<const OddSmallStruct*>> odd_structs_offset =
      builder.CreateVectorOfStructs<OddSmallStruct>(odd_vector);
  Offset<SmallStructs> small_structs_root =
      CreateSmallStructs(builder, even_structs_offset, odd_structs_offset);

  builder.Finish(small_structs_root);

  // Save the binary that we later can annotate with `flatc --annotate` command
  // NOTE: the conversion of the JSON data to --binary via `flatc --binary`
  //       command is not changed with that fix and was always producing the
  //       correct binary data.
  // SaveFile("alignment_test_{before,after}_fix.bin",
  //          reinterpret_cast<char *>(builder.GetBufferPointer()),
  //          builder.GetSize(), true);

  Verifier verifier_small_structs(builder.GetBufferPointer(),
                                  builder.GetSize());
  TEST_ASSERT(verifier_small_structs.VerifyBuffer<SmallStructs>(nullptr));

  // Reading SmallStructs vector values back and compare with original
  auto root_msg =
      flatbuffers::GetRoot<SmallStructs>(builder.GetBufferPointer());

  TEST_EQ(root_msg->even_structs()->size(), even_vector.size());
  for (flatbuffers::uoffset_t i = 0; i < root_msg->even_structs()->size();
       ++i) {
    TEST_EQ(even_vector[i].var_0(), root_msg->even_structs()->Get(i)->var_0());
    TEST_EQ(even_vector[i].var_1(), root_msg->even_structs()->Get(i)->var_1());
  }

  TEST_EQ(root_msg->odd_structs()->size(), even_vector.size());
  for (flatbuffers::uoffset_t i = 0; i < root_msg->odd_structs()->size(); ++i) {
    TEST_EQ(odd_vector[i].var_0(), root_msg->odd_structs()->Get(i)->var_0());
    TEST_EQ(odd_vector[i].var_1(), root_msg->odd_structs()->Get(i)->var_1());
  }

  ForceAlign16ValidPaddingTest();
  ForceAlign32PaddingTest();
}

namespace {

template <typename T, typename... Args>
void ConstructOverSentinel(uint8_t (&out)[sizeof(T)], Args&&... args) {
  alignas(T) uint8_t storage[sizeof(T)];
  std::memset(storage, 0x5A, sizeof(storage));
#if defined(FLATBUFFERS_MEMORY_LEAK_TRACKING) && defined(_MSC_VER) && \
    defined(_DEBUG)
#undef new
#endif
  T* obj = new (storage) T(std::forward<Args>(args)...);
#if defined(FLATBUFFERS_MEMORY_LEAK_TRACKING) && defined(_MSC_VER) && \
    defined(_DEBUG)
#define new DEBUG_NEW
#endif
  std::memcpy(out, obj, sizeof(out));
  obj->~T();
}

void AssertZeroRange(const uint8_t* bytes, size_t begin, size_t end) {
  for (size_t i = begin; i < end; ++i) {
    TEST_EQ(bytes[i], static_cast<uint8_t>(0));
  }
}

void AssertNoSentinel(const uint8_t* bytes, size_t len) {
  for (size_t i = 0; i < len; ++i) {
    TEST_ASSERT(bytes[i] != static_cast<uint8_t>(0x5A));
  }
}

}  // namespace

void ForceAlign16ValidPaddingTest() {
  TEST_EQ(sizeof(ForceAlign16Control), static_cast<size_t>(16));
  TEST_EQ(alignof(ForceAlign16Control), static_cast<size_t>(16));

  uint8_t raw[sizeof(ForceAlign16Control)];
  ConstructOverSentinel<ForceAlign16Control>(raw);
  AssertZeroRange(raw, 0, sizeof(raw));

  ConstructOverSentinel<ForceAlign16Control>(raw, static_cast<int8_t>(3));
  AssertZeroRange(raw, 1, 16);
  AssertNoSentinel(raw, sizeof(raw));
  ForceAlign16Control ctrl;
  std::memcpy(&ctrl, raw, sizeof(ctrl));
  TEST_EQ(ctrl.a(), static_cast<int8_t>(3));
}

void ForceAlign32PaddingTest() {
  TEST_EQ(sizeof(ForceAlign32Trailing16), static_cast<size_t>(32));
  TEST_EQ(alignof(ForceAlign32Trailing16), static_cast<size_t>(32));
  TEST_EQ(sizeof(ForceAlign32Trailing24), static_cast<size_t>(32));
  TEST_EQ(alignof(ForceAlign32Trailing24), static_cast<size_t>(32));
  TEST_EQ(sizeof(ForceAlign32Trailing31), static_cast<size_t>(32));
  TEST_EQ(alignof(ForceAlign32Trailing31), static_cast<size_t>(32));
  TEST_EQ(sizeof(ForceAlign32Array16), static_cast<size_t>(32));
  TEST_EQ(alignof(ForceAlign32Array16), static_cast<size_t>(32));
  TEST_EQ(sizeof(ForceAlign32InterField), static_cast<size_t>(64));
  TEST_EQ(alignof(ForceAlign32InterField), static_cast<size_t>(32));

  // Trailing 16-byte padding (only bit 4 set, padding == 16).
  uint8_t raw16[sizeof(ForceAlign32Trailing16)];
  ConstructOverSentinel<ForceAlign32Trailing16>(raw16);
  AssertZeroRange(raw16, 0, sizeof(raw16));
  ConstructOverSentinel<ForceAlign32Trailing16>(raw16, uint64_t{1},
                                                uint64_t{2});
  AssertZeroRange(raw16, 16, 32);
  AssertNoSentinel(raw16, sizeof(raw16));

  // Trailing 24-byte padding (bits 3 and 4 set, padding == 24) + 3-byte
  // inter-field padding between k and id.
  uint8_t raw24[sizeof(ForceAlign32Trailing24)];
  ConstructOverSentinel<ForceAlign32Trailing24>(raw24);
  AssertZeroRange(raw24, 0, sizeof(raw24));
  ConstructOverSentinel<ForceAlign32Trailing24>(raw24, static_cast<int8_t>(3),
                                                uint32_t{7});
  AssertZeroRange(raw24, 1, 4);
  AssertZeroRange(raw24, 8, 32);
  AssertNoSentinel(raw24, sizeof(raw24));

  // Trailing 31-byte padding (bits 0..4 all set, padding == 31).
  uint8_t raw31[sizeof(ForceAlign32Trailing31)];
  ConstructOverSentinel<ForceAlign32Trailing31>(raw31);
  AssertZeroRange(raw31, 0, sizeof(raw31));
  ConstructOverSentinel<ForceAlign32Trailing31>(raw31, static_cast<int8_t>(5));
  AssertZeroRange(raw31, 1, 32);
  AssertNoSentinel(raw31, sizeof(raw31));

  // Fixed-length array field with 16-byte trailing padding.
  uint8_t raw_arr[sizeof(ForceAlign32Array16)];
  ConstructOverSentinel<ForceAlign32Array16>(raw_arr);
  AssertZeroRange(raw_arr, 0, sizeof(raw_arr));
#if !defined(FLATBUFFERS_SPAN_MINIMAL) && \
    (!defined(_MSC_VER) || _MSC_VER >= 1700)
  const uint8_t arr_vals[16] = {1, 2,  3,  4,  5,  6,  7,  8,
                                9, 10, 11, 12, 13, 14, 15, 16};
  ConstructOverSentinel<ForceAlign32Array16>(
      raw_arr, flatbuffers::span<const uint8_t, 16>(arr_vals));
  AssertZeroRange(raw_arr, 16, 32);
  AssertNoSentinel(raw_arr, sizeof(raw_arr));
#endif

  // Inter-field 31-byte padding before an over-aligned nested struct.
  // Without the fix, inner is packed at offset 16 instead of 32 while
  // sizeof(ForceAlign32InterField) still rounds up to 64 and bytes 48..63
  // remain uninitialized.
  uint8_t raw_inner[sizeof(ForceAlign32Trailing31)];
  ConstructOverSentinel<ForceAlign32Trailing31>(raw_inner,
                                                static_cast<int8_t>(9));
  ForceAlign32Trailing31 inner;
  std::memcpy(&inner, raw_inner, sizeof(inner));
  uint8_t raw_inter[sizeof(ForceAlign32InterField)];
  ConstructOverSentinel<ForceAlign32InterField>(raw_inter);
  AssertZeroRange(raw_inter, 0, sizeof(raw_inter));
  ConstructOverSentinel<ForceAlign32InterField>(raw_inter,
                                                static_cast<int8_t>(4), inner);
  TEST_EQ(raw_inter[0], static_cast<uint8_t>(4));
  AssertZeroRange(raw_inter, 1, 32);
  TEST_EQ(raw_inter[32], static_cast<uint8_t>(9));
  AssertZeroRange(raw_inter, 33, 64);
  AssertNoSentinel(raw_inter, sizeof(raw_inter));

  // Serialize all structs built over poisoned storage into a FlatBuffer and
  // confirm the wire bytes contain zero leaked sentinel bytes.
  ForceAlign16Control ctrl;
  uint8_t raw_ctrl[sizeof(ForceAlign16Control)];
  ConstructOverSentinel<ForceAlign16Control>(raw_ctrl, static_cast<int8_t>(3));
  std::memcpy(&ctrl, raw_ctrl, sizeof(ctrl));

  ForceAlign32Trailing16 t16;
  std::memcpy(&t16, raw16, sizeof(t16));
  ForceAlign32Trailing24 t24;
  std::memcpy(&t24, raw24, sizeof(t24));
  ForceAlign32Trailing31 t31;
  std::memcpy(&t31, raw31, sizeof(t31));
  ForceAlign32Array16 arr16;
  std::memcpy(&arr16, raw_arr, sizeof(arr16));
  ForceAlign32InterField inter;
  std::memcpy(&inter, raw_inter, sizeof(inter));
  std::vector<ForceAlign32Trailing24> vec24_items = {t24, t24};

  FlatBufferBuilder fbb;
  auto vec24_off = fbb.CreateVectorOfStructs(vec24_items);
  auto holder_off = CreateForceAlign32Holder(fbb, &ctrl, &t16, &t24, &t31,
                                             &arr16, &inter, vec24_off);
  fbb.Finish(holder_off);

  Verifier verifier(fbb.GetBufferPointer(), fbb.GetSize());
  TEST_ASSERT(verifier.VerifyBuffer<ForceAlign32Holder>(nullptr));

  const auto* holder =
      flatbuffers::GetRoot<ForceAlign32Holder>(fbb.GetBufferPointer());
  TEST_NOTNULL(holder);
  TEST_NOTNULL(holder->ctrl());
  TEST_NOTNULL(holder->t16());
  TEST_NOTNULL(holder->t24());
  TEST_NOTNULL(holder->t31());
  TEST_NOTNULL(holder->arr16());
  TEST_NOTNULL(holder->inter());
  TEST_NOTNULL(holder->vec24());

  TEST_EQ(holder->ctrl()->a(), static_cast<int8_t>(3));
  TEST_EQ(holder->t16()->a(), uint64_t{1});
  TEST_EQ(holder->t16()->b(), uint64_t{2});
  TEST_EQ(holder->t24()->k(), static_cast<int8_t>(3));
  TEST_EQ(holder->t24()->id(), uint32_t{7});
  TEST_EQ(holder->t31()->x(), static_cast<int8_t>(5));
  TEST_EQ(holder->inter()->prefix(), static_cast<int8_t>(4));
  TEST_EQ(holder->inter()->inner().x(), static_cast<int8_t>(9));
  TEST_EQ(holder->vec24()->size(), static_cast<uoffset_t>(2));

  AssertZeroRange(reinterpret_cast<const uint8_t*>(holder->ctrl()), 1, 16);
  AssertZeroRange(reinterpret_cast<const uint8_t*>(holder->t16()), 16, 32);
  AssertZeroRange(reinterpret_cast<const uint8_t*>(holder->t24()), 1, 4);
  AssertZeroRange(reinterpret_cast<const uint8_t*>(holder->t24()), 8, 32);
  AssertZeroRange(reinterpret_cast<const uint8_t*>(holder->t31()), 1, 32);
  AssertZeroRange(reinterpret_cast<const uint8_t*>(holder->arr16()), 16, 32);
  const auto* inter_wire = reinterpret_cast<const uint8_t*>(holder->inter());
  TEST_EQ(inter_wire[0], static_cast<uint8_t>(4));
  AssertZeroRange(inter_wire, 1, 32);
  TEST_EQ(inter_wire[32], static_cast<uint8_t>(9));
  AssertZeroRange(inter_wire, 33, 64);
  for (uoffset_t i = 0; i < holder->vec24()->size(); ++i) {
    const auto* elem =
        reinterpret_cast<const uint8_t*>(holder->vec24()->Get(i));
    AssertZeroRange(elem, 1, 4);
    AssertZeroRange(elem, 8, 32);
  }
}

}  // namespace tests
}  // namespace flatbuffers
