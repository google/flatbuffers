#include "flatbuffers/bounded_access.h"

namespace flatbuffers {
namespace bounded {

enum class EnforcementUnionTag : uint8_t { kNone = 0, kTable = 1 };

// Compile-only enforcement coverage for the new core bounded path.
void BoundedAccessCompilerEnforcement(BufferView buffer, BufferView source,
                                      MutableBufferView writable) {
  const uint32_t input_values[] = {1, 2};
  uint32_t output_values[] = {0, 0};
  const ArrayView<const uint32_t> input(input_values, 2);
  const ArrayView<uint32_t> output(output_values, 2);
  const uint8_t object_bytes[sizeof(uint32_t)] = {0, 0, 0, 0};
  const BufferView object_view(object_bytes, sizeof(object_bytes));
  uint32_t object_value = 0;
  object_view.ReadObjectRepresentation(0, object_value);
  input.TransformTo(output,
                    [](const uint32_t& from, uint32_t& to) { to = from; });
  output.ForEach([](size_t, uint32_t* value) { ++*value; });
  buffer.EqualBytes(0, buffer, 0, buffer.size());
  uint32_t encoded = 0;
  writable.Write(0, encoded);
  writable.CopyFrom(0, source, 0, source.size());
  BufferView subview;
  buffer.Subview(0, buffer.size(), subview);
  VectorView<uint8_t> byte_vector;
  VectorView<uint8_t>::Create(buffer, 0, byte_vector);
  BufferView byte_buffer;
  byte_vector.GetBufferView(byte_buffer);
  TableView table;
  buffer.GetRoot(table);
  MutableTableView mutable_table;
  if (MutableTableView::Create(table, writable, mutable_table)) {
    mutable_table.SetScalar<uint32_t>(4, encoded);
    mutable_table.SetOffset<uoffset_t>(8, 0);
    TableView reread;
    mutable_table.GetTableView(reread);
  }

  uint32_t scalar = 0;
  table.GetScalar(4, uint32_t(0), scalar);
  bool present = false;
  table.GetScalarIfPresent(6, scalar, present);

  StringView string;
  table.GetString(8, string);
  char character = 0;
  string.Get(0, character);

  VectorView<uint16_t> scalars;
  table.GetScalarVector(10, scalars);
  uint16_t element = 0;
  scalars.Get(0, element);
  scalars.ForEach([](size_t, uint16_t) { return true; });

  OffsetVectorView<TableView> tables;
  table.GetTableVector(12, tables);
  TableView child;
  tables.Get(0, child);

  OffsetVectorView<StringView> strings;
  table.GetStringVector(14, strings);
  StringView child_string;
  strings.Get(0, child_string);

  StructView object;
  table.GetStruct(16, 8, object);
  object.GetScalar(0, scalar);
  StructView nested_object;
  object.GetStruct(0, 4, nested_object);
  nested_object.GetScalar(0, scalar);
  StructVectorView<> objects;
  table.GetStructVector(18, 8, objects);
  objects.Get(0, object);

  VectorView<uint32_t, uoffset64_t> vector64;
  VectorView<uint32_t, uoffset64_t>::Create(buffer, 0, vector64);
  vector64.Get(0, scalar);
  OffsetVectorView<StringView, uoffset64_t> offsets64;
  OffsetVectorView<StringView, uoffset64_t>::Create(buffer, 0, offsets64);
  offsets64.Get(0, child_string);

  UnionView union_value;
  table.GetUnion<EnforcementUnionTag>(20, 22, union_value);
  UnionVectorView<EnforcementUnionTag> union_vector;
  table.GetUnionVector<EnforcementUnionTag>(24, 26, union_vector);
  UnionVectorView<EnforcementUnionTag>::Create(buffer, 0, 0, union_vector);
  union_vector.Get(0, union_value);
  UnionVectorView<EnforcementUnionTag, uoffset64_t, uoffset64_t> union_vector64;
  table.GetUnionVector<EnforcementUnionTag, uoffset64_t, uoffset64_t,
                       uoffset64_t, uoffset64_t>(28, 30, union_vector64);
  union_vector64.Get(0, union_value);
}

}  // namespace bounded
}  // namespace flatbuffers
