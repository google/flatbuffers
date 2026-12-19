#include "test_builder.h"

#include "flatbuffers/flatbuffer_builder.h"
#include "flatbuffers/stl_emulation.h"
#include "monster_test_generated.h"

using namespace MyGame::Example;
using namespace flatbuffers;

struct OwnedAllocator : public DefaultAllocator {};

class TestHeapBuilder : public FlatBufferBuilder {
 private:
  TestHeapBuilder(const TestHeapBuilder&);
  TestHeapBuilder& operator=(const TestHeapBuilder&);

 public:
  TestHeapBuilder() : FlatBufferBuilder(2048, new OwnedAllocator(), true) {}

  TestHeapBuilder(TestHeapBuilder&& other)
      : FlatBufferBuilder(std::move(other)) {}

  TestHeapBuilder& operator=(TestHeapBuilder&& other) {
    FlatBufferBuilder::operator=(std::move(other));
    return *this;
  }
};

// This class simulates flatbuffers::grpc::detail::SliceAllocatorMember
struct AllocatorMember {
  flatbuffers::DefaultAllocator member_allocator_;
};

struct GrpcLikeMessageBuilder : private AllocatorMember,
                                public FlatBufferBuilder {
 private:
  GrpcLikeMessageBuilder(const GrpcLikeMessageBuilder&);
  GrpcLikeMessageBuilder& operator=(const GrpcLikeMessageBuilder&);

 public:
  GrpcLikeMessageBuilder()
      : FlatBufferBuilder(1024, &member_allocator_, false) {}

  GrpcLikeMessageBuilder(GrpcLikeMessageBuilder&& other)
      : FlatBufferBuilder(1024, &member_allocator_, false) {
    // Default construct and swap idiom.
    Swap(other);
  }

  GrpcLikeMessageBuilder& operator=(GrpcLikeMessageBuilder&& other) {
    // Construct temporary and swap idiom
    GrpcLikeMessageBuilder temp(std::move(other));
    Swap(temp);
    return *this;
  }

  void Swap(GrpcLikeMessageBuilder& other) {
    // No need to swap member_allocator_ because it's stateless.
    FlatBufferBuilder::Swap(other);
    // After swapping the FlatBufferBuilder, we swap back the allocator, which
    // restores the original allocator back in place. This is necessary because
    // MessageBuilder's allocator is its own member (SliceAllocatorMember). The
    // allocator passed to FlatBufferBuilder::vector_downward must point to this
    // member.
    buf_.swap_allocator(other.buf_);
  }
};

flatbuffers::Offset<Monster> populate1(
    flatbuffers::FlatBufferBuilder& builder) {
  auto name_offset = builder.CreateString(m1_name());
  return CreateMonster(builder, nullptr, 0, 0, name_offset, 0, m1_color());
}

flatbuffers::Offset<Monster> populate2(
    flatbuffers::FlatBufferBuilder& builder) {
  auto name_offset = builder.CreateString(m2_name());
  return CreateMonster(builder, nullptr, 0, 0, name_offset, 0, m2_color());
}

uint8_t* release_raw_base(flatbuffers::FlatBufferBuilder& fbb, size_t& size,
                          size_t& offset) {
  return fbb.ReleaseRaw(size, offset);
}

void free_raw(flatbuffers::grpc::MessageBuilder&, uint8_t*) {
  // release_raw_base calls FlatBufferBuilder::ReleaseRaw on the argument
  // MessageBuilder. It's semantically wrong as MessageBuilder has its own
  // ReleaseRaw member function that takes three arguments. In such cases
  // though, ~MessageBuilder() invokes ~SliceAllocator() that takes care of
  // deleting memory as it calls grpc_slice_unref. Obviously, this behavior is
  // very surprising as the pointer returned by FlatBufferBuilder::ReleaseRaw is
  // not valid as soon as MessageBuilder goes out of scope. This problem does
  // not occur with FlatBufferBuilder.
}

void free_raw(flatbuffers::FlatBufferBuilder&, uint8_t* buf) {
  flatbuffers::DefaultAllocator().deallocate(buf, 0);
}

bool verify(const flatbuffers::DetachedBuffer& buf,
            const std::string& expected_name, Color color) {
  const Monster* monster = flatbuffers::GetRoot<Monster>(buf.data());
  return (monster->name()->str() == expected_name) &&
         (monster->color() == color);
}

bool verify(const uint8_t* buf, size_t offset, const std::string& expected_name,
            Color color) {
  const Monster* monster = flatbuffers::GetRoot<Monster>(buf + offset);
  return (monster->name()->str() == expected_name) &&
         (monster->color() == color);
}

bool release_n_verify(flatbuffers::FlatBufferBuilder& fbb,
                      const std::string& expected_name, Color color) {
  flatbuffers::DetachedBuffer buf = fbb.Release();
  return verify(buf, expected_name, color);
}

// forward-declared in test.cpp
void FlatBufferBuilderTest();

