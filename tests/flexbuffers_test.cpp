#include "flexbuffers_test.h"

#include <algorithm>
#include <limits>
#include <memory>

#include "flatbuffers/bounded_flexbuffers_view.h"
#include "flatbuffers/flex_flat_util.h"
#include "flatbuffers/flexbuffers.h"
#include "flatbuffers/idl.h"
#include "idl_gen_text.h"
#include "is_quiet_nan.h"
#include "test_assert.h"

namespace flatbuffers {
namespace tests {

// Shortcuts for the infinity.
static const auto infinity_d = std::numeric_limits<double>::infinity();

static bool IsAligned(const void* ptr, std::size_t alignment) {
  void* p = const_cast<void*>(ptr);
  std::size_t space = 2 * alignment;
  void* q = std::align(alignment, alignment, p, space);
  return q != nullptr && p == ptr && space == 2 * alignment;
}

class CapturingFileSaver : public FileSaver {
 public:
  bool SaveFile(const char*, const char* data, size_t size, bool binary) {
    contents.assign(data, size);
    was_binary = binary;
    return true;
  }

  std::string contents;
  bool was_binary = false;
};

void FlexBuffersTest() {
  {
    flexbuffers::Builder nested_builder;
    nested_builder.Int(42);
    nested_builder.Finish();
    const std::vector<uint8_t> nested_bytes = nested_builder.GetBuffer();

    FlatBufferBuilder parent_builder;
    const auto nested_offset = parent_builder.CreateVector(nested_bytes);
    parent_builder.Finish(nested_offset);
    const auto* nested_vector =
        GetRoot<Vector<uint8_t>>(parent_builder.GetBufferPointer());
    Verifier verifier(parent_builder.GetBufferPointer(),
                      parent_builder.GetSize());

    bounded::VectorView<uint8_t> byte_view;
    TEST_ASSERT(verifier.GetScalarVectorView(nested_vector, byte_view));
    bounded::BufferView nested_view;
    TEST_ASSERT(byte_view.GetBufferView(nested_view));
    TEST_EQ(nested_view.size(), nested_bytes.size());
    const uint8_t* nested_data = nullptr;
    TEST_ASSERT(nested_view.GetSpan(0, nested_view.size(), nested_data));
    TEST_ASSERT(
        std::equal(nested_bytes.begin(), nested_bytes.end(), nested_data));
    TEST_ASSERT(flexbuffers::VerifyNestedFlexBuffer(nested_vector, verifier));

    std::vector<uint8_t> malformed_parent(
        parent_builder.GetBufferPointer(),
        parent_builder.GetBufferPointer() + parent_builder.GetSize());
    const size_t vector_offset =
        static_cast<size_t>(reinterpret_cast<const uint8_t*>(nested_vector) -
                            parent_builder.GetBufferPointer());
    bounded::MutableBufferView malformed_parent_view(malformed_parent.data(),
                                                     malformed_parent.size());
    TEST_ASSERT(malformed_parent_view.Write(
        vector_offset, (std::numeric_limits<uoffset_t>::max)()));
    const auto* out_of_range_vector =
        GetRoot<Vector<uint8_t>>(malformed_parent.data());
    Verifier malformed_parent_verifier(malformed_parent.data(),
                                       malformed_parent.size());
    bounded::VectorView<uint8_t> rejected_byte_view;
    TEST_ASSERT(!malformed_parent_verifier.GetScalarVectorView(
        out_of_range_vector, rejected_byte_view));
    TEST_ASSERT(!flexbuffers::VerifyNestedFlexBuffer(
        out_of_range_vector, malformed_parent_verifier));

    std::vector<uint8_t> malformed_nested = nested_bytes;
    malformed_nested.back() = 3;
    FlatBufferBuilder malformed_parent_builder;
    const auto malformed_offset =
        malformed_parent_builder.CreateVector(malformed_nested);
    malformed_parent_builder.Finish(malformed_offset);
    const auto* malformed_vector =
        GetRoot<Vector<uint8_t>>(malformed_parent_builder.GetBufferPointer());
    Verifier malformed_verifier(malformed_parent_builder.GetBufferPointer(),
                                malformed_parent_builder.GetSize());
    TEST_ASSERT(!flexbuffers::VerifyNestedFlexBuffer(malformed_vector,
                                                     malformed_verifier));
  }
#ifdef NDEBUG
  {
    // A stale or corrupted vector mark must not underflow the stack range and
    // trigger a huge resize. The builder remains usable after rejecting it.
    flexbuffers::Builder invalid_vector_mark_builder;
    invalid_vector_mark_builder.Int(42);
    const size_t invalid_mark = (std::numeric_limits<size_t>::max)();
    TEST_EQ(invalid_vector_mark_builder.EndVector(invalid_mark, false, false),
            0);
    invalid_vector_mark_builder.Finish();
    TEST_EQ(
        flexbuffers::GetRoot(invalid_vector_mark_builder.GetBuffer()).AsInt64(),
        42);

    flexbuffers::Builder invalid_map_mark_builder;
    invalid_map_mark_builder.Int(43);
    TEST_EQ(invalid_map_mark_builder.MapElementCount(invalid_mark), 0);
    invalid_map_mark_builder.Finish();
    TEST_EQ(
        flexbuffers::GetRoot(invalid_map_mark_builder.GetBuffer()).AsInt64(),
        43);
  }
#endif
  {
    const uint8_t one_byte[] = {0};
    const uint8_t invalid_width[] = {0, 0, 0, 8};
    TEST_ASSERT(flexbuffers::GetRoot(nullptr, 0).IsNull());
    TEST_ASSERT(flexbuffers::GetRoot(nullptr, 2).IsNull());
    TEST_ASSERT(flexbuffers::GetRoot(one_byte, 0).IsNull());
    TEST_ASSERT(flexbuffers::GetRoot(one_byte, sizeof(one_byte)).IsNull());
    TEST_ASSERT(
        flexbuffers::GetRoot(invalid_width, sizeof(invalid_width)).IsNull());
    const uint8_t truncated_trailer[] = {0, 0};
    TEST_ASSERT(!flexbuffers::VerifyBuffer(nullptr, 0));
    TEST_ASSERT(!flexbuffers::VerifyBuffer(nullptr, 3));
    TEST_ASSERT(!flexbuffers::VerifyBuffer(one_byte, sizeof(one_byte)));
    TEST_ASSERT(!flexbuffers::VerifyBuffer(truncated_trailer,
                                           sizeof(truncated_trailer)));
    TEST_ASSERT(
        !flexbuffers::VerifyBuffer(invalid_width, sizeof(invalid_width)));
    // The root offset points to the two key bytes, marked as an FBT_KEY.
    const uint8_t unterminated_key[] = {
        'k', 'x', 2,
        flexbuffers::PackedType(flexbuffers::BIT_WIDTH_8, flexbuffers::FBT_KEY),
        static_cast<uint8_t>(flexbuffers::BIT_WIDTH_8)};
    TEST_ASSERT(
        !flexbuffers::VerifyBuffer(unterminated_key, sizeof(unterminated_key)));
    // A pooled FlexBuffers string only requires the byte after its logical
    // extent to be present; that byte need not be NUL.
    const uint8_t pooled_string[] = {
        1,
        'x',
        1,
        2,
        flexbuffers::PackedType(flexbuffers::BIT_WIDTH_8,
                                flexbuffers::FBT_STRING),
        1};
    TEST_ASSERT(
        flexbuffers::VerifyBuffer(pooled_string, sizeof(pooled_string)));
    bounded::FlexBufferView pooled_string_view;
    TEST_ASSERT(bounded::FlexBufferView::Create(
        pooled_string, sizeof(pooled_string), pooled_string_view));
    bounded::StringView pooled_string_span;
    TEST_ASSERT(pooled_string_view.GetString(pooled_string_span));
    TEST_EQ(pooled_string_span.size(), 1);
    char pooled_character = 0;
    TEST_ASSERT(pooled_string_span.Get(0, pooled_character));
    TEST_EQ(pooled_character, 'x');
    TEST_EQ(flexbuffers::Blob::EmptyBlob().size(), 0);
    TEST_EQ(flexbuffers::Vector::EmptyVector().size(), 0);
    TEST_EQ(flexbuffers::TypedVector::EmptyTypedVector().size(), 0);
    TEST_EQ(flexbuffers::Map::EmptyMap().size(), 0);
  }
  {
    flexbuffers::Builder string_pool_builder(
        512, flexbuffers::BUILDER_FLAG_SHARE_KEYS_AND_STRINGS);
    const char embedded_nul[] = {97, 0, 98};
    string_pool_builder.Vector([&]() {
      string_pool_builder.String(embedded_nul, sizeof(embedded_nul));
      string_pool_builder.String("a", 1);
      string_pool_builder.String(embedded_nul, sizeof(embedded_nul));
    });
    string_pool_builder.Finish();
    const auto values =
        flexbuffers::GetRoot(string_pool_builder.GetBuffer()).AsVector();
    TEST_EQ(values.size(), 3);
    TEST_EQ(values[0].AsString().length(), sizeof(embedded_nul));
    TEST_EQ(values[1].AsString().length(), 1);
    TEST_ASSERT(values[0].AsString().c_str() == values[2].AsString().c_str());
    TEST_ASSERT(values[0].AsString().c_str() != values[1].AsString().c_str());
  }
  {
    flexbuffers::Builder key_sort_builder(512,
                                          flexbuffers::BUILDER_FLAG_SHARE_KEYS);
    const char key_7f[] = {static_cast<char>(0x7f)};
    const char key_80[] = {static_cast<char>(0x80)};
    key_sort_builder.Map([&]() {
      key_sort_builder.Key(key_80, sizeof(key_80));
      key_sort_builder.Int(2);
      key_sort_builder.Key("prefix-long");
      key_sort_builder.Int(4);
      key_sort_builder.Key(key_7f, sizeof(key_7f));
      key_sort_builder.Int(1);
      key_sort_builder.Key("prefix");
      key_sort_builder.Int(3);
    });
    TEST_EQ(key_sort_builder.HasDuplicateKeys(), false);
    key_sort_builder.Finish();
    const auto sorted_keys =
        flexbuffers::GetRoot(key_sort_builder.GetBuffer()).AsMap().Keys();
    TEST_EQ_STR(sorted_keys[0].AsKey(), "prefix");
    TEST_EQ_STR(sorted_keys[1].AsKey(), "prefix-long");
    TEST_EQ(static_cast<uint8_t>(sorted_keys[2].AsKey()[0]), 0x7f);
    TEST_EQ(static_cast<uint8_t>(sorted_keys[3].AsKey()[0]), 0x80);
  }
  {
    flexbuffers::Builder duplicate_key_builder;
    duplicate_key_builder.Map([&]() {
      duplicate_key_builder.Key("duplicate");
      duplicate_key_builder.Int(1);
      duplicate_key_builder.Key("duplicate");
      duplicate_key_builder.Int(2);
    });
    TEST_EQ(duplicate_key_builder.HasDuplicateKeys(), true);
  }
  {
    flexbuffers::Builder bounded_key_builder;
    const char key[] = {'b', 'o', 'u', 'n', 'd'};
    const char value[] = {'s', 'a', 'f', 'e'};
    bounded_key_builder.Map([&]() {
      bounded_key_builder.Key(key, sizeof(key));
      bounded_key_builder.String(value, sizeof(value));
    });
    bounded_key_builder.Finish();
    auto bounded_key_map =
        flexbuffers::GetRoot(bounded_key_builder.GetBuffer()).AsMap();
    TEST_EQ_STR(bounded_key_map["bound"].AsString().c_str(), "safe");
  }
  {
    flexbuffers::Builder mutable_string_builder;
    mutable_string_builder.String("John");
    mutable_string_builder.Finish();
    auto mutable_buffer = mutable_string_builder.GetBuffer();
    bounded::MutableFlexBufferView mutable_view;
    TEST_ASSERT(bounded::MutableFlexBufferView::Create(
        mutable_buffer.data(), mutable_buffer.size(), mutable_view));
    TEST_ASSERT(mutable_view.MutateRootString(std::string("Jane")));
    TEST_ASSERT(!mutable_view.MutateRootString(std::string("longer")));
    bounded::StringView changed_string;
    const char* changed_data = nullptr;
    size_t changed_size = 0;
    TEST_ASSERT(mutable_view.GetRootString(changed_string));
    TEST_ASSERT(changed_string.GetSpan(changed_data, changed_size));
    TEST_EQ(std::string(changed_data, changed_size), std::string("Jane"));

    flexbuffers::Builder foreign_string_builder;
    foreign_string_builder.String("Jane");
    foreign_string_builder.Finish();
    bounded::FlexBufferView foreign_view;
    TEST_ASSERT(bounded::FlexBufferView::Create(
        foreign_string_builder.GetBuffer().data(),
        foreign_string_builder.GetBuffer().size(), foreign_view));
    bounded::StringView foreign_string;
    TEST_ASSERT(foreign_view.GetString(foreign_string));
    TEST_ASSERT(
        !mutable_view.MutateString(foreign_string, std::string("Eve!")));
  }
  {
    flexbuffers::Builder scalar_builder;
    scalar_builder.Int(1);
    scalar_builder.Finish();
    auto scalar_buffer = scalar_builder.GetBuffer();
    bounded::MutableFlexBufferView mutable_scalar;
    TEST_ASSERT(bounded::MutableFlexBufferView::Create(
        scalar_buffer.data(), scalar_buffer.size(), mutable_scalar));
    TEST_ASSERT(mutable_scalar.MutateRootInt(-7));
    TEST_ASSERT(
        !mutable_scalar.MutateRootInt((std::numeric_limits<int64_t>::max)()));
    int64_t value = 0;
    TEST_ASSERT(mutable_scalar.view().GetInt(value));
    TEST_EQ(value, -7);
  }
  {
    flexbuffers::Builder scalar_builder;
    scalar_builder.Bool(false);
    scalar_builder.Finish();
    auto scalar_buffer = scalar_builder.GetBuffer();
    bounded::MutableFlexBufferView mutable_scalar;
    TEST_ASSERT(bounded::MutableFlexBufferView::Create(
        scalar_buffer.data(), scalar_buffer.size(), mutable_scalar));
    TEST_ASSERT(mutable_scalar.MutateRootBool(true));
    bool value = false;
    TEST_ASSERT(mutable_scalar.view().GetBool(value));
    TEST_EQ(value, true);
  }
  {
    flexbuffers::Builder scalar_builder;
    scalar_builder.Float(1.0f);
    scalar_builder.Finish();
    auto scalar_buffer = scalar_builder.GetBuffer();
    bounded::MutableFlexBufferView mutable_scalar;
    TEST_ASSERT(bounded::MutableFlexBufferView::Create(
        scalar_buffer.data(), scalar_buffer.size(), mutable_scalar));
    TEST_ASSERT(mutable_scalar.MutateRootFloat(2.5f));
    double value = 0;
    TEST_ASSERT(mutable_scalar.view().GetDouble(value));
    TEST_EQ(value, 2.5);
  }
  {
    flexbuffers::Builder wide_map_builder;
    wide_map_builder.Map([&]() {
      for (size_t i = 0; i < 300; ++i) {
        const auto key = std::string("key") + std::to_string(i);
        wide_map_builder.Key(key);
        wide_map_builder.Int(static_cast<int64_t>(i));
      }
    });
    wide_map_builder.Finish();
    const auto& valid_buffer = wide_map_builder.GetBuffer();
    TEST_ASSERT(
        flexbuffers::VerifyBuffer(valid_buffer.data(), valid_buffer.size()));
    bounded::FlexBufferView bounded_valid;
    TEST_ASSERT(bounded::FlexBufferView::Create(
        valid_buffer.data(), valid_buffer.size(), bounded_valid));
    // Both verifiers must agree for every prefix, including truncation at
    // each byte boundary of a populated FlexBuffers map.
    for (size_t prefix = 0; prefix <= valid_buffer.size(); ++prefix) {
      bounded::FlexBufferView bounded_prefix;
      const bool bounded_result = bounded::FlexBufferView::Create(
          valid_buffer.data(), prefix, bounded_prefix);
      const bool legacy_result =
          flexbuffers::VerifyBuffer(valid_buffer.data(), prefix);
      if (bounded_result != legacy_result) {
        TEST_EQ(prefix, valid_buffer.size() + 1);
        break;
      }
    }
    // Deterministic single-byte corruptions sample the root, metadata, keys,
    // and values while comparing the legacy and bounded validity decisions.
    const size_t mutation_step =
        (std::max)(size_t{1}, valid_buffer.size() / 31);
    for (size_t offset = 0; offset < valid_buffer.size();
         offset += mutation_step) {
      auto mutated_buffer = valid_buffer;
      mutated_buffer[offset] ^= 0x80;
      bounded::FlexBufferView bounded_mutated;
      const bool bounded_result = bounded::FlexBufferView::Create(
          mutated_buffer.data(), mutated_buffer.size(), bounded_mutated);
      TEST_EQ(bounded_result, flexbuffers::VerifyBuffer(mutated_buffer.data(),
                                                        mutated_buffer.size()));
    }
    const size_t root_width = valid_buffer.back();
    TEST_ASSERT(root_width >= 2);
    const size_t root_data_offset = valid_buffer.size() - 2 - root_width;
    const size_t map_offset =
        root_data_offset -
        static_cast<size_t>(flexbuffers::ReadUInt64(
            &valid_buffer[root_data_offset], static_cast<uint8_t>(root_width)));
    const size_t key_width_offset = map_offset - 2 * root_width;
    auto malformed_buffer = valid_buffer;
    uint64_t invalid_key_width = 257;
    for (size_t i = 0; i < root_width; ++i) {
      malformed_buffer[key_width_offset + i] =
          static_cast<uint8_t>(invalid_key_width & 0xff);
      invalid_key_width >>= 8;
    }
    TEST_ASSERT(!flexbuffers::VerifyBuffer(malformed_buffer.data(),
                                           malformed_buffer.size()));
    bounded::FlexBufferView bounded_malformed;
    TEST_ASSERT(!bounded::FlexBufferView::Create(
        malformed_buffer.data(), malformed_buffer.size(), bounded_malformed));
  }

  flexbuffers::Builder slb(512,
                           flexbuffers::BUILDER_FLAG_SHARE_KEYS_AND_STRINGS);

  // Write the equivalent of:
  // { vec: [ -100, "Fred", 4.0, false ], bar: [ 1, 2, 3 ], bar3: [ 1, 2, 3 ],
  // foo: 100, bool: true, mymap: { foo: "Fred" } }

  // It's possible to do this without std::function support as well.
  slb.Map([&]() {
    slb.Vector("vec", [&]() {
      slb += -100;  // Equivalent to slb.Add(-100) or slb.Int(-100);
      slb += "Fred";
      slb.IndirectFloat(4.0f);
      auto i_f = slb.LastValue();
      uint8_t blob[] = {77};
      uint32_t aligned_blob[] = {88, 99};
      slb.Blob(blob, sizeof blob);
      slb.AlignedBlob(aligned_blob, sizeof aligned_blob,
                      flexbuffers::BIT_WIDTH_32);
      slb += false;
      slb.ReuseValue(i_f);
    });
    int ints[] = {1, 2, 3};
    slb.Vector("bar", ints, 3);
    slb.FixedTypedVector("bar3", ints, 3);
    bool bools[] = {true, false, true, false};
    slb.Vector("bools", bools, 4);
    slb.Bool("bool", true);
    slb.Double("foo", 100);
    slb.Map("mymap", [&]() {
      slb.String("foo", "Fred");  // Testing key and string reuse.
      slb.String("numeric_signed", "-42");
      slb.String("numeric_unsigned", "42");
      slb.String("numeric_double", "-25.0");
      const char embedded_numeric_double[] = {'1', '.', '5', '\0', 'x'};
      slb.Key("numeric_double_embedded_nul");
      slb.String(embedded_numeric_double, sizeof(embedded_numeric_double));
    });
  });
  slb.Finish();

  // clang-format off
  #ifdef FLATBUFFERS_TEST_VERBOSE
    for (size_t i = 0; i < slb.GetBuffer().size(); i++)
      printf("%d ", slb.GetBuffer().data()[i]);
    printf("\n");
  #endif
  // clang-format on

  std::vector<uint8_t> reuse_tracker;
  TEST_EQ(flexbuffers::VerifyBuffer(slb.GetBuffer().data(),
                                    slb.GetBuffer().size(), &reuse_tracker),
          true);
  std::vector<uint8_t> bounded_reuse_tracker;
  bounded::FlexBufferView bounded_shared_root;
  TEST_ASSERT(bounded::FlexBufferView::Create(
      slb.GetBuffer().data(), slb.GetBuffer().size(), bounded_shared_root,
      &bounded_reuse_tracker));

  auto map = flexbuffers::GetRoot(slb.GetBuffer()).AsMap();
  TEST_EQ(map.size(), 7);
  auto vec = map["vec"].AsVector();
  TEST_EQ(vec.size(), 7);
  TEST_EQ(vec[0].AsInt64(), -100);
  TEST_EQ_STR(vec[1].AsString().c_str(), "Fred");
  TEST_EQ(vec[1].AsInt64(), 0);  // Number parsing failed.
  TEST_EQ(map["mymap"].AsMap()["numeric_signed"].AsInt64(), -42);
  TEST_EQ(map["mymap"].AsMap()["numeric_unsigned"].AsUInt64(), 42U);
  TEST_EQ(map["mymap"].AsMap()["numeric_double"].AsDouble(), -25.0);
  TEST_EQ(map["mymap"].AsMap()["numeric_double_embedded_nul"].AsDouble(), 1.5);
  TEST_EQ(vec[2].AsDouble(), 4.0);
  TEST_EQ(vec[2].AsString().IsTheEmptyString(), true);  // Wrong Type.
  TEST_EQ_STR(vec[2].AsString().c_str(), "");     // This still works though.
  TEST_EQ_STR(vec[2].ToString().c_str(), "4.0");  // Or have it converted.
  // Few tests for templated version of As.
  TEST_EQ(vec[0].As<int64_t>(), -100);
  TEST_EQ_STR(vec[1].As<std::string>().c_str(), "Fred");
  TEST_EQ(vec[1].As<int64_t>(), 0);  // Number parsing failed.
  TEST_EQ(vec[2].As<double>(), 4.0);
  // Test that the blob can be accessed.
  TEST_EQ(vec[3].IsBlob(), true);
  auto blob = vec[3].AsBlob();
  TEST_EQ(blob.size(), 1);
  TEST_EQ(blob.data()[0], 77);
  TEST_EQ(vec[4].IsBlob(), true);
  auto aligned_blob = vec[4].AsBlob();
  TEST_EQ(aligned_blob.size(), 8);
  TEST_EQ(reinterpret_cast<const uint32_t*>(aligned_blob.data())[0], 88);
  TEST_EQ(reinterpret_cast<const uint32_t*>(aligned_blob.data())[1], 99);
  TEST_EQ(IsAligned(aligned_blob.data(), 4), true);
  TEST_EQ(vec[5].IsBool(), true);   // Check if type is a bool
  TEST_EQ(vec[5].AsBool(), false);  // Check if value is false
  TEST_EQ(vec[6].AsDouble(), 4.0);  // This is shared with vec[2] !
  auto tvec = map["bar"].AsTypedVector();
  TEST_EQ(tvec.size(), 3);
  TEST_EQ(tvec[2].AsInt8(), 3);
  auto tvec3 = map["bar3"].AsFixedTypedVector();
  TEST_EQ(tvec3.size(), 3);
  TEST_EQ(tvec3[2].AsInt8(), 3);
  TEST_EQ(map["bool"].AsBool(), true);
  auto tvecb = map["bools"].AsTypedVector();
  TEST_EQ(tvecb.ElementType(), flexbuffers::FBT_BOOL);
  TEST_EQ(map["foo"].AsUInt8(), 100);
  TEST_EQ(map["unknown"].IsNull(), true);
  TEST_EQ(map["aardvark"].IsNull(), true);
  TEST_EQ(map["zzzz"].IsNull(), true);
  auto mymap = map["mymap"].AsMap();
  // These should be equal by pointer equality, since key and value are shared.
  TEST_EQ(mymap.Keys()[0].AsKey(), map.Keys()[4].AsKey());
  TEST_EQ(mymap.Values()[0].AsString().c_str(), vec[1].AsString().c_str());
  // We can mutate values in the buffer.
  TEST_EQ(vec[0].MutateInt(-99), true);
  TEST_EQ(vec[0].AsInt64(), -99);
  TEST_EQ(vec[1].MutateString("John"), true);  // Size must match.
  TEST_EQ_STR(vec[1].AsString().c_str(), "John");
  TEST_EQ(vec[1].MutateString("Alfred"), false);  // Too long.
  TEST_EQ(vec[2].MutateFloat(2.0f), true);
  TEST_EQ(vec[2].AsFloat(), 2.0f);
  TEST_EQ(vec[2].MutateFloat(3.14159), false);  // Double does not fit in float.
  TEST_EQ(vec[5].AsBool(), false);              // Is false before change
  TEST_EQ(vec[5].MutateBool(true), true);       // Can change a bool
  TEST_EQ(vec[5].AsBool(), true);               // Changed bool is now true
  // A root bool can share a wider parent slot. Mutation must not read past
  // the one-byte bool argument while writing that wider slot.
  flexbuffers::Builder wide_bool_builder;
  wide_bool_builder.ForceMinimumBitWidth(flexbuffers::BIT_WIDTH_64);
  wide_bool_builder.Bool(true);
  wide_bool_builder.Finish();
  auto wide_bool = flexbuffers::GetRoot(wide_bool_builder.GetBuffer());
  TEST_EQ(wide_bool.MutateBool(false), true);
  TEST_EQ(wide_bool.AsBool(), false);
  TEST_EQ(wide_bool.MutateBool(true), true);
  TEST_EQ(wide_bool.AsBool(), true);

  // Parse from JSON:
  flatbuffers::Parser parser;
  slb.Clear();
  auto jsontest = "{ a: [ 123, 456.0 ], b: \"hello\", c: true, d: false }";
  TEST_EQ(parser.ParseFlexBuffer(jsontest, nullptr, &slb), true);
  TEST_EQ(flexbuffers::VerifyBuffer(slb.GetBuffer().data(),
                                    slb.GetBuffer().size(), &reuse_tracker),
          true);
  auto jroot = flexbuffers::GetRoot(slb.GetBuffer());
  auto jmap = jroot.AsMap();
  auto jvec = jmap["a"].AsVector();
  TEST_EQ(jvec[0].AsInt64(), 123);
  TEST_EQ(jvec[1].AsDouble(), 456.0);
  TEST_EQ_STR(jmap["b"].AsString().c_str(), "hello");
  TEST_EQ(jmap["c"].IsBool(), true);   // Parsed correctly to a bool
  TEST_EQ(jmap["c"].AsBool(), true);   // Parsed correctly to true
  TEST_EQ(jmap["d"].IsBool(), true);   // Parsed correctly to a bool
  TEST_EQ(jmap["d"].AsBool(), false);  // Parsed correctly to false
  // And from FlexBuffer back to JSON:
  auto jsonback = jroot.ToString();
  TEST_EQ_STR(jsontest, jsonback.c_str());
  // Parser-owned FlexBuffer output preserves the legacy rendering while
  // GenTextFile consumes the builder byte extent through a bounded view.
  Parser flex_parser;
  flex_parser.opts.use_flexbuffers = true;
  CapturingFileSaver captured;
  flex_parser.opts.file_saver = &captured;
  TEST_ASSERT(flex_parser.Parse(jsontest));
  const std::string expected_flex_json =
      flexbuffers::GetRoot(flex_parser.flex_builder_.GetBuffer()).ToString();
  TEST_NULL(GenTextFile(flex_parser, "", "flex-output"));
  TEST_EQ(captured.contents, expected_flex_json);
  TEST_ASSERT(captured.was_binary);
  // With indentation:
  std::string jsonback_indented;
  jroot.ToString(true, false, jsonback_indented, true, 0, "  ");
  auto jsontest_indented =
      "{\n  a: [\n    123,\n    456.0\n  ],\n  b: \"hello\",\n  c: true,\n  d: "
      "false\n}";
  TEST_EQ_STR(jsontest_indented, jsonback_indented.c_str());

  slb.Clear();
  slb.Vector([&]() {
    for (int i = 0; i < 130; ++i) slb.Add(static_cast<uint8_t>(255));
    slb.Vector([&]() {
      for (int i = 0; i < 130; ++i) slb.Add(static_cast<uint8_t>(255));
      slb.Vector([] {});
    });
  });
  slb.Finish();
  TEST_EQ(slb.GetSize(), 664);
}

void FlexBuffersReuseBugTest() {
  flexbuffers::Builder slb;
  slb.Map([&]() {
    slb.Vector("vec", [&]() {});
    slb.Bool("bool", true);
  });
  slb.Finish();
  std::vector<uint8_t> reuse_tracker;
  // This would fail before, since the reuse_tracker would use the address of
  // the vector reference to check for reuse, but in this case we have an empty
  // vector, and since the size field is before the pointer, its address is the
  // same as thing after it, the key "bool".
  // We fix this by using the address of the size field for tracking reuse.
  TEST_EQ(flexbuffers::VerifyBuffer(slb.GetBuffer().data(),
                                    slb.GetBuffer().size(), &reuse_tracker),
          true);
}

void FlexBuffersFloatingPointTest() {
#if defined(FLATBUFFERS_HAS_NEW_STRTOD) && (FLATBUFFERS_HAS_NEW_STRTOD > 0)
  flexbuffers::Builder slb(512,
                           flexbuffers::BUILDER_FLAG_SHARE_KEYS_AND_STRINGS);
  // Parse floating-point values from JSON:
  flatbuffers::Parser parser;
  slb.Clear();
  auto jsontest =
      "{ a: [1.0, nan, inf, infinity, -inf, +inf, -infinity, 8.0] }";
  TEST_EQ(parser.ParseFlexBuffer(jsontest, nullptr, &slb), true);
  auto jroot = flexbuffers::GetRoot(slb.GetBuffer());
  TEST_EQ(flexbuffers::VerifyBuffer(slb.GetBuffer().data(),
                                    slb.GetBuffer().size(), nullptr),
          true);
  auto jmap = jroot.AsMap();
  auto jvec = jmap["a"].AsVector();
  TEST_EQ(8, jvec.size());
  TEST_EQ(1.0, jvec[0].AsDouble());
  TEST_ASSERT(is_quiet_nan(jvec[1].AsDouble()));
  TEST_EQ(infinity_d, jvec[2].AsDouble());
  TEST_EQ(infinity_d, jvec[3].AsDouble());
  TEST_EQ(-infinity_d, jvec[4].AsDouble());
  TEST_EQ(+infinity_d, jvec[5].AsDouble());
  TEST_EQ(-infinity_d, jvec[6].AsDouble());
  TEST_EQ(8.0, jvec[7].AsDouble());
#endif
}

void FlexBuffersDeprecatedTest() {
  // FlexBuffers as originally designed had a flaw involving the
  // FBT_VECTOR_STRING datatype, and this test documents/tests the fix for it.
  // Discussion: https://github.com/google/flatbuffers/issues/5627
  flexbuffers::Builder slb;
  // FBT_VECTOR_* are "typed vectors" where all elements are of the same type.
  // Problem is, when storing FBT_STRING elements, it relies on that type to
  // get the bit-width for the size field of the string, which in this case
  // isn't present, and instead defaults to 8-bit. This means that any strings
  // stored inside such a vector, when accessed thru the old API that returns
  // a String reference, will appear to be truncated if the string stored is
  // actually >=256 bytes.
  std::string test_data(300, 'A');
  auto start = slb.StartVector();
  // This one will have a 16-bit size field.
  slb.String(test_data);
  // This one will have an 8-bit size field.
  slb.String("hello");
  // We're asking this to be serialized as a typed vector (true), but not
  // fixed size (false). The type will be FBT_VECTOR_STRING with a bit-width
  // of whatever the offsets in the vector need, the bit-widths of the strings
  // are not stored(!) <- the actual design flaw.
  // Note that even in the fixed code, we continue to serialize the elements of
  // FBT_VECTOR_STRING as FBT_STRING, since there may be old code out there
  // reading new data that we want to continue to function.
  // Thus, FBT_VECTOR_STRING, while deprecated, will always be represented the
  // same way, the fix lies on the reading side.
  slb.EndVector(start, true, false);
  slb.Finish();
  // Verify because why not.
  TEST_EQ(flexbuffers::VerifyBuffer(slb.GetBuffer().data(),
                                    slb.GetBuffer().size(), nullptr),
          true);
  // So now lets read this data back.
  // For existing data, since we have no way of knowing what the actual
  // bit-width of the size field of the string is, we are going to ignore this
  // field, and instead treat these strings as FBT_KEY (null-terminated), so we
  // can deal with strings of arbitrary length. This of course truncates strings
  // with embedded nulls, but we think that that is preferrable over truncating
  // strings >= 256 bytes.
  auto vec = flexbuffers::GetRoot(slb.GetBuffer()).AsTypedVector();
  // Even though this was serialized as FBT_VECTOR_STRING, it is read as
  // FBT_VECTOR_KEY:
  TEST_EQ(vec.ElementType(), flexbuffers::FBT_KEY);
  // Access the long string. Previously, this would return a string of size 1,
  // since it would read the high-byte of the 16-bit length.
  // This should now correctly test the full 300 bytes, using AsKey():
  TEST_EQ_STR(vec[0].AsKey(), test_data.c_str());
  // Old code that called AsString will continue to work, as the String
  // accessor objects now use a cached size that can come from a key as well.
  TEST_EQ_STR(vec[0].AsString().c_str(), test_data.c_str());
  // Short strings work as before:
  TEST_EQ_STR(vec[1].AsKey(), "hello");
  TEST_EQ_STR(vec[1].AsString().c_str(), "hello");
  // So, while existing code and data mostly "just work" with the fixes applied
  // to AsTypedVector and AsString, what do you do going forward?
  // Code accessing existing data doesn't necessarily need to change, though
  // you could consider using AsKey instead of AsString for a) documenting
  // that you are accessing keys, or b) a speedup if you don't actually use
  // the string size.
  // For new data, or data that doesn't need to be backwards compatible,
  // instead serialize as FBT_VECTOR (call EndVector with typed = false, then
  // read elements with AsString), or, for maximum compactness, use
  // FBT_VECTOR_KEY (call slb.Key above instead, read with AsKey or AsString).
}

void ParseFlexbuffersFromJsonWithNullTest() {
  // Test nulls are handled appropriately through flexbuffers to exercise other
  // code paths of ParseSingleValue in the optional scalars change.
  // TODO(cneo): Json -> Flatbuffers test once some language can generate code
  // with optional scalars.
  {
    char json[] = "{\"opt_field\": 123 }";
    flatbuffers::Parser parser;
    flexbuffers::Builder flexbuild;
    parser.ParseFlexBuffer(json, nullptr, &flexbuild);
    auto root = flexbuffers::GetRoot(flexbuild.GetBuffer());
    TEST_EQ(root.AsMap()["opt_field"].AsInt64(), 123);
  }
  {
    char json[] = "{\"opt_field\": 123.4 }";
    flatbuffers::Parser parser;
    flexbuffers::Builder flexbuild;
    parser.ParseFlexBuffer(json, nullptr, &flexbuild);
    auto root = flexbuffers::GetRoot(flexbuild.GetBuffer());
    TEST_EQ(root.AsMap()["opt_field"].AsDouble(), 123.4);
  }
  {
    char json[] = "{\"opt_field\": null }";
    flatbuffers::Parser parser;
    flexbuffers::Builder flexbuild;
    parser.ParseFlexBuffer(json, nullptr, &flexbuild);
    auto root = flexbuffers::GetRoot(flexbuild.GetBuffer());
    TEST_ASSERT(!root.AsMap().IsTheEmptyMap());
    TEST_ASSERT(root.AsMap()["opt_field"].IsNull());
    TEST_EQ(root.ToString(), std::string("{ opt_field: null }"));
  }
}

}  // namespace tests
}  // namespace flatbuffers
