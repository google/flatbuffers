/*
 * Copyright 2026 Google Inc. All rights reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "bounded_access_test.h"

#include <limits>
#include <string>
#include <vector>

#include "bounded_test_generated.h"
#include "flatbuffers/bounded_access.h"
#include "flatbuffers/bounded_access_span.h"
#include "flatbuffers/bounded_flexbuffers.h"
#include "flatbuffers/minireflect.h"
#include "flatbuffers/verifier.h"
#include "monster_test_generated.h"
#include "test_assert.h"

namespace flatbuffers {
namespace tests {

enum class BoundedUnionTag : uint8_t { kNone = 0, kTable = 1 };

static void FuzzBoundedMutableCopy(const uint8_t* data, size_t size) {
  if (size > 4096 || (!data && size)) return;
  const bounded::BufferView source(data, size);
  std::vector<uint8_t> output_bytes;
  if (size) output_bytes.assign(data, data + size);
  const bounded::MutableBufferView output(output_bytes.data(),
                                          output_bytes.size());
  uint32_t state = static_cast<uint32_t>(size) ^ 0x9314c0deU;
  for (size_t trial = 0; trial < 16; ++trial) {
    state = state * 1664525U + 1013904223U;
    const size_t destination = state % (size + 2);
    state = state * 1664525U + 1013904223U;
    const size_t source_offset = state % (size + 2);
    state = state * 1664525U + 1013904223U;
    const size_t length = state % (size + 2);
    const bool expected = destination <= size && length <= size - destination &&
                          source_offset <= size &&
                          length <= size - source_offset;
    const std::vector<uint8_t> before(output_bytes);
    const bool copied =
        output.CopyFrom(destination, source, source_offset, length);
    TEST_ASSERT(copied == expected);
    if (!expected) {
      TEST_ASSERT(output_bytes == before);
      continue;
    }
    for (size_t i = 0; i < length; ++i) {
      TEST_EQ(output_bytes[destination + i], data[source_offset + i]);
    }
  }
}

static void FuzzBoundedFlexBuffer(const uint8_t* data, size_t size) {
  const bool legacy_valid = flexbuffers::VerifyBuffer(data, size);
  bounded::FlexBufferView view;
  const bool bounded_valid = bounded::FlexBufferView::Create(data, size, view);
  // A bounded view may conservatively reject a structurally verified root
  // that its typed accessors cannot represent, but it must never accept bytes
  // rejected by the legacy structural verifier.
  if (bounded_valid) {
    TEST_ASSERT(legacy_valid);
    std::vector<uint8_t> legacy_tracker;
    std::vector<uint8_t> bounded_tracker;
    bounded::FlexBufferView tracked_view;
    TEST_ASSERT(flexbuffers::VerifyBuffer(data, size, &legacy_tracker));
    TEST_ASSERT(bounded::FlexBufferView::Create(data, size, tracked_view,
                                                &bounded_tracker));
    TEST_ASSERT(legacy_tracker == bounded_tracker);
  }
  if (!bounded_valid) {
    TEST_ASSERT(!view.IsValid());
    return;
  }
  TEST_ASSERT(view.IsValid());
  int64_t integer = 0;
  uint64_t unsigned_integer = 0;
  bool boolean = false;
  double floating_point = 0;
  size_t container_size = 0;
  bounded::StringView string;
  std::string rendered;
  view.GetInt(integer);
  view.GetUInt(unsigned_integer);
  view.GetBool(boolean);
  view.GetDouble(floating_point);
  view.GetString(string);
  view.GetVectorSize(container_size);
  bounded::FlexVectorView vector;
  if (view.GetVector(vector) && !vector.empty()) {
    int64_t vector_integer = 0;
    uint64_t vector_unsigned = 0;
    bool vector_boolean = false;
    double vector_float = 0;
    bounded::StringView vector_string;
    vector.GetInt(0, vector_integer);
    vector.GetUInt(0, vector_unsigned);
    vector.GetBool(0, vector_boolean);
    vector.GetDouble(0, vector_float);
    vector.GetString(0, vector_string);
  }
  bounded::FlexMapView map;
  if (view.GetMap(map) && !map.empty()) {
    int64_t map_integer = 0;
    double map_float = 0;
    bounded::StringView map_string;
    bounded::FlexVectorView map_vector;
    bounded::FlexMapView nested_map;
    map.GetInt("answer", map_integer);
    map.GetDouble("real", map_float);
    map.GetString("label", map_string);
    map.GetVector("numbers", map_vector);
    map.GetMap("nested", nested_map);
  }
  std::string legacy_rendered;
  flexbuffers::GetRoot(data, size).ToString(true, true, legacy_rendered);
  const bool rendered_valid = view.ToString(true, true, rendered);
  TEST_ASSERT(rendered_valid);
  TEST_ASSERT(rendered == legacy_rendered);
  FuzzBoundedMutableCopy(data, size);
}

void BoundedAccessTest() {
  {
    FlatBufferBuilder64 mutable_builder;
    const auto alternate_name = mutable_builder.CreateString("alternate");
    const auto mutable_name = mutable_builder.CreateString("bounded");
    const auto mutable_root = BoundedExample::CreateRoot(
        mutable_builder, 7, BoundedExample::Payload_NONE, 0, nullopt,
        mutable_name);
    BoundedExample::FinishRootBuffer(mutable_builder, mutable_root);
    std::vector<uint8_t> mutable_bytes(
        mutable_builder.GetBufferPointer(),
        mutable_builder.GetBufferPointer() + mutable_builder.GetSize());
    bounded::MutableBufferView mutable_storage(mutable_bytes.data(),
                                               mutable_bytes.size());
    bounded::MutableTableView mutable_root_view;
    TEST_ASSERT(bounded::MutableTableView::GetRoot64(mutable_storage,
                                                     mutable_root_view));
    TEST_ASSERT(mutable_root_view.SetScalar<uint32_t>(
        BoundedExample::Root::VT_COUNT, 19));
    bounded::TableView mutable_read_view;
    TEST_ASSERT(mutable_root_view.GetTableView(mutable_read_view));
    uint32_t mutable_count = 0;
    TEST_ASSERT(mutable_read_view.GetScalar(BoundedExample::Root::VT_COUNT,
                                            uint32_t{0}, mutable_count));
    TEST_EQ(mutable_count, 19U);

    size_t name_location = 0;
    size_t name_target = 0;
    bool name_present = false;
    TEST_ASSERT(mutable_read_view.GetTargetOffset(BoundedExample::Root::VT_NAME,
                                                  name_location, name_target,
                                                  name_present));
    TEST_ASSERT(name_present);
    const std::vector<uint8_t> before_invalid_offset(mutable_bytes);
    TEST_ASSERT(!mutable_root_view.SetOffset<uoffset_t>(
        BoundedExample::Root::VT_NAME, mutable_bytes.size()));
    TEST_ASSERT(!mutable_root_view.SetOffset<uoffset_t>(
        BoundedExample::Root::VT_NAME, 0));
    TEST_ASSERT(mutable_bytes == before_invalid_offset);
    TEST_ASSERT(mutable_root_view.SetOffset<uoffset_t>(
        BoundedExample::Root::VT_NAME,
        mutable_builder.GetSize() - alternate_name.o));
    bounded::StringView changed_name;
    TEST_ASSERT(mutable_read_view.GetString(BoundedExample::Root::VT_NAME,
                                            changed_name));
    const char* changed_name_data = nullptr;
    size_t changed_name_size = 0;
    TEST_ASSERT(changed_name.GetSpan(changed_name_data, changed_name_size));
    const std::string changed_name_text(changed_name_data, changed_name_size);
    TEST_EQ_STR(changed_name_text.c_str(), "alternate");

    BoundedExample::RootBoundedView generated_mutable_root;
    TEST_ASSERT(BoundedExample::RootBoundedView::CreateVerifiedMutable(
        mutable_bytes.data(), mutable_bytes.size(), generated_mutable_root));
    TEST_ASSERT(generated_mutable_root.MutateCount(31));
    TEST_ASSERT(generated_mutable_root.SetNameOffset(name_target));
    uint32_t generated_count = 0;
    TEST_ASSERT(generated_mutable_root.GetCount(generated_count));
    TEST_EQ(generated_count, 31U);
    bounded::StringView restored_name;
    TEST_ASSERT(generated_mutable_root.GetName(restored_name));
    const char* restored_name_data = nullptr;
    size_t restored_name_size = 0;
    TEST_ASSERT(restored_name.GetSpan(restored_name_data, restored_name_size));
    const std::string restored_name_text(restored_name_data,
                                         restored_name_size);
    TEST_EQ_STR(restored_name_text.c_str(), "bounded");

    uint32_t stale_count = 0;
    TEST_ASSERT(!BoundedExample::RootBoundedView::CreateVerifiedMutable(
        mutable_bytes.data(), sizeof(uoffset_t), generated_mutable_root));
    TEST_ASSERT(!generated_mutable_root.GetCount(stale_count));
    TEST_ASSERT(!BoundedExample::RootBoundedView::CreateMutable(
        mutable_bytes.data(), sizeof(uoffset_t), generated_mutable_root));
    TEST_ASSERT(!generated_mutable_root.GetCount(stale_count));

    FlatBufferBuilder64 prefixed_mutable_builder;
    const auto prefixed_root =
        BoundedExample::CreateRoot(prefixed_mutable_builder, 3);
    BoundedExample::FinishSizePrefixedRootBuffer(prefixed_mutable_builder,
                                                 prefixed_root);
    std::vector<uint8_t> prefixed_bytes(
        prefixed_mutable_builder.GetBufferPointer(),
        prefixed_mutable_builder.GetBufferPointer() +
            prefixed_mutable_builder.GetSize());
    bounded::MutableTableView prefixed_root_view;
    TEST_ASSERT(bounded::MutableTableView::GetRoot64(
        bounded::MutableBufferView(prefixed_bytes.data(),
                                   prefixed_bytes.size()),
        prefixed_root_view, true));
    bounded::TableView read_only_prefixed_root;
    TEST_ASSERT(
        bounded::BufferView(prefixed_bytes.data(), prefixed_bytes.size())
            .GetRoot64(read_only_prefixed_root, true));
    TEST_ASSERT(read_only_prefixed_root.valid());
    const uint8_t malformed_prefixed_root[sizeof(uoffset64_t)] = {};
    TEST_ASSERT(!bounded::BufferView(malformed_prefixed_root,
                                     sizeof(malformed_prefixed_root))
                     .GetRoot64(read_only_prefixed_root, true));
    TEST_ASSERT(!read_only_prefixed_root.valid());
    TEST_ASSERT(prefixed_root_view.SetScalar<uint32_t>(
        BoundedExample::Root::VT_COUNT, 23));

    const uint8_t regular_identifier[] = {4, 0, 0, 0, 0x42, 0x44, 0x49, 0x44};
    const span<const char> identifier("BDID", kFileIdentifierLength);
    TEST_ASSERT(BufferHasIdentifier(regular_identifier,
                                    sizeof(regular_identifier), identifier));
    TEST_ASSERT(!BufferHasIdentifier(
        regular_identifier, sizeof(regular_identifier),
        span<const char>("BDI", kFileIdentifierLength - 1)));
    TEST_ASSERT(BoundedExample::RootBufferHasIdentifier(
        regular_identifier, sizeof(regular_identifier)));
    TEST_ASSERT(!BoundedExample::RootBufferHasIdentifier(
        regular_identifier, sizeof(regular_identifier) - 1));

    const uint8_t size_prefixed_identifier[] = {8, 0, 0,    0,    4,    0,
                                                0, 0, 0x42, 0x44, 0x49, 0x44};
    FlatBufferBuilder root_start_builder;
    const auto root_start_name = root_start_builder.CreateString("root");
    const auto root_start_offset = MyGame::Example::CreateMonster(
        root_start_builder, nullptr, 150, 100, root_start_name);
    MyGame::Example::FinishSizePrefixedMonsterBuffer(root_start_builder,
                                                     root_start_offset);
    const uint8_t* size_prefixed_start = nullptr;
    const MyGame::Example::Monster* const size_prefixed_root =
        MyGame::Example::GetSizePrefixedMonster(
            root_start_builder.GetBufferPointer());
    TEST_ASSERT(flatbuffers::GetBufferStartFromRootPointer(
        bounded::BufferView(root_start_builder.GetBufferPointer(),
                            root_start_builder.GetSize()),
        size_prefixed_root, size_prefixed_start, true));
    TEST_EQ(size_prefixed_start,
            static_cast<const uint8_t*>(root_start_builder.GetBufferPointer()));
    TEST_ASSERT(BoundedExample::SizePrefixedRootBufferHasIdentifier(
        size_prefixed_identifier, sizeof(size_prefixed_identifier)));
    TEST_ASSERT(!BoundedExample::SizePrefixedRootBufferHasIdentifier(
        size_prefixed_identifier, sizeof(size_prefixed_identifier) - 1));
    TEST_ASSERT(BufferHasIdentifier(size_prefixed_identifier,
                                    sizeof(size_prefixed_identifier),
                                    identifier, true));
    TEST_ASSERT(!BufferHasIdentifier(size_prefixed_identifier,
                                     sizeof(size_prefixed_identifier) - 1,
                                     identifier, true));

    const int array_values[] = {7, 11};
    const bounded::ArrayView<const int> array(
        array_values, sizeof(array_values) / sizeof(array_values[0]));
    const int* element = nullptr;
    TEST_ASSERT(array.IsValid());
    TEST_ASSERT(array.Get(1, element));
    TEST_EQ(*element, 11);
    TEST_ASSERT(!array.Get(array.size(), element));
    TEST_ASSERT(element == nullptr);
    TEST_ASSERT(!bounded::ArrayView<const int>(nullptr, 1).IsValid());
    const size_t oversized_count =
        (std::numeric_limits<size_t>::max)() / sizeof(int) + 1;
    const bounded::ArrayView<const int> oversized(array_values,
                                                  oversized_count);
    TEST_ASSERT(!oversized.IsExtentValid());
    TEST_ASSERT(!oversized.IsValid());
    const size_t untraversable_count =
        static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)()) /
            sizeof(int) +
        1;
    const bounded::ArrayView<const int> untraversable(array_values,
                                                      untraversable_count);
    TEST_ASSERT(!untraversable.IsExtentValid());
    TEST_ASSERT(!untraversable.IsValid());
#if defined(NDEBUG)
    // Legacy pointer/count builder entry points must reject extents whose
    // byte size cannot be represented for safe traversal before mutating the
    // builder. This is a runtime regression check in release builds, where
    // FLATBUFFERS_ASSERT does not terminate execution.
    {
      FlatBufferBuilder builder;
      const int scalar = 17;
      const size_t impossible_count =
          (std::numeric_limits<size_t>::max)() / sizeof(int) + 1;
      const size_t initial_size = builder.GetSize();
      const auto scalar_vector =
          builder.CreateVector(&scalar, impossible_count);
      TEST_EQ(scalar_vector.o, 0U);
      TEST_EQ(builder.GetSize(), initial_size);
      const Offset<int> offset;
      const auto offset_vector =
          builder.CreateVector(&offset, impossible_count);
      TEST_EQ(offset_vector.o, 0U);
      TEST_EQ(builder.GetSize(), initial_size);
      const auto struct_vector =
          builder.CreateVectorOfStructs(&scalar, impossible_count);
      TEST_EQ(struct_vector.o, 0U);
      TEST_EQ(builder.GetSize(), initial_size);
    }
#endif
    TEST_ASSERT(bounded::ArrayView<const int>().IsValid());
    const int64_t enum_values[] = {-9, 17, 42};
    TEST_EQ(LookupEnum(17, enum_values, 3), 1);
    TEST_EQ(LookupEnum(21, enum_values, 3), -1);
    const char* const enum_names[] = {"minus-nine", "seventeen", "forty-two"};
    TypeTable enum_table = {};
    enum_table.st = ST_TABLE;
    enum_table.num_elems = 3;
    enum_table.values = enum_values;
    enum_table.names = enum_names;
    TEST_EQ_STR("seventeen", EnumName<int64_t>(17, &enum_table));
    TEST_EQ(EnumName<int64_t>(21, &enum_table) == nullptr, true);
    const int64_t struct_values[] = {0, 4, 12};
    TypeTable struct_table = {};
    struct_table.st = ST_STRUCT;
    struct_table.num_elems = 2;
    struct_table.values = struct_values;
    TEST_EQ(InlineSize(ET_SEQUENCE, &struct_table), 12U);
    {
      TypeCode field_types[2] = {};
      field_types[0].base_type = ET_UINT;
      field_types[0].sequence_ref = -1;
      field_types[1].base_type = ET_UINT;
      field_types[1].sequence_ref = -1;
      const int64_t field_offsets[] = {0, 4, 8};
      TypeTable iteration_table = {};
      iteration_table.st = ST_STRUCT;
      iteration_table.num_elems = 2;
      iteration_table.type_codes = field_types;
      iteration_table.values = field_offsets;
      const uint32_t field_values[] = {31, 47};
      struct CountingVisitor : public IterationVisitor {
        size_t starts = 0;
        size_t ends = 0;
        size_t fields = 0;
        uint32_t sum = 0;
        void StartSequence() override { ++starts; }
        void EndSequence() override { ++ends; }
        void Field(size_t, size_t, ElementaryType, bool, const TypeTable*,
                   const char*, const uint8_t*) override {
          ++fields;
        }
        void UInt(uint32_t value, const char*) override { sum += value; }
      } visitor;
      IterateObject(reinterpret_cast<const uint8_t*>(field_values),
                    &iteration_table, &visitor);
      TEST_EQ(visitor.starts, 1U);
      TEST_EQ(visitor.ends, 1U);
      TEST_EQ(visitor.fields, 2U);
      TEST_EQ(visitor.sum, 78U);
    }
#if defined(NDEBUG)
    TypeTable invalid_struct_table = {};
    invalid_struct_table.st = ST_STRUCT;
    invalid_struct_table.num_elems = (std::numeric_limits<size_t>::max)();
    invalid_struct_table.values = struct_values;
    TEST_EQ(InlineSize(ET_SEQUENCE, &invalid_struct_table), 1U);
#endif
    TEST_EQ(LookupEnum(21, static_cast<const int64_t*>(nullptr), 0), 21);
    const size_t impossible_enum_count =
        (std::numeric_limits<size_t>::max)() / sizeof(int64_t) + 1;
    TEST_EQ(LookupEnum(21, static_cast<const int64_t*>(nullptr),
                       impossible_enum_count),
            21);
    TEST_EQ(LookupEnum(17, enum_values, impossible_enum_count), -1);
    const Offset<uint32_t> stored_offset(0x12345678U);
    const bounded::BufferView object_bytes(
        reinterpret_cast<const uint8_t*>(&stored_offset),
        sizeof(stored_offset));
    Offset<uint32_t> copied_offset;
    TEST_ASSERT(object_bytes.ReadObjectRepresentation(0, copied_offset));
    TEST_EQ(copied_offset.o, stored_offset.o);
    TEST_ASSERT(!object_bytes.ReadObjectRepresentation(1, copied_offset));
    int mutable_values[] = {3, 5};
    const bounded::ArrayView<int> mutable_array(mutable_values, 2);
    int* mutable_element = nullptr;
    TEST_ASSERT(mutable_array.Get(1, mutable_element));
    *mutable_element = 13;
    TEST_EQ(mutable_values[1], 13);
    int transformed_values[] = {0, 0};
    const bounded::ArrayView<int> transformed(transformed_values, 2);
    TEST_ASSERT(array.TransformTo(
        transformed,
        [](const int& source, int& destination) { destination = source * 2; }));
    TEST_EQ(transformed_values[0], 14);
    TEST_EQ(transformed_values[1], 22);
    size_t visited = 0;
    TEST_ASSERT(mutable_array.ForEach([&visited](size_t index, int* value) {
      *value = static_cast<int>(index + 20);
      ++visited;
    }));
    TEST_EQ(visited, 2U);
    TEST_EQ(mutable_values[0], 20);
    TEST_EQ(mutable_values[1], 21);
    TEST_ASSERT(!array.TransformTo(
        bounded::ArrayView<int>(transformed_values, 1),
        [](const int& source, int& destination) { destination = source; }));
  }
  {
    const uint8_t span_bytes[] = {4, 9};
    const span<const uint8_t> input(span_bytes, sizeof(span_bytes));
    const uint8_t* element = nullptr;
    TEST_ASSERT(TryGetSpanElement(input, 1, element));
    TEST_EQ(*element, 9);
    TEST_ASSERT(!TryGetSpanElement(input, input.size(), element));
    TEST_ASSERT(element == nullptr);
  }
#if defined(__LP64__) || defined(_WIN64)
  TEST_EQ(sizeof(bounded::FlexMapView), 48U);
#endif
  {
    bounded::FlexBufferView default_flex_view;
    TEST_ASSERT(!default_flex_view.IsValid());
    // The legacy Reference default represents Null; retain that observable
    // behavior for an uninitialized view.
    TEST_ASSERT(default_flex_view.IsNull());
  }
  {
    const bounded::MutableBufferView empty_output;
    const bounded::BufferView empty_source;
    TEST_ASSERT(empty_output.CopyFrom(0, empty_source, 0, 0));
    uint8_t writable_bytes[4] = {0, 0, 0, 0};
    const bounded::MutableBufferView writable(writable_bytes,
                                              sizeof(writable_bytes));
    TEST_ASSERT(writable.Write(1, static_cast<uint16_t>(0x1234)));
    uint8_t* writable_span = nullptr;
    TEST_ASSERT(writable.GetSpan(1, 2, writable_span));
    TEST_ASSERT(writable_span == &writable_bytes[1]);
    uint8_t* unchanged_span = writable_span;
    TEST_ASSERT(!writable.GetSpan(3, 2, writable_span));
    TEST_ASSERT(writable_span == unchanged_span);
    bounded::BufferView written(writable_bytes, sizeof(writable_bytes));
    uint16_t decoded = 0;
    TEST_ASSERT(written.Read(1, decoded));
    TEST_EQ(decoded, 0x1234);
    const uint8_t trailer_bytes[] = {0x34, 0x12};
    bounded::BufferView trailer(trailer_bytes, sizeof(trailer_bytes));
    uint16_t trailer_value = 0;
    TEST_ASSERT(trailer.ReadFromEnd(trailer_value));
    TEST_EQ(trailer_value, 0x1234);
    TEST_ASSERT(
        !bounded::BufferView(trailer_bytes, 1).ReadFromEnd(trailer_value));
    TEST_EQ(trailer_value, 0x1234);
    TEST_ASSERT(!bounded::BufferView(nullptr, sizeof(trailer_bytes))
                     .ReadFromEnd(trailer_value));
    TEST_EQ(trailer_value, 0x1234);
    const uint8_t before_failed_write[4] = {
        writable_bytes[0], writable_bytes[1], writable_bytes[2],
        writable_bytes[3]};
    TEST_ASSERT(!writable.Write(3, static_cast<uint16_t>(0x5678)));
    for (size_t i = 0; i < sizeof(writable_bytes); ++i) {
      TEST_EQ(writable_bytes[i], before_failed_write[i]);
    }
    const uint8_t copy_source_bytes[] = {9, 8, 7};
    const bounded::BufferView copy_source(copy_source_bytes,
                                          sizeof(copy_source_bytes));
    TEST_ASSERT(
        writable.CopyFrom(0, copy_source, 0, sizeof(copy_source_bytes)));
    const uint8_t before_failed_copy[4] = {writable_bytes[0], writable_bytes[1],
                                           writable_bytes[2],
                                           writable_bytes[3]};
    TEST_ASSERT(
        !writable.CopyFrom(2, copy_source, 0, sizeof(copy_source_bytes)));
    TEST_ASSERT(!writable.CopyFrom(0, copy_source, 2, 2));
    for (size_t i = 0; i < sizeof(writable_bytes); ++i) {
      TEST_EQ(writable_bytes[i], before_failed_copy[i]);
    }
    uint8_t overlap_bytes[] = {1, 2, 3, 4};
    const bounded::BufferView overlapping_source(overlap_bytes,
                                                 sizeof(overlap_bytes));
    const bounded::MutableBufferView overlapping_output(overlap_bytes,
                                                        sizeof(overlap_bytes));
    TEST_ASSERT(overlapping_output.CopyFrom(1, overlapping_source, 0, 3));
    TEST_EQ(overlap_bytes[0], 1);
    TEST_EQ(overlap_bytes[1], 1);
    TEST_EQ(overlap_bytes[2], 2);
    TEST_EQ(overlap_bytes[3], 3);
    TEST_ASSERT(overlapping_output.CopyFrom(0, overlapping_source, 1, 3));
    TEST_EQ(overlap_bytes[0], 1);
    TEST_EQ(overlap_bytes[1], 2);
    TEST_EQ(overlap_bytes[2], 3);
    TEST_EQ(overlap_bytes[3], 3);
  }
  FlatBufferBuilder builder;
  const auto name = builder.CreateString("bounded");
  const auto inventory = builder.CreateVector<uint8_t>({3, 5, 8, 13});
  const auto child_name = builder.CreateString("child");
  const auto child =
      MyGame::Example::CreateMonster(builder, nullptr, 150, 7, child_name);
  const auto child_two =
      MyGame::Example::CreateMonster(builder, nullptr, 150, 9, child_name);
  const MyGame::Example::Test struct_values[] = {MyGame::Example::Test(12, 3),
                                                 MyGame::Example::Test(34, 5)};
  const auto struct_vector = builder.CreateVectorOfStructs(struct_values, 2);
  const auto string_vector = builder.CreateVector(
      {builder.CreateString("first"), builder.CreateString("second")});
  const auto table_vector = builder.CreateVector({child, child_two});
  const auto root_offset = MyGame::Example::CreateMonster(
      builder, nullptr, 150, 42, name, inventory, MyGame::Example::Color_Blue,
      MyGame::Example::Any_NONE, 0, struct_vector, string_vector, table_vector,
      child);
  MyGame::Example::FinishMonsterBuffer(builder, root_offset);

  const auto* data = builder.GetBufferPointer();
  const auto size = builder.GetSize();
  bounded::BufferView buffer =
      bounded::MakeBufferView(flatbuffers::span<const uint8_t>(data, size));
  bounded::TableView root;
  TEST_ASSERT(buffer.GetRoot(root));

  const bounded::BufferView monster_identifier(
      reinterpret_cast<const uint8_t*>(MyGame::Example::MonsterIdentifier()),
      kFileIdentifierLength);
  TEST_ASSERT(buffer.EqualBytes(sizeof(uoffset_t), monster_identifier, 0,
                                kFileIdentifierLength));
  TEST_ASSERT(
      BufferHasIdentifier(data, size, MyGame::Example::MonsterIdentifier()));
  TEST_ASSERT(
      BufferHasIdentifier(data, size,
                          span<const char>(MyGame::Example::MonsterIdentifier(),
                                           kFileIdentifierLength)));
  TEST_ASSERT(!BufferHasIdentifier(
      data, size,
      span<const char>(MyGame::Example::MonsterIdentifier(),
                       kFileIdentifierLength - 1)));
  const auto* original_root = MyGame::Example::GetMonster(data);
  const auto* original_name = original_root->name();
  Verifier string_vector_verifier(data, size);
  TEST_ASSERT(string_vector_verifier.VerifyVectorOfStrings(
      original_root->testarrayofstring()));
  Verifier table_vector_verifier(data, size);
  size_t original_table_vector_offset = 0;
  TEST_ASSERT(buffer.OffsetOf(
      reinterpret_cast<const uint8_t*>(original_root->testarrayoftables()), 0,
      original_table_vector_offset));
  const uoffset_t first_table_relative = ReadScalar<uoffset_t>(
      data + original_table_vector_offset + sizeof(uoffset_t));
  const uint8_t* first_table_data = nullptr;
  TEST_ASSERT(buffer.GetSpan(
      original_table_vector_offset + sizeof(uoffset_t) + first_table_relative,
      1, first_table_data));
  TEST_ASSERT(first_table_data ==
              reinterpret_cast<const uint8_t*>(
                  original_root->testarrayoftables()->Get(0)));
  Verifier first_table_verifier(data, size);
  TEST_ASSERT(
      original_root->testarrayoftables()->Get(0)->Verify(first_table_verifier));
  TEST_ASSERT(table_vector_verifier.VerifyVectorOfTables(
      original_root->testarrayoftables()));
  Verifier integrated_verifier(data, size);
  TEST_ASSERT(integrated_verifier.VerifyBuffer<MyGame::Example::Monster>(
      MyGame::Example::MonsterIdentifier()));
  uint8_t external_vector_byte = 0;
  TEST_ASSERT(!string_vector_verifier.VerifyVectorOfStrings(
      reinterpret_cast<const Vector<Offset<String>>*>(&external_vector_byte)));
  TEST_ASSERT(!table_vector_verifier.VerifyVectorOfTables(
      reinterpret_cast<const Vector<Offset<MyGame::Example::Monster>>*>(
          &external_vector_byte)));

  size_t string_vector_offset = 0;
  TEST_ASSERT(buffer.OffsetOf(
      reinterpret_cast<const uint8_t*>(original_root->testarrayofstring()), 0,
      string_vector_offset));
  std::vector<uint8_t> malformed_string_vector(data, data + size);
  WriteScalar<uoffset_t>(
      malformed_string_vector.data() + string_vector_offset + sizeof(uoffset_t),
      (std::numeric_limits<uoffset_t>::max)());
  Verifier malformed_string_vector_verifier(malformed_string_vector.data(),
                                            malformed_string_vector.size());
  TEST_ASSERT(!malformed_string_vector_verifier.VerifyVectorOfStrings(
      MyGame::Example::GetMonster(malformed_string_vector.data())
          ->testarrayofstring()));

  size_t table_vector_offset = 0;
  TEST_ASSERT(buffer.OffsetOf(
      reinterpret_cast<const uint8_t*>(original_root->testarrayoftables()), 0,
      table_vector_offset));
  std::vector<uint8_t> malformed_table_vector(data, data + size);
  WriteScalar<uoffset_t>(
      malformed_table_vector.data() + table_vector_offset + sizeof(uoffset_t),
      (std::numeric_limits<uoffset_t>::max)());
  Verifier malformed_table_vector_verifier(malformed_table_vector.data(),
                                           malformed_table_vector.size());
  TEST_ASSERT(!malformed_table_vector_verifier.VerifyVectorOfTables(
      MyGame::Example::GetMonster(malformed_table_vector.data())
          ->testarrayoftables()));

  Verifier string_verifier(data, size);
  TEST_ASSERT(string_verifier.VerifyString(original_name));
  size_t terminator_offset = 0;
  TEST_ASSERT(
      buffer.OffsetOf(reinterpret_cast<const uint8_t*>(original_name->c_str()),
                      original_name->size() + 1, terminator_offset));
  std::vector<uint8_t> malformed_string_buffer(data, data + size);
  malformed_string_buffer[terminator_offset + original_name->size()] = 'x';
  Verifier malformed_string_verifier(malformed_string_buffer.data(),
                                     malformed_string_buffer.size());
  TEST_ASSERT(!malformed_string_verifier.VerifyString(
      MyGame::Example::GetMonster(malformed_string_buffer.data())->name()));
  TEST_ASSERT(
      !BufferHasIdentifier(data, sizeof(uoffset_t) + kFileIdentifierLength - 1,
                           MyGame::Example::MonsterIdentifier()));
  TEST_ASSERT(
      !BufferHasIdentifier(nullptr, 0, MyGame::Example::MonsterIdentifier()));

  // BufferRef already carries the complete allocation length. Its legacy
  // GetRoot API now validates the root table with that extent first, and the
  // additive view accessor keeps the bound available to callers.
  BufferRef<MyGame::Example::Monster> buffer_ref(const_cast<uint8_t*>(data),
                                                 static_cast<uoffset_t>(size));
  bounded::TableView buffer_ref_root;
  TEST_ASSERT(buffer_ref.GetRootView(buffer_ref_root));
  TEST_ASSERT(buffer_ref_root.valid());
  TEST_EQ(buffer_ref.GetRoot(), GetRoot<MyGame::Example::Monster>(data));
  std::vector<uint8_t> malformed_root_header(sizeof(uoffset_t), 0xff);
  BufferRef<MyGame::Example::Monster> malformed_buffer_ref(
      malformed_root_header.data(),
      static_cast<uoffset_t>(malformed_root_header.size()));
  TEST_ASSERT(!malformed_buffer_ref.GetRootView(buffer_ref_root));
  TEST_ASSERT(!buffer_ref_root.valid());
  TEST_NULL(malformed_buffer_ref.GetRoot());

  bounded::BufferView header_view;
  TEST_ASSERT(buffer.Subview(0, sizeof(uoffset_t), header_view));
  TEST_EQ(header_view.size(), sizeof(uoffset_t));
  TEST_ASSERT(!buffer.Subview(size, 1, header_view));
  TEST_ASSERT(!buffer.Subview(size + 1, 0, header_view));

  const uint8_t comparison_bytes[] = {0, 1, 2, 3, 4, 5};
  const uint8_t matching_bytes[] = {2, 3, 4};
  const uint8_t differing_bytes[] = {2, 9, 4};
  const bounded::BufferView comparison_view(comparison_bytes,
                                            sizeof(comparison_bytes));
  TEST_ASSERT(comparison_view.EqualBytes(
      2, bounded::BufferView(matching_bytes, sizeof(matching_bytes)), 0, 3));
  TEST_ASSERT(!comparison_view.EqualBytes(
      2, bounded::BufferView(differing_bytes, sizeof(differing_bytes)), 0, 3));
  TEST_ASSERT(!comparison_view.EqualBytes(
      sizeof(comparison_bytes) - 2,
      bounded::BufferView(matching_bytes, sizeof(matching_bytes)), 0, 3));
  TEST_ASSERT(
      !bounded::BufferView(nullptr, 0)
           .EqualBytes(
               0, bounded::BufferView(matching_bytes, sizeof(matching_bytes)),
               0, 1));

  // The production verifier now maps caller pointers into its known input
  // extent before deriving offsets. Foreign pointers are rejected safely.
  Verifier pointer_verifier(data, size);
  TEST_ASSERT(pointer_verifier.VerifyFromPointer(data, 1));
  uint8_t external_byte = 0;
  TEST_ASSERT(!pointer_verifier.VerifyFromPointer(&external_byte, 1));
  TEST_ASSERT(!pointer_verifier.VerifyField<uint32_t>(&external_byte, 0, 1));
  TEST_ASSERT(!pointer_verifier.VerifyFieldStruct(
      &external_byte, 0, sizeof(uint32_t), alignof(uint32_t)));
  TEST_ASSERT(pointer_verifier.VerifyOffset(
                  data, (std::numeric_limits<voffset_t>::max)()) == 0);

  uint8_t truncated_root_table[FLATBUFFERS_MIN_BUFFER_SIZE] = {};
  WriteScalar<uoffset_t>(truncated_root_table, FLATBUFFERS_MIN_BUFFER_SIZE - 1);
  Verifier truncated_root_table_verifier(truncated_root_table,
                                         sizeof(truncated_root_table));
  TEST_ASSERT(
      !truncated_root_table_verifier.VerifyBuffer<MyGame::Example::Monster>());

  // The signed vtable offset is checked before conversion or offset arithmetic.
  std::vector<uint8_t> extreme_vtable_bytes(data, data + size);
  const auto serialized_root_position =
      static_cast<size_t>(ReadScalar<uoffset_t>(data));
  WriteScalar<soffset_t>(extreme_vtable_bytes.data() + serialized_root_position,
                         std::numeric_limits<soffset_t>::min());
  Verifier malformed_verifier(extreme_vtable_bytes.data(),
                              extreme_vtable_bytes.size());
  TEST_ASSERT(!malformed_verifier.VerifyTableStart(extreme_vtable_bytes.data() +
                                                   serialized_root_position));

  // Negative signed offsets are valid when the vtable follows the table.
  std::vector<uint8_t> forward_vtable(12, 0);
  WriteScalar<uoffset_t>(forward_vtable.data(), 4);
  WriteScalar<soffset_t>(forward_vtable.data() + 4, -4);
  WriteScalar<voffset_t>(forward_vtable.data() + 8, 4);
  WriteScalar<voffset_t>(forward_vtable.data() + 10, 4);
  Verifier forward_vtable_verifier(forward_vtable.data(),
                                   forward_vtable.size());
  TEST_ASSERT(
      forward_vtable_verifier.VerifyTableStart(forward_vtable.data() + 4));

  // A 64-bit size prefix must not wrap when its width is added to the value.
  std::vector<uint8_t> wrapped_size_prefix(20, 0);
  WriteScalar<uoffset64_t>(wrapped_size_prefix.data(),
                           (std::numeric_limits<uoffset64_t>::max)());
  WriteScalar<uoffset_t>(wrapped_size_prefix.data() + 8, 4);
  WriteScalar<soffset_t>(wrapped_size_prefix.data() + 12, -4);
  WriteScalar<voffset_t>(wrapped_size_prefix.data() + 16, 4);
  WriteScalar<voffset_t>(wrapped_size_prefix.data() + 18, 4);
  Verifier size_prefix_verifier(wrapped_size_prefix.data(),
                                wrapped_size_prefix.size());
  TEST_ASSERT(
      (!size_prefix_verifier.VerifySizePrefixedBuffer<BoundedExample::Root,
                                                      uoffset64_t>(nullptr)));

  int16_t hp = 0;
  TEST_ASSERT(root.GetScalar(MyGame::Example::Monster::VT_HP, int16_t(0), hp));
  TEST_EQ(hp, 42);

  bounded::StringView name_view;
  TEST_ASSERT(root.GetString(MyGame::Example::Monster::VT_NAME, name_view));
  TEST_EQ(name_view.size(), 7U);
  char first = 0;
  char last = 0;
  TEST_ASSERT(name_view.Get(0, first));
  TEST_ASSERT(name_view.Get(6, last));
  TEST_EQ(first, 'b');
  TEST_EQ(last, 'd');
  TEST_ASSERT(!name_view.Get(7, last));

  bounded::VectorView<uint8_t> inventory_view;
  TEST_ASSERT(root.GetScalarVector(MyGame::Example::Monster::VT_INVENTORY,
                                   inventory_view));
  TEST_EQ(inventory_view.size(), 4U);
  uint8_t value = 0;
  TEST_ASSERT(inventory_view.Get(2, value));
  TEST_EQ(value, 8);
  size_t visited_values = 0;
  uint8_t visited_value = 0;
  TEST_ASSERT(inventory_view.ForEach([&](size_t index, uint8_t element) {
    if (index == 2) visited_value = element;
    ++visited_values;
    return true;
  }));
  TEST_EQ(visited_values, 4U);
  TEST_EQ(visited_value, 8);
  bounded::BufferView inventory_bytes;
  TEST_ASSERT(inventory_view.GetBufferView(inventory_bytes));
  TEST_EQ(inventory_bytes.size(), inventory_view.size());
  TEST_ASSERT(!inventory_view.Get(4, value));

  const uint8_t invalid_bool_vector[] = {2, 0, 0, 0, 0, 2};
  bounded::VectorView<bool> bool_view;
  TEST_ASSERT((bounded::VectorView<bool>::Create(
      bounded::BufferView(invalid_bool_vector, sizeof(invalid_bool_vector)), 0,
      bool_view)));
  TEST_ASSERT(!bool_view.ForEach([](size_t, bool) { return true; }));

  bounded::TableView child_view;
  TEST_ASSERT(root.GetTable(MyGame::Example::Monster::VT_ENEMY, child_view));
  int16_t child_hp = 0;
  TEST_ASSERT(child_view.GetScalar(MyGame::Example::Monster::VT_HP, int16_t(0),
                                   child_hp));
  TEST_EQ(child_hp, 7);

  bounded::OffsetVectorView<bounded::TableView> table_views;
  TEST_ASSERT(root.GetTableVector(
      MyGame::Example::Monster::VT_TESTARRAYOFTABLES, table_views));
  TEST_EQ(table_views.size(), 2U);
  bounded::TableView second_table;
  TEST_ASSERT(table_views.Get(1, second_table));
  int16_t second_hp = 0;
  TEST_ASSERT(second_table.GetScalar(MyGame::Example::Monster::VT_HP,
                                     int16_t(0), second_hp));
  TEST_EQ(second_hp, 9);
  TEST_ASSERT(!table_views.Get(2, second_table));

  bounded::OffsetVectorView<bounded::StringView> string_views;
  TEST_ASSERT(root.GetStringVector(
      MyGame::Example::Monster::VT_TESTARRAYOFSTRING, string_views));
  TEST_EQ(string_views.size(), 2U);
  bounded::StringView second_string;
  TEST_ASSERT(string_views.Get(1, second_string));
  TEST_EQ(second_string.size(), 6U);
  char second_string_first = 0;
  TEST_ASSERT(second_string.Get(0, second_string_first));
  TEST_EQ(second_string_first, 's');

  bounded::StructVectorView<> struct_views;
  TEST_ASSERT(root.GetStructVector(MyGame::Example::Monster::VT_TEST4,
                                   sizeof(MyGame::Example::Test),
                                   struct_views));
  TEST_EQ(struct_views.size(), 2U);
  bounded::StructView second_struct;
  TEST_ASSERT(struct_views.Get(1, second_struct));
  int16_t struct_a = 0;
  int8_t struct_b = 0;
  TEST_ASSERT(second_struct.GetScalar(0, struct_a));
  TEST_ASSERT(second_struct.GetScalar(2, struct_b));
  TEST_EQ(struct_a, 34);
  TEST_EQ(struct_b, 5);

  bounded::StructView nested_struct;
  TEST_ASSERT(second_struct.GetStruct(2, 2, nested_struct));
  const uint8_t* parent_struct_data = nullptr;
  const uint8_t* nested_struct_data = nullptr;
  TEST_ASSERT(second_struct.GetSpan(parent_struct_data));
  TEST_ASSERT(nested_struct.GetSpan(nested_struct_data));
  TEST_EQ(nested_struct_data, parent_struct_data + 2);
  int8_t nested_value = 0;
  TEST_ASSERT(nested_struct.GetScalar(0, nested_value));
  TEST_EQ(nested_value, 5);
  TEST_ASSERT(!second_struct.GetStruct(3, 2, nested_struct));
  TEST_ASSERT(!second_struct.GetStruct(sizeof(MyGame::Example::Test), 1,
                                       nested_struct));

  // Exercise 64-bit vector lengths and offsets without allocating a huge
  // buffer.
  const uint8_t offset64_buffer[] = {1, 0, 0, 0, 0, 0, 0, 0, 8,   0,   0,   0,
                                     0, 0, 0, 0, 3, 0, 0, 0, '6', '4', '!', 0};
  bounded::OffsetVectorView<bounded::StringView, uoffset64_t> string64_views;
  TEST_ASSERT(
      (bounded::OffsetVectorView<bounded::StringView, uoffset64_t>::Create(
          bounded::BufferView(offset64_buffer, sizeof(offset64_buffer)), 0,
          string64_views)));
  bounded::StringView string64;
  TEST_ASSERT(string64_views.Get(0, string64));
  TEST_EQ(string64.size(), 3U);

  const uint8_t scalar64_buffer[] = {2,  0, 0, 0, 0,  0, 0, 0,
                                     41, 0, 0, 0, 42, 0, 0, 0};
  bounded::VectorView<uint32_t, uoffset64_t> scalar64_views;
  TEST_ASSERT((bounded::VectorView<uint32_t, uoffset64_t>::Create(
      bounded::BufferView(scalar64_buffer, sizeof(scalar64_buffer)), 0,
      scalar64_views)));
  uint32_t scalar64 = 0;
  TEST_ASSERT(scalar64_views.Get(1, scalar64));
  TEST_EQ(scalar64, 42U);

  // Union vectors store a tag vector beside an offset vector. Verify valid
  // table/none entries and reject mismatched tags, counts, and truncated data.
  uint8_t union_bytes[28] = {};
  WriteScalar<uoffset_t>(union_bytes, 2);
  union_bytes[4] = static_cast<uint8_t>(BoundedUnionTag::kTable);
  WriteScalar<uoffset_t>(union_bytes + 8, 2);
  WriteScalar<uoffset_t>(union_bytes + 12, 12);
  WriteScalar<soffset_t>(union_bytes + 20, 4);
  WriteScalar<voffset_t>(union_bytes + 24, 4);
  bounded::BufferView union_buffer(union_bytes, sizeof(union_bytes));
  bounded::UnionVectorView<BoundedUnionTag> union_vector;
  TEST_ASSERT((bounded::UnionVectorView<BoundedUnionTag>::Create(
      union_buffer, 0, 8, union_vector)));
  TEST_EQ(union_vector.size(), 2U);
  bounded::UnionView union_value;
  TEST_ASSERT(union_vector.Get(0, union_value));
  TEST_ASSERT(union_value.has_value());
  TEST_EQ(union_value.type(), 1U);
  bounded::TableView union_table;
  TEST_ASSERT(union_value.AsTable(union_table));
  TEST_ASSERT(union_table.valid());
  TEST_ASSERT(union_vector.Get(1, union_value));
  TEST_ASSERT(!union_value.has_value());
  TEST_ASSERT(!union_vector.Get(2, union_value));

  union_bytes[5] = static_cast<uint8_t>(BoundedUnionTag::kNone);
  WriteScalar<uoffset_t>(union_bytes + 16, 1);
  TEST_ASSERT((bounded::UnionVectorView<BoundedUnionTag>::Create(
      union_buffer, 0, 8, union_vector)));
  TEST_ASSERT(!union_vector.Get(1, union_value));
  WriteScalar<uoffset_t>(union_bytes + 16, 0);
  WriteScalar<uoffset_t>(union_bytes + 8, 1);
  TEST_ASSERT(!(bounded::UnionVectorView<BoundedUnionTag>::Create(
      union_buffer, 0, 8, union_vector)));
  WriteScalar<uoffset_t>(union_bytes + 8, 2);
  TEST_ASSERT(!(bounded::UnionVectorView<BoundedUnionTag>::Create(
      bounded::BufferView(union_bytes, 17), 0, 8, union_vector)));

  // A synthetic table with a 64-bit field offset and 64-bit vector length.
  const uint8_t table_vector64_buffer[] = {
      12, 0, 0, 0, 6, 0, 16, 0, 8, 0, 0, 0, 8, 0, 0,  0, 0, 0, 0,  0, 8, 0,
      0,  0, 0, 0, 0, 0, 2,  0, 0, 0, 0, 0, 0, 0, 41, 0, 0, 0, 42, 0, 0, 0};
  bounded::TableView table_vector64_root;
  TEST_ASSERT(
      bounded::BufferView(table_vector64_buffer, sizeof(table_vector64_buffer))
          .GetRoot(table_vector64_root));
  bounded::VectorView<uint32_t, uoffset64_t> table_vector64;
  TEST_ASSERT(table_vector64_root.GetScalarVector64(4, table_vector64));
  TEST_ASSERT(table_vector64.Get(1, scalar64));
  TEST_EQ(scalar64, 42U);

  // A 32-bit field offset can point to a vector with a 64-bit length prefix.
  const uint8_t table_vector64_count_buffer[] = {
      12, 0, 0, 0, 6, 0, 16, 0, 8, 0, 0, 0, 8, 0, 0,  0, 0, 0, 0,  0, 8, 0,
      0,  0, 0, 0, 0, 0, 2,  0, 0, 0, 0, 0, 0, 0, 41, 0, 0, 0, 42, 0, 0, 0};
  // The offset field contains a 32-bit relative offset in this second layout.
  bounded::TableView table_vector64_count_root;
  TEST_ASSERT(bounded::BufferView(table_vector64_count_buffer,
                                  sizeof(table_vector64_count_buffer))
                  .GetRoot(table_vector64_count_root));
  bounded::VectorView<uint32_t, uoffset64_t> table_vector64_count;
  TEST_ASSERT(
      table_vector64_count_root.GetScalarVector(4, table_vector64_count));
  TEST_ASSERT(table_vector64_count.Get(0, scalar64));
  TEST_EQ(scalar64, 41U);

  bounded::TableView missing_root;
  TEST_ASSERT(
      !bounded::BufferView(data, sizeof(uoffset_t) - 1).GetRoot(missing_root));
  for (size_t truncated_size = 0; truncated_size < size; ++truncated_size) {
    bounded::BufferView truncated(data, truncated_size);
    bounded::TableView maybe_root;
    if (truncated.GetRoot(maybe_root)) {
      int16_t maybe_hp = 0;
      maybe_root.GetScalar(MyGame::Example::Monster::VT_HP, int16_t(0),
                           maybe_hp);
      bounded::StringView maybe_name;
      maybe_root.GetString(MyGame::Example::Monster::VT_NAME, maybe_name);
      bounded::VectorView<uint8_t> maybe_inventory;
      maybe_root.GetScalarVector(MyGame::Example::Monster::VT_INVENTORY,
                                 maybe_inventory);
    }
  }
  TEST_ASSERT(
      !bounded::BufferView(nullptr, sizeof(uoffset_t)).GetRoot(missing_root));
  uint32_t incomplete_scalar = 0;
  TEST_ASSERT(
      !bounded::BufferView(data, sizeof(uint16_t)).Read(0, incomplete_scalar));
  const uint8_t invalid_bool_byte[] = {2};
  bool bounded_bool = false;
  TEST_ASSERT(!bounded::BufferView(invalid_bool_byte, sizeof(invalid_bool_byte))
                   .Read(0, bounded_bool));

  std::vector<uint8_t> malformed_root(data, data + size);
  WriteScalar(malformed_root.data(), (std::numeric_limits<uoffset_t>::max)());
  bounded::TableView rejected_root;
  TEST_ASSERT(!bounded::BufferView(malformed_root.data(), malformed_root.size())
                   .GetRoot(rejected_root));

  std::vector<uint8_t> malformed_vtable(data, data + size);
  const auto root_table_offset = ReadScalar<uoffset_t>(malformed_vtable.data());
  WriteScalar(malformed_vtable.data() + root_table_offset,
              (std::numeric_limits<soffset_t>::max)());
  TEST_ASSERT(
      !bounded::BufferView(malformed_vtable.data(), malformed_vtable.size())
           .GetRoot(rejected_root));

  // A length prefix that exceeds the supplied serialized extent is rejected.
  std::vector<uint8_t> malformed_string(data, data + size);
  const auto* original = MyGame::Example::GetMonster(malformed_string.data());
  const auto string_offset =
      static_cast<size_t>(reinterpret_cast<const uint8_t*>(original->name()) -
                          malformed_string.data());
  WriteScalar(malformed_string.data() + string_offset,
              (std::numeric_limits<uoffset_t>::max)());
  bounded::BufferView string_buffer(malformed_string.data(),
                                    malformed_string.size());
  bounded::TableView string_root;
  TEST_ASSERT(string_buffer.GetRoot(string_root));
  bounded::StringView rejected_string;
  TEST_ASSERT(!string_root.GetString(MyGame::Example::Monster::VT_NAME,
                                     rejected_string));

  std::vector<uint8_t> malformed_vector(data, data + size);
  const auto* original_vector =
      MyGame::Example::GetMonster(malformed_vector.data());
  const auto vector_offset = static_cast<size_t>(
      reinterpret_cast<const uint8_t*>(original_vector->inventory()) -
      malformed_vector.data());
  WriteScalar(malformed_vector.data() + vector_offset,
              (std::numeric_limits<uoffset_t>::max)());
  bounded::BufferView vector_buffer(malformed_vector.data(),
                                    malformed_vector.size());
  bounded::TableView vector_root;
  TEST_ASSERT(vector_buffer.GetRoot(vector_root));
  bounded::VectorView<uint8_t> rejected_vector;
  TEST_ASSERT(!vector_root.GetScalarVector(
      MyGame::Example::Monster::VT_INVENTORY, rejected_vector));

  FlatBufferBuilder size_prefixed_builder;
  const auto size_prefixed_name =
      size_prefixed_builder.CreateString("prefixed");
  const auto size_prefixed_root = MyGame::Example::CreateMonster(
      size_prefixed_builder, nullptr, 150, 100, size_prefixed_name);
  MyGame::Example::FinishSizePrefixedMonsterBuffer(size_prefixed_builder,
                                                   size_prefixed_root);
  bounded::BufferView size_prefixed_buffer(
      size_prefixed_builder.GetBufferPointer(),
      size_prefixed_builder.GetSize());
  bounded::TableView size_prefixed_table;
  TEST_ASSERT(size_prefixed_buffer.GetRoot(size_prefixed_table, true));
  TEST_ASSERT(size_prefixed_buffer.EqualBytes(
      2 * sizeof(uoffset_t), monster_identifier, 0, kFileIdentifierLength));
  TEST_ASSERT(BufferHasIdentifier(size_prefixed_builder.GetBufferPointer(),
                                  size_prefixed_builder.GetSize(),
                                  MyGame::Example::MonsterIdentifier(), true));

  // Appended bytes cannot make an offset outside the declared size-prefix
  // payload valid.
  std::vector<uint8_t> malformed_size_prefix(
      size_prefixed_builder.GetBufferPointer(),
      size_prefixed_builder.GetBufferPointer() +
          size_prefixed_builder.GetSize());
  const auto declared_payload_size =
      ReadScalar<uoffset_t>(malformed_size_prefix.data());
  malformed_size_prefix.resize(malformed_size_prefix.size() + 16, 0);
  WriteScalar(malformed_size_prefix.data() + sizeof(uoffset_t),
              static_cast<uoffset_t>(declared_payload_size + 1));
  bounded::BufferView malformed_size_prefixed_buffer(
      malformed_size_prefix.data(), malformed_size_prefix.size());
  TEST_ASSERT(
      !malformed_size_prefixed_buffer.GetRoot(size_prefixed_table, true));

  flexbuffers::Builder flex_int_builder;
  flex_int_builder.Int(123);
  flex_int_builder.Finish();
  bounded::FlexBufferView flex_int_view;
  std::vector<uint8_t> flex_reuse_tracker;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      flex_int_builder.GetBuffer().data(), flex_int_builder.GetBuffer().size(),
      flex_int_view, &flex_reuse_tracker));
  TEST_EQ(flex_reuse_tracker.size(), flex_int_builder.GetBuffer().size());
  int64_t flex_int = 0;
  TEST_ASSERT(flex_int_view.GetInt(flex_int));
  TEST_EQ(flex_int, 123);
  uint64_t wrong_flex_type = 0;
  TEST_ASSERT(!flex_int_view.GetUInt(wrong_flex_type));
  double wrong_flex_float = 0.0;
  TEST_ASSERT(!flex_int_view.GetDouble(wrong_flex_float));
  bool wrong_flex_bool = false;
  TEST_ASSERT(!flex_int_view.GetBool(wrong_flex_bool));

  flexbuffers::Builder flex_indirect_int_builder;
  flex_indirect_int_builder.IndirectInt(-1234567890123LL);
  flex_indirect_int_builder.Finish();
  bounded::FlexBufferView flex_indirect_int_view;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      flex_indirect_int_builder.GetBuffer().data(),
      flex_indirect_int_builder.GetBuffer().size(), flex_indirect_int_view));
  int64_t flex_indirect_int = 0;
  TEST_ASSERT(flex_indirect_int_view.GetInt(flex_indirect_int));
  TEST_EQ(flex_indirect_int, -1234567890123LL);

  flexbuffers::Builder flex_indirect_uint_builder;
  flex_indirect_uint_builder.IndirectUInt(0xfedcba9876543210ULL);
  flex_indirect_uint_builder.Finish();
  bounded::FlexBufferView flex_indirect_uint_view;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      flex_indirect_uint_builder.GetBuffer().data(),
      flex_indirect_uint_builder.GetBuffer().size(), flex_indirect_uint_view));
  uint64_t flex_indirect_uint = 0;
  TEST_ASSERT(flex_indirect_uint_view.GetUInt(flex_indirect_uint));
  TEST_EQ(flex_indirect_uint, 0xfedcba9876543210ULL);

  flexbuffers::Builder flex_indirect_float_builder;
  flex_indirect_float_builder.IndirectFloat(2.5f);
  flex_indirect_float_builder.Finish();
  bounded::FlexBufferView flex_indirect_float_view;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      flex_indirect_float_builder.GetBuffer().data(),
      flex_indirect_float_builder.GetBuffer().size(),
      flex_indirect_float_view));
  double flex_indirect_float = 0.0;
  TEST_ASSERT(flex_indirect_float_view.GetDouble(flex_indirect_float));
  TEST_EQ(flex_indirect_float, 2.5);

  flexbuffers::Builder flex_bool_builder;
  flex_bool_builder.Bool(true);
  flex_bool_builder.Finish();
  bounded::FlexBufferView flex_bool_view;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      flex_bool_builder.GetBuffer().data(),
      flex_bool_builder.GetBuffer().size(), flex_bool_view));
  bool flex_bool = false;
  TEST_ASSERT(flex_bool_view.GetBool(flex_bool));
  TEST_ASSERT(flex_bool);

  flexbuffers::Builder typed_vector_builder;
  typed_vector_builder.TypedVector([&]() {
    typed_vector_builder.Int(17);
    typed_vector_builder.Int(-9);
    typed_vector_builder.Int(2048);
  });
  typed_vector_builder.Finish();
  bounded::FlexBufferView typed_vector_root;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      typed_vector_builder.GetBuffer().data(),
      typed_vector_builder.GetBuffer().size(), typed_vector_root));
  bounded::FlexTypedVectorView typed_vector;
  TEST_ASSERT(typed_vector_root.GetTypedVector(typed_vector));
  TEST_EQ(typed_vector.size(), 3U);
  int64_t typed_int = 0;
  TEST_ASSERT(typed_vector.GetInt(0, typed_int));
  TEST_EQ(typed_int, 17);
  TEST_ASSERT(typed_vector.GetInt(1, typed_int));
  TEST_EQ(typed_int, -9);
  TEST_ASSERT(typed_vector.GetInt(2, typed_int));
  TEST_EQ(typed_int, 2048);
  TEST_EQ(flexbuffers::GetRoot(typed_vector_builder.GetBuffer())
              .AsTypedVector()[2]
              .AsInt64(),
          typed_int);
  TEST_ASSERT(!typed_vector.GetInt(typed_vector.size(), typed_int));

  const float fixed_vector_values[] = {1.25f, -2.5f, 9.0f};
  flexbuffers::Builder fixed_vector_builder;
  fixed_vector_builder.FixedTypedVector(fixed_vector_values, 3);
  fixed_vector_builder.Finish();
  bounded::FlexBufferView fixed_vector_root;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      fixed_vector_builder.GetBuffer().data(),
      fixed_vector_builder.GetBuffer().size(), fixed_vector_root));
  bounded::FlexTypedVectorView fixed_vector;
  TEST_ASSERT(fixed_vector_root.GetTypedVector(fixed_vector));
  TEST_EQ(fixed_vector.size(), 3U);
  double fixed_value = 0.0;
  TEST_ASSERT(fixed_vector.GetDouble(1, fixed_value));
  TEST_EQ(fixed_value, -2.5);
  TEST_EQ(flexbuffers::GetRoot(fixed_vector_builder.GetBuffer())
              .AsFixedTypedVector()[1]
              .AsDouble(),
          fixed_value);
  TEST_ASSERT(!fixed_vector.GetInt(1, typed_int));

  flexbuffers::Builder typed_bool_builder;
  typed_bool_builder.TypedVector([&]() {
    typed_bool_builder.Bool(true);
    typed_bool_builder.Bool(false);
  });
  typed_bool_builder.Finish();
  bounded::FlexBufferView typed_bool_root;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      typed_bool_builder.GetBuffer().data(),
      typed_bool_builder.GetBuffer().size(), typed_bool_root));
  bounded::FlexTypedVectorView typed_bools;
  TEST_ASSERT(typed_bool_root.GetTypedVector(typed_bools));
  bool typed_bool = false;
  TEST_ASSERT(typed_bools.GetBool(0, typed_bool));
  TEST_ASSERT(typed_bool);
  TEST_EQ(flexbuffers::GetRoot(typed_bool_builder.GetBuffer())
              .AsTypedVector()[0]
              .AsBool(),
          typed_bool);
  TEST_ASSERT(typed_bools.GetBool(1, typed_bool));
  TEST_ASSERT(!typed_bool);

  flexbuffers::Builder typed_uint_builder;
  typed_uint_builder.TypedVector([&]() {
    typed_uint_builder.UInt(0xfedcba9876543210ULL);
    typed_uint_builder.UInt(7);
  });
  typed_uint_builder.Finish();
  bounded::FlexBufferView typed_uint_root;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      typed_uint_builder.GetBuffer().data(),
      typed_uint_builder.GetBuffer().size(), typed_uint_root));
  bounded::FlexTypedVectorView typed_uints;
  TEST_ASSERT(typed_uint_root.GetTypedVector(typed_uints));
  uint64_t typed_uint = 0;
  TEST_ASSERT(typed_uints.GetUInt(0, typed_uint));
  TEST_EQ(typed_uint, 0xfedcba9876543210ULL);
  TEST_EQ(flexbuffers::GetRoot(typed_uint_builder.GetBuffer())
              .AsTypedVector()[0]
              .AsUInt64(),
          typed_uint);
  TEST_ASSERT(typed_uints.GetUInt(1, typed_uint));
  TEST_EQ(typed_uint, 7U);

  const std::string long_typed_key(300, 'k');
  flexbuffers::Builder typed_key_builder;
  typed_key_builder.TypedVector([&]() {
    typed_key_builder.String("short");
    typed_key_builder.String(long_typed_key);
    typed_key_builder.String(std::string("left\0right", 10));
  });
  typed_key_builder.Finish();
  bounded::FlexBufferView typed_key_root;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      typed_key_builder.GetBuffer().data(),
      typed_key_builder.GetBuffer().size(), typed_key_root));
  bounded::FlexTypedVectorView typed_keys;
  TEST_ASSERT(typed_key_root.GetTypedVector(typed_keys));
  bounded::StringView typed_key;
  TEST_ASSERT(typed_keys.GetKey(0, typed_key));
  const char* typed_key_bytes = nullptr;
  size_t typed_key_length = 0;
  TEST_ASSERT(typed_key.GetSpan(typed_key_bytes, typed_key_length));
  TEST_EQ(std::string(typed_key_bytes, typed_key_length), std::string("short"));
  TEST_ASSERT(typed_keys.GetKey(1, typed_key));
  TEST_ASSERT(typed_key.GetSpan(typed_key_bytes, typed_key_length));
  TEST_EQ(typed_key_length, long_typed_key.size());
  TEST_EQ(std::string(typed_key_bytes, typed_key_length), long_typed_key);
  TEST_ASSERT(typed_keys.GetKey(2, typed_key));
  TEST_ASSERT(typed_key.GetSpan(typed_key_bytes, typed_key_length));
  TEST_EQ(std::string(typed_key_bytes, typed_key_length), std::string("left"));
  bounded::FlexValueView unsupported_key_value;
  TEST_ASSERT(!typed_keys.GetValue(0, unsupported_key_value));
  TEST_ASSERT(!typed_keys.GetKey(typed_keys.size(), typed_key));
  auto legacy_typed_keys =
      flexbuffers::GetRoot(typed_key_builder.GetBuffer()).AsTypedVector();
  TEST_EQ(legacy_typed_keys.ElementType(), flexbuffers::FBT_KEY);
  TEST_EQ(std::string(legacy_typed_keys[1].AsKey()), long_typed_key);
  TEST_EQ(std::string(legacy_typed_keys[2].AsKey()), std::string("left"));

  flexbuffers::Builder flex_map_builder;
  const size_t flex_map_start = flex_map_builder.StartMap();
  flex_map_builder.Int("answer", 42);
  flex_map_builder.String("label", "bounded");
  const size_t flex_typed_vector_start =
      flex_map_builder.StartVector("typed_numbers");
  flex_map_builder.Int(31);
  flex_map_builder.Int(-12);
  flex_map_builder.EndVector(flex_typed_vector_start, true, false);
  flex_map_builder.IndirectInt("large", -1234567890123LL);
  flex_map_builder.IndirectUInt("wide", 0xfedcba9876543210ULL);
  flex_map_builder.IndirectFloat("real", 2.5f);
  flex_map_builder.Bool("enabled", true);
  const size_t flex_vector_start = flex_map_builder.StartVector("numbers");
  flex_map_builder.Int(7);
  flex_map_builder.Int(9);
  flex_map_builder.EndVector(flex_vector_start, false, false);
  const size_t flex_words_start = flex_map_builder.StartVector("words");
  flex_map_builder.String("red");
  flex_map_builder.String("blue");
  flex_map_builder.EndVector(flex_words_start, false, false);
  const size_t flex_nested_vector_start =
      flex_map_builder.StartVector("nested_numbers");
  const size_t flex_inner_vector_start = flex_map_builder.StartVector();
  flex_map_builder.Int(3);
  flex_map_builder.Int(5);
  flex_map_builder.EndVector(flex_inner_vector_start, false, false);
  flex_map_builder.EndVector(flex_nested_vector_start, false, false);
  const size_t flex_nested_start = flex_map_builder.StartMap("nested");
  flex_map_builder.Int("value", 11);
  flex_map_builder.EndMap(flex_nested_start);
  const size_t flex_nested_maps_start =
      flex_map_builder.StartVector("nested_maps");
  const size_t flex_inner_map_start = flex_map_builder.StartMap();
  flex_map_builder.Int("value", 13);
  flex_map_builder.EndMap(flex_inner_map_start);
  flex_map_builder.EndVector(flex_nested_maps_start, false, false);
  flex_map_builder.EndMap(flex_map_start);
  flex_map_builder.Finish();
  bounded::FlexBufferView flex_map_root;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      flex_map_builder.GetBuffer().data(), flex_map_builder.GetBuffer().size(),
      flex_map_root));
  bounded::FlexMapView flex_map;
  TEST_ASSERT(flex_map_root.GetMap(flex_map));
  TEST_EQ(flex_map.size(), 12U);
  const auto legacy_flex_map =
      flexbuffers::GetRoot(flex_map_builder.GetBuffer().data(),
                           flex_map_builder.GetBuffer().size())
          .AsMap();
  for (size_t map_index = 0; map_index < flex_map.size(); ++map_index) {
    bounded::StringView bounded_key;
    bounded::FlexValueView bounded_value;
    TEST_ASSERT(flex_map.GetKey(map_index, bounded_key));
    TEST_ASSERT(flex_map.GetValue(map_index, bounded_value));
    const char* key_bytes = nullptr;
    size_t key_length = 0;
    TEST_ASSERT(bounded_key.GetSpan(key_bytes, key_length));
    TEST_ASSERT(key_bytes == legacy_flex_map.Keys()[map_index].AsKey());
    TEST_EQ(std::string(key_bytes, key_length),
            std::string(legacy_flex_map.Keys()[map_index].AsKey()));
    if (std::string(key_bytes, key_length) == "answer") {
      bounded::FlexValueView looked_up_value;
      TEST_ASSERT(flex_map.GetValue(bounded_key, looked_up_value));
      int64_t looked_up_integer = 0;
      TEST_ASSERT(looked_up_value.GetInt(looked_up_integer));
      TEST_EQ(looked_up_integer, 42);
    }
    if (std::string(key_bytes, key_length) == "typed_numbers") {
      bounded::FlexTypedVectorView nested_typed_vector;
      TEST_ASSERT(bounded_value.GetTypedVector(nested_typed_vector));
      TEST_EQ(nested_typed_vector.size(), 2U);
      int64_t nested_typed_value = 0;
      TEST_ASSERT(nested_typed_vector.GetInt(0, nested_typed_value));
      TEST_EQ(nested_typed_value, 31);
      TEST_ASSERT(nested_typed_vector.GetInt(1, nested_typed_value));
      TEST_EQ(nested_typed_value, -12);
    }
  }
  bounded::StringView out_of_range_key;
  bounded::FlexValueView out_of_range_value;
  TEST_ASSERT(!flex_map.GetKey(flex_map.size(), out_of_range_key));
  TEST_ASSERT(!flex_map.GetValue(flex_map.size(), out_of_range_value));
  std::string legacy_flex_text;
  flexbuffers::GetRoot(flex_map_builder.GetBuffer().data(),
                       flex_map_builder.GetBuffer().size())
      .ToString(true, true, legacy_flex_text);
  std::string bounded_flex_text;
  TEST_ASSERT(flex_map_root.ToString(true, true, bounded_flex_text));
  TEST_EQ(bounded_flex_text, legacy_flex_text);
  TEST_ASSERT(flex_map.GetInt("answer", flex_int));
  TEST_EQ(flex_int, 42);
  TEST_ASSERT(flex_map.GetInt("large", flex_int));
  TEST_EQ(flex_int, -1234567890123LL);
  uint64_t flex_map_uint = 0;
  TEST_ASSERT(flex_map.GetUInt("wide", flex_map_uint));
  TEST_EQ(flex_map_uint, 0xfedcba9876543210ULL);
  double flex_map_double = 0.0;
  TEST_ASSERT(flex_map.GetDouble("real", flex_map_double));
  TEST_EQ(flex_map_double, 2.5);
  bool flex_map_bool = false;
  TEST_ASSERT(flex_map.GetBool("enabled", flex_map_bool));
  TEST_ASSERT(flex_map_bool);
  TEST_ASSERT(!flex_map.GetInt("absent", flex_int));
  {
    const char embedded_nul_query[] = {'a', 'n', 's', 'w', 'e', 'r', '\0', 'x'};
    flexbuffers::Builder query_builder;
    query_builder.String(embedded_nul_query, sizeof(embedded_nul_query));
    query_builder.Finish();
    bounded::FlexBufferView query_root;
    TEST_ASSERT(bounded::FlexBufferView::Create(
        query_builder.GetBuffer().data(), query_builder.GetBuffer().size(),
        query_root));
    bounded::StringView query;
    TEST_ASSERT(query_root.GetString(query));
    bounded::FlexValueView ignored_value;
    TEST_ASSERT(!flex_map.GetValue(query, ignored_value));
  }
  {
    flexbuffers::Builder longer_query_builder;
    longer_query_builder.String("answer-more");
    longer_query_builder.Finish();
    bounded::FlexBufferView query_root;
    TEST_ASSERT(bounded::FlexBufferView::Create(
        longer_query_builder.GetBuffer().data(),
        longer_query_builder.GetBuffer().size(), query_root));
    bounded::StringView query;
    TEST_ASSERT(query_root.GetString(query));
    bounded::FlexValueView ignored_value;
    TEST_ASSERT(!flex_map.GetValue(query, ignored_value));
  }
  TEST_ASSERT(flex_map.GetInt(std::string("answer\0suffix", 13), flex_int));
  TEST_EQ(flex_int, 42);
  TEST_ASSERT(!flex_map.GetBool("answer", bounded_bool));
  bounded::StringView flex_map_string;
  TEST_ASSERT(flex_map.GetString("label", flex_map_string));
  TEST_EQ(flex_map_string.size(), 7U);
  TEST_ASSERT(!flex_map.GetString("missing", flex_map_string));
  TEST_EQ(flex_map_string.size(), 0U);
  TEST_ASSERT(!flex_map_root.GetString(flex_map_string));
  TEST_EQ(flex_map_string.size(), 0U);
  TEST_ASSERT(flex_map.GetVectorInt("numbers", 1, flex_int));
  TEST_EQ(flex_int, 9);
  TEST_ASSERT(!flex_map.GetVectorInt("numbers", 2, flex_int));
  bounded::FlexVectorView flex_numbers;
  TEST_ASSERT(flex_map.GetVector("numbers", flex_numbers));
  TEST_EQ(flex_numbers.size(), 2U);
  TEST_ASSERT(flex_numbers.GetInt(0, flex_int));
  TEST_EQ(flex_int, 7);
  bounded::FlexValueView bounded_number_value;
  TEST_ASSERT(flex_numbers.GetValue(0, bounded_number_value));
  int64_t bounded_number = 0;
  TEST_ASSERT(bounded_number_value.GetInt(bounded_number));
  TEST_EQ(bounded_number, 7);
  TEST_ASSERT(
      !flex_numbers.GetValue(flex_numbers.size(), bounded_number_value));
  double wrong_flex_double = 0;
  TEST_ASSERT(!flex_numbers.GetDouble(0, wrong_flex_double));
  TEST_ASSERT(!flex_numbers.GetInt(2, flex_int));
  bounded::FlexVectorView flex_words;
  TEST_ASSERT(flex_map.GetVector("words", flex_words));
  bounded::StringView flex_word;
  TEST_ASSERT(flex_words.GetString(1, flex_word));
  TEST_EQ(flex_word.size(), 4U);
  TEST_ASSERT(flex_word.Get(0, last));
  TEST_EQ(last, 'b');
  TEST_ASSERT(!flex_words.GetString(2, flex_word));
  TEST_EQ(flex_word.size(), 0U);
  bounded::FlexValueView string_value_view;
  TEST_ASSERT(flex_words.GetValue(1, string_value_view));
  TEST_ASSERT(string_value_view.GetString(flex_word));
  TEST_ASSERT(!string_value_view.GetKey(flex_word));
  TEST_EQ(flex_word.size(), 0U);
  TEST_ASSERT(string_value_view.GetString(flex_word));
  TEST_ASSERT(!string_value_view.GetBlob(flex_word));
  TEST_EQ(flex_word.size(), 0U);
  TEST_ASSERT(!flex_map.GetVector("nested", flex_numbers));
  TEST_EQ(flex_numbers.size(), 0U);
  bounded::FlexVectorView flex_nested_numbers;
  TEST_ASSERT(flex_map.GetVector("nested_numbers", flex_nested_numbers));
  bounded::FlexVectorView flex_inner_numbers;
  TEST_ASSERT(flex_nested_numbers.GetVector(0, flex_inner_numbers));
  TEST_EQ(flex_inner_numbers.size(), 2U);
  TEST_ASSERT(flex_inner_numbers.GetInt(1, flex_int));
  TEST_EQ(flex_int, 5);
  TEST_ASSERT(!flex_nested_numbers.GetVector(1, flex_inner_numbers));
  TEST_EQ(flex_inner_numbers.size(), 0U);
  bounded::FlexMapView flex_nested_map;
  TEST_ASSERT(flex_map.GetMap("nested", flex_nested_map));
  TEST_ASSERT(flex_nested_map.GetInt("value", flex_int));
  TEST_EQ(flex_int, 11);
  bounded::FlexVectorView flex_nested_maps;
  TEST_ASSERT(flex_map.GetVector("nested_maps", flex_nested_maps));
  bounded::FlexMapView flex_inner_map;
  TEST_ASSERT(flex_nested_maps.GetMap(0, flex_inner_map));
  TEST_ASSERT(flex_inner_map.GetInt("value", flex_int));
  TEST_EQ(flex_int, 13);
  TEST_ASSERT(!flex_nested_maps.GetMap(1, flex_inner_map));
  TEST_EQ(flex_inner_map.size(), 0U);
  TEST_ASSERT(!flex_map.GetMap("answer", flex_nested_map));
  TEST_EQ(flex_nested_map.size(), 0U);
  TEST_ASSERT(!flex_int_view.GetMap(flex_map));
  TEST_EQ(flex_map.size(), 0U);
  const auto& flex_map_bytes = flex_map_builder.GetBuffer();
  for (size_t truncated_size = 0; truncated_size < flex_map_bytes.size();
       ++truncated_size) {
    bounded::FlexBufferView truncated_map_root;
    if (bounded::FlexBufferView::Create(flex_map_bytes.data(), truncated_size,
                                        truncated_map_root)) {
      bounded::FlexMapView truncated_map;
      if (truncated_map_root.GetMap(truncated_map)) {
        int64_t ignored_value = 0;
        truncated_map.GetInt("answer", ignored_value);
        truncated_map.GetVectorInt("numbers", 0, ignored_value);
      }
    }
  }
  TEST_ASSERT(!bounded::FlexBufferView::Create(
      flex_map_bytes.data(), flex_map_bytes.size() - 1, flex_map_root));

  flexbuffers::Builder empty_flex_map_builder;
  const size_t empty_flex_map_start = empty_flex_map_builder.StartMap();
  empty_flex_map_builder.EndMap(empty_flex_map_start);
  empty_flex_map_builder.Finish();
  bounded::FlexBufferView empty_flex_map_root;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      empty_flex_map_builder.GetBuffer().data(),
      empty_flex_map_builder.GetBuffer().size(), empty_flex_map_root));
  bounded::FlexMapView empty_flex_map;
  TEST_ASSERT(empty_flex_map_root.GetMap(empty_flex_map));
  TEST_ASSERT(empty_flex_map.empty());
  TEST_ASSERT(flex_map_root.IsNull());

  flexbuffers::Builder flex_string_builder;
  flex_string_builder.String("view");
  flex_string_builder.Finish();
  bounded::FlexBufferView flex_string_view;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      flex_string_builder.GetBuffer().data(),
      flex_string_builder.GetBuffer().size(), flex_string_view));
  TEST_ASSERT(flex_string_view.IsValid());
  bounded::StringView flex_string;
  TEST_ASSERT(flex_string_view.GetString(flex_string));
  TEST_EQ(flex_string.size(), 4U);
  TEST_ASSERT(flex_string.Get(3, last));
  TEST_EQ(last, 'w');
  TEST_ASSERT(!flex_string.Get(4, last));
  int64_t wrong_flex_string_int = 99;
  TEST_ASSERT(!flex_string_view.GetInt(wrong_flex_string_int));
  TEST_EQ(wrong_flex_string_int, 99);

  TEST_ASSERT(!flex_string_view.GetIntFromString(wrong_flex_string_int));
  TEST_EQ(wrong_flex_string_int, 99);

  flexbuffers::Builder numeric_string_builder;
  numeric_string_builder.String("-42");
  numeric_string_builder.Finish();
  bounded::FlexBufferView numeric_string_root;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      numeric_string_builder.GetBuffer().data(),
      numeric_string_builder.GetBuffer().size(), numeric_string_root));
  int64_t parsed_string_integer = 99;
  TEST_ASSERT(numeric_string_root.GetIntFromString(parsed_string_integer));
  TEST_EQ(parsed_string_integer, -42);
  const std::string numeric_uint_string("18446744073709551615");
  flexbuffers::Builder numeric_uint_string_builder;
  numeric_uint_string_builder.String(numeric_uint_string);
  numeric_uint_string_builder.Finish();
  bounded::FlexBufferView numeric_uint_string_root;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      numeric_uint_string_builder.GetBuffer().data(),
      numeric_uint_string_builder.GetBuffer().size(),
      numeric_uint_string_root));
  uint64_t parsed_string_uint = 0;
  TEST_ASSERT(numeric_uint_string_root.GetUIntFromString(parsed_string_uint));
  TEST_EQ(parsed_string_uint, (flatbuffers::numeric_limits<uint64_t>::max)());

  const std::string long_flex_string_value(300, 'x');
  flexbuffers::Builder long_flex_string_builder;
  long_flex_string_builder.String(long_flex_string_value);
  long_flex_string_builder.Finish();
  bounded::FlexBufferView long_flex_string_root;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      long_flex_string_builder.GetBuffer().data(),
      long_flex_string_builder.GetBuffer().size(), long_flex_string_root));
  bounded::StringView long_flex_string;
  TEST_ASSERT(long_flex_string_root.GetString(long_flex_string));
  TEST_EQ(long_flex_string.size(), long_flex_string_value.size());
  TEST_ASSERT(long_flex_string.Get(299, last));
  TEST_EQ(last, 'x');

  flexbuffers::Builder flex_vector_builder;
  flex_vector_builder.Vector([&]() {
    flex_vector_builder.Int(2);
    flex_vector_builder.Int(4);
    flex_vector_builder.Int(6);
  });
  flex_vector_builder.Finish();
  bounded::FlexBufferView flex_vector_view;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      flex_vector_builder.GetBuffer().data(),
      flex_vector_builder.GetBuffer().size(), flex_vector_view));
  TEST_ASSERT(flex_vector_view.IsValid());
  size_t flex_vector_size = 0;
  TEST_ASSERT(flex_vector_view.GetVectorSize(flex_vector_size));
  TEST_EQ(flex_vector_size, 3U);
  int64_t flex_element = 0;
  TEST_ASSERT(flex_vector_view.GetVectorInt(1, flex_element));
  TEST_EQ(flex_element, 4);
  TEST_ASSERT(!flex_vector_view.GetVectorInt(3, flex_element));
  bounded::FlexVectorView flex_vector_elements;
  TEST_ASSERT(flex_vector_view.GetVector(flex_vector_elements));
  TEST_EQ(flex_vector_elements.size(), 3U);
  TEST_ASSERT(flex_vector_elements.GetInt(2, flex_element));
  TEST_EQ(flex_element, 6);

  flexbuffers::Builder flex_numeric_vector_builder;
  flex_numeric_vector_builder.Vector([&]() {
    flex_numeric_vector_builder.IndirectInt(-1234567890123LL);
    flex_numeric_vector_builder.IndirectUInt(0xfedcba9876543210ULL);
    flex_numeric_vector_builder.IndirectFloat(2.5);
    flex_numeric_vector_builder.Bool(true);
  });
  flex_numeric_vector_builder.Finish();
  bounded::FlexBufferView flex_numeric_vector_root;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      flex_numeric_vector_builder.GetBuffer().data(),
      flex_numeric_vector_builder.GetBuffer().size(),
      flex_numeric_vector_root));
  bounded::FlexVectorView flex_numeric_vector;
  TEST_ASSERT(flex_numeric_vector_root.GetVector(flex_numeric_vector));
  TEST_EQ(flex_numeric_vector.size(), 4U);
  TEST_ASSERT(flex_numeric_vector.GetInt(0, flex_element));
  TEST_EQ(flex_element, -1234567890123LL);
  uint64_t flex_vector_uint = 0;
  TEST_ASSERT(flex_numeric_vector.GetUInt(1, flex_vector_uint));
  TEST_EQ(flex_vector_uint, 0xfedcba9876543210ULL);
  double flex_vector_double = 0.0;
  TEST_ASSERT(flex_numeric_vector.GetDouble(2, flex_vector_double));
  TEST_EQ(flex_vector_double, 2.5);
  bool flex_vector_bool = false;
  TEST_ASSERT(flex_numeric_vector.GetBool(3, flex_vector_bool));
  TEST_ASSERT(flex_vector_bool);
  TEST_ASSERT(!flex_numeric_vector.GetInt(3, flex_element));

  flexbuffers::Builder flex_empty_string_vector_builder;
  flex_empty_string_vector_builder.Vector(
      [&]() { flex_empty_string_vector_builder.String(""); });
  flex_empty_string_vector_builder.Finish();
  bounded::FlexBufferView flex_empty_string_vector_root;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      flex_empty_string_vector_builder.GetBuffer().data(),
      flex_empty_string_vector_builder.GetBuffer().size(),
      flex_empty_string_vector_root));
  bounded::FlexVectorView flex_empty_string_vector;
  TEST_ASSERT(
      flex_empty_string_vector_root.GetVector(flex_empty_string_vector));
  bounded::StringView flex_empty_string;
  TEST_ASSERT(flex_empty_string_vector.GetString(0, flex_empty_string));
  TEST_EQ(flex_empty_string.size(), 0U);

  const auto& flex_vector_bytes = flex_vector_builder.GetBuffer();
  for (size_t truncated_size = 0; truncated_size < flex_vector_bytes.size();
       ++truncated_size) {
    bounded::FlexBufferView truncated_view;
    if (bounded::FlexBufferView::Create(flex_vector_bytes.data(),
                                        truncated_size, truncated_view)) {
      int64_t maybe_element = 0;
      truncated_view.GetVectorInt(0, maybe_element);
    }
  }
  FuzzBoundedFlexBuffer(flex_vector_bytes.data(), flex_vector_bytes.size());
  // Preserve the legacy verifier's conservative rejection when a fixed-width
  // vector would occupy the complete input extent.
  const uint8_t exact_extent_fixed_vector[] = {0, 0x4c, 1};
  bounded::FlexBufferView exact_extent_view;
  TEST_ASSERT(!flexbuffers::VerifyBuffer(exact_extent_fixed_vector,
                                         sizeof(exact_extent_fixed_vector)));
  TEST_ASSERT(!bounded::FlexBufferView::Create(
      exact_extent_fixed_vector, sizeof(exact_extent_fixed_vector),
      exact_extent_view));

  // FBT_KEY is NUL-terminated variable data; its packed byte width is not an
  // extent requirement for an empty root key near the end of the buffer.
  const uint8_t root_key_with_narrow_tail[] = {
      'a', 'b', 'c', 0, 4, 0x13, 1,
  };
  bounded::FlexBufferView root_key_view;
  TEST_ASSERT(flexbuffers::VerifyBuffer(root_key_with_narrow_tail,
                                        sizeof(root_key_with_narrow_tail)));
  TEST_ASSERT(bounded::FlexBufferView::Create(root_key_with_narrow_tail,
                                              sizeof(root_key_with_narrow_tail),
                                              root_key_view));

  uint32_t fuzz_state = 0x9314a55aU;
  uint8_t random_bytes[64];
  for (size_t trial = 0; trial < 512; ++trial) {
    fuzz_state = fuzz_state * 1664525U + 1013904223U;
    const size_t random_size = fuzz_state % (sizeof(random_bytes) + 1);
    for (size_t i = 0; i < random_size; ++i) {
      fuzz_state = fuzz_state * 1664525U + 1013904223U;
      random_bytes[i] = static_cast<uint8_t>(fuzz_state >> 24);
    }
    FuzzBoundedFlexBuffer(random_bytes, random_size);
  }
  std::vector<uint8_t> mutated_flex_bytes(flex_vector_bytes);
  for (size_t trial = 0; trial < 128; ++trial) {
    fuzz_state = fuzz_state * 1664525U + 1013904223U;
    const size_t mutations = 1 + fuzz_state % 4;
    size_t positions[4];
    uint8_t original[4];
    for (size_t i = 0; i < mutations; ++i) {
      fuzz_state = fuzz_state * 1664525U + 1013904223U;
      positions[i] = fuzz_state % mutated_flex_bytes.size();
      original[i] = mutated_flex_bytes[positions[i]];
      mutated_flex_bytes[positions[i]] ^=
          static_cast<uint8_t>(1U << (i + trial % 8));
    }
    FuzzBoundedFlexBuffer(mutated_flex_bytes.data(), mutated_flex_bytes.size());
    for (size_t i = mutations; i > 0; --i) {
      mutated_flex_bytes[positions[i - 1]] = original[i - 1];
    }
  }
  TEST_ASSERT(!bounded::FlexBufferView::Create(
      flex_vector_builder.GetBuffer().data(),
      flex_vector_builder.GetBuffer().size() - 1, flex_vector_view));
  TEST_ASSERT(!flex_vector_view.IsValid());
  std::string invalid_flex_text;
  TEST_ASSERT(!flex_vector_view.ToString(true, true, invalid_flex_text));

  // Exercise the opt-in schema-typed wrapper generated by flatc --gen-bounded.
  FlatBufferBuilder64 generated_builder;
  const auto generated_child =
      BoundedExample::CreateChild(generated_builder, 81);
  const auto generated_child2 =
      BoundedExample::CreateChild(generated_builder, 82);
  const auto generated_other_text = generated_builder.CreateString("other");
  const auto generated_other =
      BoundedExample::CreateOther(generated_builder, generated_other_text);
  const auto generated_children =
      generated_builder.CreateVector({generated_child, generated_child2});
  const auto generated_labels =
      generated_builder.CreateVector({generated_builder.CreateString("red"),
                                      generated_builder.CreateString("blue")});
  const auto generated_name = generated_builder.CreateString("typed");
  const auto generated_samples =
      generated_builder.CreateVector<int16_t>({4, 8});
  const BoundedExample::Point generated_point(15, 6);
  const BoundedExample::Point generated_points[] = {
      BoundedExample::Point(21, 7), BoundedExample::Point(34, 9)};
  const BoundedExample::Segment generated_segment(generated_point,
                                                  BoundedExample::Point(16, 7));
  const auto generated_point_vector =
      generated_builder.CreateVectorOfStructs(generated_points, 2);
  const std::vector<uint8_t> generated_payload_types = {
      static_cast<uint8_t>(BoundedExample::Payload_Child),
      static_cast<uint8_t>(BoundedExample::Payload_Other)};
  const std::vector<Offset<void>> generated_payload_values = {
      generated_child.Union(), generated_other.Union()};
  const auto generated_payload_type_vector =
      generated_builder.CreateVector(generated_payload_types);
  const auto generated_payload_value_vector =
      generated_builder.CreateVector(generated_payload_values);
  flexbuffers::Builder generated_flex_builder;
  generated_flex_builder.Int(123);
  generated_flex_builder.Finish();
  const auto generated_flex =
      generated_builder.CreateVector(generated_flex_builder.GetBuffer());
  const auto generated_root = BoundedExample::CreateRoot(
      generated_builder, 73, BoundedExample::Payload_Child,
      generated_child.Union(), Optional<int32_t>(-9), generated_name,
      generated_samples, generated_child, generated_children, generated_labels,
      &generated_point, generated_point_vector, &generated_segment,
      Offset64<String>(), Offset64<Vector<int16_t>>(),
      Offset64<Vector64<int32_t>>(),
      Offset64<Vector<const BoundedExample::Point*>>(),
      Offset64<Vector64<const BoundedExample::Point*>>(),
      generated_payload_type_vector, generated_payload_value_vector,
      generated_flex);
  BoundedExample::FinishRootBuffer(generated_builder, generated_root);

  BoundedExample::RootBoundedView typed_root;
  TEST_ASSERT(BoundedExample::RootBoundedView::Create(
      bounded::BufferView(generated_builder.GetBufferPointer(),
                          generated_builder.GetSize()),
      typed_root));
  const uint8_t truncated_root[] = {0};
  TEST_ASSERT(!BoundedExample::RootBoundedView::Create(
      bounded::BufferView(truncated_root, sizeof(truncated_root)), typed_root));
  uint32_t invalidated_count = 0;
  TEST_ASSERT(!typed_root.GetCount(invalidated_count));
  TEST_ASSERT(BoundedExample::RootBoundedView::Create(
      bounded::BufferView(generated_builder.GetBufferPointer(),
                          generated_builder.GetSize()),
      typed_root));
  BoundedExample::SegmentBoundedView generated_segment_view;
  TEST_ASSERT(typed_root.GetSegment(generated_segment_view));
  BoundedExample::PointBoundedView generated_segment_start;
  TEST_ASSERT(generated_segment_view.GetStart(generated_segment_start));
  int32_t generated_segment_start_x = 0;
  int16_t generated_segment_start_y = 0;
  TEST_ASSERT(generated_segment_start.GetX(generated_segment_start_x));
  TEST_ASSERT(generated_segment_start.GetY(generated_segment_start_y));
  TEST_EQ(generated_segment_start_x, 15);
  TEST_EQ(generated_segment_start_y, 6);
  bounded::StructView invalid_struct_view;
  TEST_ASSERT(!BoundedExample::PointBoundedView::FromView(
      invalid_struct_view, generated_segment_start));
  TEST_ASSERT(!generated_segment_start.GetX(generated_segment_start_x));
  TEST_ASSERT(generated_segment_view.GetStart(generated_segment_start));
  BoundedExample::PointBoundedView generated_segment_end;
  TEST_ASSERT(generated_segment_view.GetEnd(generated_segment_end));
  int32_t generated_segment_end_x = 0;
  TEST_ASSERT(generated_segment_end.GetX(generated_segment_end_x));
  TEST_EQ(generated_segment_end_x, 16);
  bounded::VectorView<uint8_t> generated_flex_bytes;
  TEST_ASSERT(typed_root.GetFlex(generated_flex_bytes));
  TEST_EQ(generated_flex_bytes.size(),
          generated_flex_builder.GetBuffer().size());
  bounded::FlexBufferView generated_bounded_flex_view;
  TEST_ASSERT(typed_root.GetFlexFlexbuffer(generated_bounded_flex_view));
  TEST_ASSERT(generated_bounded_flex_view.IsValid());
  int64_t generated_bounded_flex_value = 0;
  TEST_ASSERT(generated_bounded_flex_view.GetInt(generated_bounded_flex_value));
  TEST_EQ(generated_bounded_flex_value, 123);

  // The regular generated table offers the bounded operation under
  // --gen-bounded while retaining its legacy Reference API.
  const auto* generated_production_root =
      flatbuffers::GetRoot<BoundedExample::Root>(
          generated_builder.GetBufferPointer());
  bounded::FlexBufferView generated_production_flex_view;
  TEST_ASSERT(generated_production_root->flex_flexbuffer_view(
      generated_production_flex_view));
  int64_t generated_production_flex_value = 0;
  TEST_ASSERT(
      generated_production_flex_view.GetInt(generated_production_flex_value));
  TEST_EQ(generated_production_flex_value, 123);

  FlatBufferBuilder64 nested_payload_builder;
  const auto nested_payload_root =
      BoundedExample::CreateRoot(nested_payload_builder, 991);
  BoundedExample::FinishRootBuffer(nested_payload_builder, nested_payload_root);
  FlatBufferBuilder64 outer_nested_builder;
  const auto nested_payload_bytes = outer_nested_builder.CreateVector(
      nested_payload_builder.GetBufferPointer(),
      nested_payload_builder.GetSize());
  BoundedExample::RootBuilder outer_nested_root_builder(outer_nested_builder);
  outer_nested_root_builder.add_nested_root(nested_payload_bytes);
  const auto outer_nested_root = outer_nested_root_builder.Finish();
  BoundedExample::FinishRootBuffer(outer_nested_builder, outer_nested_root);
  Verifier outer_nested_verifier(outer_nested_builder.GetBufferPointer(),
                                 outer_nested_builder.GetSize());
  TEST_ASSERT(
      outer_nested_verifier.VerifyBuffer<BoundedExample::Root>(nullptr));
  const auto* outer_nested_root_table =
      flatbuffers::GetRoot<BoundedExample::Root>(
          outer_nested_builder.GetBufferPointer());
  bounded::TableView bounded_nested_table;
  TEST_ASSERT(outer_nested_root_table->nested_root_bounded_root_view(
      bounded_nested_table));
  TEST_ASSERT(bounded_nested_table.valid());
  BoundedExample::RootBoundedView bounded_nested_root;
  TEST_ASSERT(BoundedExample::RootBoundedView::FromTable(bounded_nested_table,
                                                         bounded_nested_root));
  uint32_t bounded_nested_count = 0;
  TEST_ASSERT(bounded_nested_root.GetCount(bounded_nested_count));
  TEST_EQ(bounded_nested_count, 991U);

  BoundedExample::RootBoundedView bounded_outer_nested_root;
  TEST_ASSERT(BoundedExample::RootBoundedView::CreateVerified(
      outer_nested_builder.GetBufferPointer(), outer_nested_builder.GetSize(),
      bounded_outer_nested_root));
  BoundedExample::RootBoundedView nested_root_from_bounded_outer;
  TEST_ASSERT(bounded_outer_nested_root.GetNestedRootAsBoundedRoot(
      nested_root_from_bounded_outer));
  uint32_t bounded_nested_count_from_view = 0;
  TEST_ASSERT(
      nested_root_from_bounded_outer.GetCount(bounded_nested_count_from_view));
  TEST_EQ(bounded_nested_count_from_view, 991U);

  FlatBufferBuilder64 no_flex_builder;
  BoundedExample::RootBuilder no_flex_root_builder(no_flex_builder);
  const auto no_flex_root_offset = no_flex_root_builder.Finish();
  BoundedExample::FinishRootBuffer(no_flex_builder, no_flex_root_offset);
  const auto* no_flex_root = flatbuffers::GetRoot<BoundedExample::Root>(
      no_flex_builder.GetBufferPointer());
  TEST_ASSERT(
      !no_flex_root->flex_flexbuffer_view(generated_production_flex_view));
  TEST_ASSERT(!generated_production_flex_view.IsValid());
  bounded::TableView absent_nested_table;
  TEST_ASSERT(
      !no_flex_root->nested_root_bounded_root_view(absent_nested_table));
  TEST_ASSERT(!absent_nested_table.valid());
  BoundedExample::RootBoundedView bounded_outer_without_nested;
  TEST_ASSERT(BoundedExample::RootBoundedView::CreateVerified(
      no_flex_builder.GetBufferPointer(), no_flex_builder.GetSize(),
      bounded_outer_without_nested));
  TEST_ASSERT(!bounded_outer_without_nested.GetNestedRootAsBoundedRoot(
      nested_root_from_bounded_outer));
  TEST_ASSERT(
      !nested_root_from_bounded_outer.GetCount(bounded_nested_count_from_view));

  FlatBufferBuilder64 malformed_flex_builder;
  const uint8_t malformed_flex_bytes[] = {0};
  const auto malformed_flex =
      malformed_flex_builder.CreateVector(malformed_flex_bytes, 1);
  BoundedExample::RootBuilder malformed_root_builder(malformed_flex_builder);
  malformed_root_builder.add_flex(malformed_flex);
  const auto malformed_root_offset = malformed_root_builder.Finish();
  BoundedExample::FinishRootBuffer(malformed_flex_builder,
                                   malformed_root_offset);
  const auto* malformed_flex_root = flatbuffers::GetRoot<BoundedExample::Root>(
      malformed_flex_builder.GetBufferPointer());
  TEST_ASSERT(!malformed_flex_root->flex_flexbuffer_view(
      generated_production_flex_view));
  TEST_ASSERT(!generated_production_flex_view.IsValid());

  FlatBufferBuilder64 malformed_nested_builder;
  const uint8_t malformed_nested_bytes[] = {0};
  const auto malformed_nested_vector =
      malformed_nested_builder.CreateVector(malformed_nested_bytes, 1);
  BoundedExample::RootBuilder malformed_nested_root_builder(
      malformed_nested_builder);
  malformed_nested_root_builder.add_nested_root(malformed_nested_vector);
  const auto malformed_nested_root_offset =
      malformed_nested_root_builder.Finish();
  BoundedExample::FinishRootBuffer(malformed_nested_builder,
                                   malformed_nested_root_offset);
  const auto* malformed_nested_root =
      flatbuffers::GetRoot<BoundedExample::Root>(
          malformed_nested_builder.GetBufferPointer());
  bounded::TableView malformed_nested_table;
  TEST_ASSERT(!malformed_nested_root->nested_root_bounded_root_view(
      malformed_nested_table));
  TEST_ASSERT(!malformed_nested_table.valid());
  BoundedExample::RootBoundedView bounded_outer_with_malformed_nested;
  TEST_ASSERT(BoundedExample::RootBoundedView::Create(
      bounded::BufferView(malformed_nested_builder.GetBufferPointer(),
                          malformed_nested_builder.GetSize()),
      bounded_outer_with_malformed_nested));
  TEST_ASSERT(!bounded_outer_with_malformed_nested.GetNestedRootAsBoundedRoot(
      nested_root_from_bounded_outer));
  TEST_ASSERT(
      !nested_root_from_bounded_outer.GetCount(bounded_nested_count_from_view));

  BufferRef<BoundedExample::Root> bounded_buffer_ref(
      const_cast<uint8_t*>(generated_builder.GetBufferPointer()),
      static_cast<uoffset_t>(generated_builder.GetSize()));
  BoundedExample::RootBoundedView buffer_ref_typed_root;
  TEST_ASSERT(bounded_buffer_ref.GetBoundedRootView(buffer_ref_typed_root));
  uint32_t buffer_ref_typed_count = 0;
  TEST_ASSERT(buffer_ref_typed_root.GetCount(buffer_ref_typed_count));
  TEST_EQ(buffer_ref_typed_count, 73U);

  std::vector<uint8_t> mutable_buffer_ref_bytes(
      generated_builder.GetBufferPointer(),
      generated_builder.GetBufferPointer() + generated_builder.GetSize());
  BufferRef<BoundedExample::Root> mutable_buffer_ref(
      mutable_buffer_ref_bytes.data(),
      static_cast<uoffset_t>(mutable_buffer_ref_bytes.size()));
  BoundedExample::RootBoundedView mutable_buffer_ref_root;
  TEST_ASSERT(mutable_buffer_ref.GetVerifiedMutableBoundedRootView(
      mutable_buffer_ref_root));
  TEST_ASSERT(mutable_buffer_ref_root.MutateCount(74));
  uint32_t mutable_buffer_ref_count = 0;
  TEST_ASSERT(mutable_buffer_ref_root.GetCount(mutable_buffer_ref_count));
  TEST_EQ(mutable_buffer_ref_count, 74U);

  BufferRef<BoundedExample::Root> truncated_bounded_buffer_ref(
      const_cast<uint8_t*>(generated_builder.GetBufferPointer()),
      static_cast<uoffset_t>(sizeof(uoffset_t)));
  TEST_ASSERT(
      !truncated_bounded_buffer_ref.GetBoundedRootView(buffer_ref_typed_root));
  TEST_ASSERT(!buffer_ref_typed_root.GetCount(buffer_ref_typed_count));
  BoundedExample::RootBoundedView verified_root;
  TEST_ASSERT(BoundedExample::RootBoundedView::CreateVerified(
      generated_builder.GetBufferPointer(), generated_builder.GetSize(),
      verified_root));
  TEST_ASSERT(!BoundedExample::RootBoundedView::CreateVerified(
      generated_builder.GetBufferPointer(), generated_builder.GetSize() - 1,
      verified_root));
  TEST_ASSERT(!verified_root.GetCount(invalidated_count));
  TEST_ASSERT(BoundedExample::RootBoundedView::CreateVerified(
      generated_builder.GetBufferPointer(), generated_builder.GetSize(),
      verified_root));
  bounded::TableView invalid_table;
  TEST_ASSERT(!BoundedExample::RootBoundedView::FromTable(invalid_table,
                                                          verified_root));
  TEST_ASSERT(!verified_root.GetCount(invalidated_count));
  uint32_t typed_count = 0;
  TEST_ASSERT(typed_root.GetCount(typed_count));
  TEST_EQ(typed_count, 73U);
  BoundedExample::ChildBoundedView union_child;
  TEST_ASSERT(typed_root.GetPayloadAsChild(union_child));
  int32_t union_child_value = 0;
  TEST_ASSERT(union_child.GetValue(union_child_value));
  TEST_EQ(union_child_value, 81);
  BoundedExample::OtherBoundedView wrong_union_view;
  TEST_ASSERT(!typed_root.GetPayloadAsOther(wrong_union_view));
  bounded::UnionVectorView<BoundedExample::Payload> typed_payloads;
  TEST_ASSERT(typed_root.GetPayloads(typed_payloads));
  TEST_EQ(typed_payloads.size(), 2U);
  bounded::UnionView typed_payload;
  TEST_ASSERT(typed_root.GetPayloads(1, typed_payload));
  TEST_EQ(typed_payload.type(),
          static_cast<uint64_t>(BoundedExample::Payload_Other));
  bounded::TableView typed_other;
  TEST_ASSERT(typed_payload.AsTable(typed_other));
  BoundedExample::OtherBoundedView stale_other_view;
  TEST_ASSERT(BoundedExample::OtherBoundedView::FromTable(typed_other,
                                                          stale_other_view));
  TEST_ASSERT(!typed_root.GetPayloadAsOther(stale_other_view));
  bounded::StringView invalidated_other_text;
  TEST_ASSERT(!stale_other_view.GetText(invalidated_other_text));
  int32_t optional_value = 0;
  bool optional_present = false;
  TEST_ASSERT(typed_root.TryGetOptionalValue(optional_value, optional_present));
  TEST_ASSERT(optional_present);
  TEST_EQ(optional_value, -9);
  bounded::StringView typed_name;
  TEST_ASSERT(typed_root.GetName(typed_name));
  TEST_EQ(typed_name.size(), 5U);
  BoundedExample::ChildBoundedView typed_child;
  TEST_ASSERT(typed_root.GetChild(typed_child));
  int32_t typed_child_value = 0;
  TEST_ASSERT(typed_child.GetValue(typed_child_value));
  TEST_EQ(typed_child_value, 81);
  BoundedExample::ChildBoundedView typed_child_two;
  TEST_ASSERT(typed_root.GetChildren(1, typed_child_two));
  int32_t typed_child_two_value = 0;
  TEST_ASSERT(typed_child_two.GetValue(typed_child_two_value));
  TEST_EQ(typed_child_two_value, 82);
  TEST_ASSERT(!typed_root.GetChildren(2, typed_child_two));
  TEST_ASSERT(!typed_child_two.GetValue(typed_child_two_value));
  bounded::OffsetVectorView<bounded::StringView> typed_labels;
  TEST_ASSERT(typed_root.GetLabels(typed_labels));
  TEST_EQ(typed_labels.size(), 2U);
  bounded::StringView typed_label;
  TEST_ASSERT(typed_labels.Get(1, typed_label));
  TEST_EQ(typed_label.size(), 4U);
  BoundedExample::PointBoundedView typed_point;
  TEST_ASSERT(typed_root.GetPoint(typed_point));
  int32_t point_x = 0;
  int16_t point_y = 0;
  TEST_ASSERT(typed_point.GetX(point_x));
  TEST_ASSERT(typed_point.GetY(point_y));
  TEST_EQ(point_x, 15);
  TEST_EQ(point_y, 6);
  BoundedExample::PointBoundedView typed_point_two;
  TEST_ASSERT(typed_root.GetPoints(1, typed_point_two));
  TEST_ASSERT(typed_point_two.GetX(point_x));
  TEST_EQ(point_x, 34);

  FlatBufferBuilder64 generated_size_prefixed_builder;
  const auto size_prefixed_generated_root =
      BoundedExample::CreateRoot(generated_size_prefixed_builder, 91);
  BoundedExample::FinishSizePrefixedRootBuffer(generated_size_prefixed_builder,
                                               size_prefixed_generated_root);
  BufferRef<BoundedExample::Root> size_prefixed_buffer_ref(
      const_cast<uint8_t*>(generated_size_prefixed_builder.GetBufferPointer()),
      static_cast<uoffset_t>(generated_size_prefixed_builder.GetSize()));
  BoundedExample::RootBoundedView buffer_ref_size_prefixed_root;
  TEST_ASSERT(size_prefixed_buffer_ref.GetBoundedRootView(
      buffer_ref_size_prefixed_root, true));
  uint32_t buffer_ref_prefixed_count = 0;
  TEST_ASSERT(
      buffer_ref_size_prefixed_root.GetCount(buffer_ref_prefixed_count));
  TEST_EQ(buffer_ref_prefixed_count, 91U);
  BoundedExample::RootBoundedView verified_size_prefixed_root;
  TEST_ASSERT(BoundedExample::RootBoundedView::CreateVerified(
      generated_size_prefixed_builder.GetBufferPointer(),
      generated_size_prefixed_builder.GetSize(), verified_size_prefixed_root,
      true));
  TEST_ASSERT(!BoundedExample::RootBoundedView::CreateVerified(
      generated_size_prefixed_builder.GetBufferPointer(),
      generated_size_prefixed_builder.GetSize() - 1,
      verified_size_prefixed_root, true));
  TEST_ASSERT(!verified_size_prefixed_root.GetCount(invalidated_count));
  TEST_ASSERT(BoundedExample::RootBoundedView::CreateVerified(
      generated_size_prefixed_builder.GetBufferPointer(),
      generated_size_prefixed_builder.GetSize(), verified_size_prefixed_root,
      true));
  TEST_ASSERT(!verified_size_prefixed_root.GetFlexFlexbuffer(
      generated_bounded_flex_view));
  TEST_ASSERT(!generated_bounded_flex_view.IsValid());
  uint32_t prefixed_count = 0;
  TEST_ASSERT(verified_size_prefixed_root.GetCount(prefixed_count));
  TEST_EQ(prefixed_count, 91U);
}

}  // namespace tests
}  // namespace flatbuffers