void FlatBufferBuilderTest() {
  using flatbuffers::FlatBufferBuilder;

  // A vtable field offset must cover a complete voffset_t within its declared
  // extent. A truncated slot is treated as an absent field.
  alignas(4) uint8_t short_vtable_buffer[14] = {};
  WriteScalar<voffset_t>(short_vtable_buffer, 6);
  WriteScalar<voffset_t>(short_vtable_buffer + 2, 4);
  WriteScalar<voffset_t>(short_vtable_buffer + 4, 3);
  short_vtable_buffer[6] = 0x12;
  WriteScalar<soffset_t>(short_vtable_buffer + 8, 8);
  const auto* short_vtable_table =
      reinterpret_cast<const Table*>(short_vtable_buffer + 8);
  TEST_EQ(short_vtable_table->GetOptionalFieldOffset(4), 3);
  TEST_EQ(short_vtable_table->GetOptionalFieldOffset(5), 0);
  TEST_EQ(short_vtable_table->GetOptionalFieldOffset(6), 0);

  // Empty detached buffers keep a null end iterator without null arithmetic.
  flatbuffers::DetachedBuffer empty_detached;
  TEST_EQ(empty_detached.begin(), empty_detached.end());

  // A nonempty detached buffer exposes exactly its owned byte range.
  DefaultAllocator detached_allocator;
  uint8_t* detached_data = detached_allocator.allocate(3);
  flatbuffers::DetachedBuffer detached(&detached_allocator, false,
                                       detached_data, 3, detached_data, 3);
  size_t detached_range_size = 0;
  for (auto it = detached.begin(); it != detached.end(); ++it) {
    ++detached_range_size;
  }
  TEST_EQ(size_t(3), detached_range_size);

  // Reallocation preserves the occupied front and back ranges.
  DefaultAllocator allocator;
  uint8_t* old_buffer = allocator.allocate(12);
  old_buffer[0] = 0x11;
  old_buffer[1] = 0x12;
  old_buffer[2] = 0x13;
  old_buffer[8] = 0x28;
  old_buffer[9] = 0x29;
  old_buffer[10] = 0x2a;
  old_buffer[11] = 0x2b;
  uint8_t* new_buffer = allocator.reallocate_downward(old_buffer, 12, 24, 4, 3);
  TEST_EQ(0x11, new_buffer[0]);
  TEST_EQ(0x12, new_buffer[1]);
  TEST_EQ(0x13, new_buffer[2]);
  TEST_EQ(0x28, new_buffer[20]);
  TEST_EQ(0x29, new_buffer[21]);
  TEST_EQ(0x2a, new_buffer[22]);
  TEST_EQ(0x2b, new_buffer[23]);
  allocator.deallocate(new_buffer, 24);

  // Cursor offsets remain consistent when scratch and data compete for space.
  flatbuffers::vector_downward<> downward(4, nullptr, false, 1);
  const uint8_t payload[] = {0x31, 0x32, 0x33, 0x34};
  downward.push(payload, sizeof(payload));
  TEST_EQ(sizeof(payload), downward.size());
  TEST_EQ(downward.capacity() - sizeof(payload), downward.offset());
  downward.scratch_push_small<uint32_t>(0x12345678);
  TEST_EQ(sizeof(uint32_t), downward.scratch_size());
  TEST_EQ(size_t(0), downward.unused_buffer_size());
  TEST_EQ(0x31, downward.data()[0]);
  downward.scratch_pop(sizeof(uint32_t));
  TEST_EQ(size_t(0), downward.scratch_size());
  downward.pop(2);
  TEST_EQ(size_t(2), downward.size());
  TEST_EQ(0x33, downward.data()[0]);
  TEST_EQ(0x34, downward.data()[1]);

  BuilderTests<FlatBufferBuilder>::all_tests();
  BuilderTests<TestHeapBuilder>::all_tests();
  BuilderTests<GrpcLikeMessageBuilder>::all_tests();

  BuilderReuseTestSelector tests[4] = {
      REUSABLE_AFTER_RELEASE, REUSABLE_AFTER_RELEASE_RAW,
      REUSABLE_AFTER_RELEASE_AND_MOVE_ASSIGN,
      REUSABLE_AFTER_RELEASE_RAW_AND_MOVE_ASSIGN};

  BuilderReuseTests<FlatBufferBuilder, FlatBufferBuilder>::run_tests(
      TestSelector(tests, tests + 4));
  BuilderReuseTests<TestHeapBuilder, TestHeapBuilder>::run_tests(
      TestSelector(tests, tests + 4));
  BuilderReuseTests<GrpcLikeMessageBuilder, GrpcLikeMessageBuilder>::run_tests(
      TestSelector(tests, tests + 4));
}

// forward-declared in test_builder.h
void CheckTestGeneratedIsValid(const MyGame::Example::Color&);

// Link-time check using pointer type.
void CheckTestGeneratedIsValid(const MyGame::Example::Color&) {}
