#include "reflection_test.h"

#include <cmath>
#include <limits>
#include <vector>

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
  // Load a binary schema.
  std::string bfbsfile;
  TEST_EQ(flatbuffers::LoadFile((tests_data_path + "monster_test.bfbs").c_str(),
                                true, &bfbsfile),
          true);

  // Verify it, just in case:
  flatbuffers::Verifier verifier(
      reinterpret_cast<const uint8_t*>(bfbsfile.c_str()), bfbsfile.length());
  TEST_EQ(reflection::VerifySchemaBuffer(verifier), true);

  // Make sure the schema is what we expect it to be.
  auto& schema = *reflection::GetSchema(bfbsfile.c_str());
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
  const flatbuffers::span<const uint8_t> flatbuf_span(flatbuf, length);
  std::vector<uint8_t> resizingbuf(flatbuf_span.begin(), flatbuf_span.end());
  // Find the field we want to modify.
  auto& name_field = *fields->LookupByKey("name");
  // Get the root.
  // This time we wrap the result from GetAnyRoot in a smartpointer that
  // will keep rroot valid as resizingbuf resizes.
  auto rroot = flatbuffers::piv(flatbuffers::GetAnyRoot(resizingbuf.data()),
                                resizingbuf);
  SetString(schema, "totally new string", GetFieldS(**rroot, name_field),
            &resizingbuf);
  // Here resizingbuf has changed, but rroot is still valid.
  TEST_EQ_STR(GetFieldS(**rroot, name_field)->c_str(), "totally new string");
  // Now lets extend a vector by 100 elements (10 -> 110).
  auto& inventory_field = *fields->LookupByKey("inventory");
  auto rinventory = flatbuffers::piv(
      flatbuffers::GetFieldV<uint8_t>(**rroot, inventory_field), resizingbuf);
  flatbuffers::ResizeVector<uint8_t>(schema, 110, 50, *rinventory,
                                     &resizingbuf);
  // rinventory still valid, so lets read from it.
  TEST_EQ(rinventory->Get(10), 50);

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
  // Add the contents of it to our existing FlatBuffer.
  // We do this last, so the pointer doesn't get invalidated (since it is
  // at the end of the buffer):
  auto string_ptr = flatbuffers::AddFlatBuffer(
      resizingbuf, stringfbb.GetBufferPointer(), stringfbb.GetSize());
  // Finally, set the new value in the vector.
  rtestarrayofstring->MutateOffset(2, string_ptr);
  TEST_EQ_STR(rtestarrayofstring->Get(0)->c_str(), "bob");
  TEST_EQ_STR(rtestarrayofstring->Get(2)->c_str(), "hank");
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
  auto root_offset = flatbuffers::CopyTable(
      fbb, schema, *root_table, *flatbuffers::GetAnyRoot(flatbuf), true);
  fbb.Finish(root_offset, MonsterIdentifier());
  // Test that it was copied correctly:
  AccessFlatBufferTest(fbb.GetBufferPointer(), fbb.GetSize());

  // Test buffer is valid using reflection as well
  TEST_EQ(flatbuffers::Verify(schema, *schema.root_table(),
                              fbb.GetBufferPointer(), fbb.GetSize()),
          true);

  // Additional hardening regression tests (all in-memory, no file deps).
  auto build_schema_and_buf = [](const char* fbs, const char* json,
                                 std::vector<uint8_t>* bfbs_out,
                                 std::vector<uint8_t>* data_out) {
    IDLOptions opts;
    opts.lang_to_generate = IDLOptions::kCpp;
    Parser parser(opts);
    TEST_EQ(parser.Parse(fbs), true);
    parser.Serialize();
    const flatbuffers::span<const uint8_t> bfbs_span(
        parser.builder_.GetBufferPointer(), parser.builder_.GetSize());
    bfbs_out->assign(bfbs_span.begin(), bfbs_span.end());
    if (json && data_out) {
      TEST_EQ(parser.ParseJson(json), true);
      const flatbuffers::span<const uint8_t> data_span(
          parser.builder_.GetBufferPointer(), parser.builder_.GetSize());
      data_out->assign(data_span.begin(), data_span.end());
    }
  };

  // 1. SetString shrinking by <8, >=8, and to empty (regression for
  //    ResizeContext erasing before str_start and corrupting/overflowing buf).
  {
    std::vector<uint8_t> bfbs, data;
    build_schema_and_buf(
        "table T { a: int = 7; s: string; b: string; } root_type T;",
        "{ a: 42, s: \"0123456789abcdef0123456789abcdef\", b: \"tail\" }",
        &bfbs, &data);
    const auto& s_schema = *reflection::GetSchema(bfbs.data());
    const auto& r_obj = *s_schema.root_table();
    const auto* a_field = r_obj.fields()->LookupByKey("a");
    const auto* s_field = r_obj.fields()->LookupByKey("s");
    const auto* b_field = r_obj.fields()->LookupByKey("b");

    // Shrink by 30 bytes (>= largest_scalar_t).
    SetString(s_schema, "hi", GetFieldS(*GetAnyRoot(data.data()), *s_field),
              &data);
    TEST_EQ(Verify(s_schema, r_obj, data.data(), data.size()), true);
    TEST_EQ(GetFieldI<int32_t>(*GetAnyRoot(data.data()), *a_field), 42);
    TEST_EQ_STR(GetFieldS(*GetAnyRoot(data.data()), *s_field)->c_str(), "hi");
    TEST_EQ_STR(GetFieldS(*GetAnyRoot(data.data()), *b_field)->c_str(), "tail");

    // Grow, then shrink by <8 bytes, then shrink all the way to "".
    SetString(s_schema, "medium_length_string",
              GetFieldS(*GetAnyRoot(data.data()), *s_field), &data);
    TEST_EQ(Verify(s_schema, r_obj, data.data(), data.size()), true);
    TEST_EQ_STR(GetFieldS(*GetAnyRoot(data.data()), *s_field)->c_str(),
                "medium_length_string");
    SetString(s_schema, "medium_length_s",
              GetFieldS(*GetAnyRoot(data.data()), *s_field), &data);
    TEST_EQ(Verify(s_schema, r_obj, data.data(), data.size()), true);
    TEST_EQ_STR(GetFieldS(*GetAnyRoot(data.data()), *s_field)->c_str(),
                "medium_length_s");
    SetString(s_schema, "", GetFieldS(*GetAnyRoot(data.data()), *s_field),
              &data);
    TEST_EQ(Verify(s_schema, r_obj, data.data(), data.size()), true);
    TEST_EQ_STR(GetFieldS(*GetAnyRoot(data.data()), *s_field)->c_str(), "");
    TEST_EQ_STR(GetFieldS(*GetAnyRoot(data.data()), *b_field)->c_str(), "tail");

    // Single long string near start of buffer shrunk by > start offset.
    std::vector<uint8_t> bfbs2, data2;
    build_schema_and_buf("table T { s: string; } root_type T;",
                         "{ s: "
                         "\"0123456789abcdef0123456789abcdef0123456789abcdef012"
                         "3456789abcdef\" }",
                         &bfbs2, &data2);
    const auto& s2 = *reflection::GetSchema(bfbs2.data());
    const auto* s2_field = s2.root_table()->fields()->LookupByKey("s");
    SetString(s2, "x", GetFieldS(*GetAnyRoot(data2.data()), *s2_field), &data2);
    TEST_EQ(Verify(s2, *s2.root_table(), data2.data(), data2.size()), true);
    TEST_EQ_STR(GetFieldS(*GetAnyRoot(data2.data()), *s2_field)->c_str(), "x");

    // Null and out-of-buffer string pointers are safely ignored.
    const std::vector<uint8_t> snapshot = data2;
    SetString(s2, "ignored", nullptr, &data2);
    SetString(s2, "ignored", GetFieldS(*GetAnyRoot(data.data()), *s_field),
              &data2);
    TEST_EQ(data2 == snapshot, true);
  }

  // 2. ResizeAnyVector / ResizeVector overflow, shrink, and AddFlatBuffer
  //    bounds checks.
  {
    std::vector<uint8_t> bfbs, data;
    build_schema_and_buf("table Root { v: [int]; } root_type Root;",
                         "{ v: [1, 2, 3, 4] }", &bfbs, &data);
    const auto& v_schema = *reflection::GetSchema(bfbs.data());
    const auto* v_field = v_schema.root_table()->fields()->LookupByKey("v");
    const std::vector<uint8_t> before_overflow = data;
    auto* vec = GetFieldV<int32_t>(*GetAnyRoot(data.data()), *v_field);
    // Overflowing element byte count must be rejected without modifying data.
    TEST_EQ(ResizeAnyVector(v_schema, 0x40000001u,
                            reinterpret_cast<const VectorOfAny*>(vec),
                            vec->size(), sizeof(int32_t), &data) == nullptr,
            true);
    TEST_EQ(data == before_overflow, true);
    // Shrinking a vector cleanly preserves verification and remaining elements.
    ResizeVector<int32_t>(v_schema, 1, 0, vec, &data);
    TEST_EQ(Verify(v_schema, *v_schema.root_table(), data.data(), data.size()),
            true);
    auto* shrunk = GetFieldV<int32_t>(*GetAnyRoot(data.data()), *v_field);
    TEST_EQ(shrunk->size(), 1u);
    TEST_EQ(shrunk->Get(0), 1);

    // AddFlatBuffer rejects null, short, and out-of-range root offsets.
    std::vector<uint8_t> target = data;
    const size_t orig_size = target.size();
    TEST_EQ(AddFlatBuffer(target, nullptr, 16) == nullptr, true);
    const uint8_t short_buf[2] = {0, 0};
    TEST_EQ(AddFlatBuffer(target, short_buf, sizeof(short_buf)) == nullptr,
            true);
    const uint8_t bad_root[8] = {0xff, 0, 0, 0, 0, 0, 0, 0};
    TEST_EQ(AddFlatBuffer(target, bad_root, sizeof(bad_root)) == nullptr, true);
    TEST_EQ(target.size(), orig_size);
  }

  // 3. CopyTable & ResizeContext with unions holding strings/structs,
  //    vectors of unions, and 8-byte-aligned struct vectors.
  {
    std::vector<uint8_t> bfbs, data;
    build_schema_and_buf(
        "table A { x: int; } "
        "struct Pt { x: int; y: int; } "
        "union U { A, Pt, S: string } "
        "table Root { name: string; u_str: U; u_st: U; us: [U]; } "
        "root_type Root;",
        "{ name: \"a\", u_str_type: \"S\", u_str: \"hello\", "
        "  u_st_type: \"Pt\", u_st: { x: 11, y: 22 }, "
        "  us_type: [\"A\", \"Pt\", \"S\"], "
        "  us: [{ x: 99 }, { x: 3, y: 4 }, \"world\"] }",
        &bfbs, &data);
    const auto& u_schema = *reflection::GetSchema(bfbs.data());
    const auto& u_root = *u_schema.root_table();
    TEST_EQ(Verify(u_schema, u_root, data.data(), data.size()), true);

    // CopyTable must accurately copy string unions, struct unions, and
    // heterogeneous vectors of unions.
    FlatBufferBuilder copy_fbb;
    auto copied =
        CopyTable(copy_fbb, u_schema, u_root, *GetAnyRoot(data.data()), true);
    copy_fbb.Finish(copied);
    TEST_EQ(Verify(u_schema, u_root, copy_fbb.GetBufferPointer(),
                   copy_fbb.GetSize()),
            true);
    const auto* copied_root = GetAnyRoot(copy_fbb.GetBufferPointer());
    const auto* u_str_field = u_root.fields()->LookupByKey("u_str");
    TEST_EQ_STR(
        reinterpret_cast<const String*>(GetFieldT(*copied_root, *u_str_field))
            ->c_str(),
        "hello");

    // SetString resizing with string/struct unions present must succeed.
    const auto* name_f = u_root.fields()->LookupByKey("name");
    SetString(u_schema, "a_much_longer_string_name",
              GetFieldS(*GetAnyRoot(data.data()), *name_f), &data);
    TEST_EQ(Verify(u_schema, u_root, data.data(), data.size()), true);
    TEST_EQ_STR(GetFieldS(*GetAnyRoot(data.data()), *name_f)->c_str(),
                "a_much_longer_string_name");

    // Straddling union-vector resize: serialize union element before string,
    // then union vector after string so resizing the string shifts offsets.
    std::vector<uint8_t> uv_bfbs;
    build_schema_and_buf(
        "table A { x: int; } union U { A } "
        "table Root { name: string; us: [U]; } root_type Root;",
        nullptr, &uv_bfbs, nullptr);
    const auto& uv_schema = *reflection::GetSchema(uv_bfbs.data());
    FlatBufferBuilder uv_fbb;
    const auto a_start = uv_fbb.StartTable();
    uv_fbb.AddElement<int32_t>(4, 77, 0);
    const auto a_off = uv_fbb.EndTable(a_start);
    const auto n_off = uv_fbb.CreateString("mid");
    const uint8_t utypes[1] = {1};
    const auto utypes_off = uv_fbb.CreateVector(utypes, 1);
    std::vector<Offset<void>> uvals;
    uvals.push_back(Offset<void>(a_off));
    const auto uvals_off = uv_fbb.CreateVector(uvals);
    const auto r_start = uv_fbb.StartTable();
    uv_fbb.AddOffset(4, n_off);
    uv_fbb.AddOffset(6, utypes_off);
    uv_fbb.AddOffset(8, uvals_off);
    uv_fbb.Finish(Offset<Table>(uv_fbb.EndTable(r_start)));
    const flatbuffers::span<const uint8_t> uv_span(uv_fbb.GetBufferPointer(),
                                                   uv_fbb.GetSize());
    std::vector<uint8_t> uv_data(uv_span.begin(), uv_span.end());
    const auto* uv_name = uv_schema.root_table()->fields()->LookupByKey("name");
    SetString(uv_schema, "much_longer_string_in_the_middle_of_buffer",
              GetFieldS(*GetAnyRoot(uv_data.data()), *uv_name), &uv_data);
    TEST_EQ(Verify(uv_schema, *uv_schema.root_table(), uv_data.data(),
                   uv_data.size()),
            true);

    // CopyTable must preserve 8-byte alignment for vectors of 8-byte structs.
    std::vector<uint8_t> sv_bfbs, sv_data;
    build_schema_and_buf(
        "struct D { v: double; } table Root { pad: ubyte; ds: [D]; } "
        "root_type Root;",
        "{ pad: 1, ds: [{ v: 1.5 }, { v: 2.5 }] }", &sv_bfbs, &sv_data);
    const auto& sv_schema = *reflection::GetSchema(sv_bfbs.data());
    FlatBufferBuilder sv_fbb;
    (void)sv_fbb.CreateString("x");  // Offset alignment by 4 mod 8.
    auto sv_off = CopyTable(sv_fbb, sv_schema, *sv_schema.root_table(),
                            *GetAnyRoot(sv_data.data()));
    sv_fbb.Finish(sv_off);
    TEST_EQ(Verify(sv_schema, *sv_schema.root_table(),
                   sv_fbb.GetBufferPointer(), sv_fbb.GetSize()),
            true);
    const auto* ds_field = sv_schema.root_table()->fields()->LookupByKey("ds");
    const auto* ds_vec =
        GetFieldAnyV(*GetAnyRoot(sv_fbb.GetBufferPointer()), *ds_field);
    const size_t ds_offset =
        static_cast<size_t>(ds_vec->Data() - sv_fbb.GetBufferPointer());
    TEST_EQ(ds_offset % 8, 0u);
  }

  // 4. Verify & VerifySizePrefixed hardening against untrusted buffers and
  //    malformed binary schemas.
  {
    std::vector<uint8_t> bfbs, data;
    build_schema_and_buf(
        "table Child { x: int; } "
        "table Root { req_s: string (required); c: Child; } root_type Root;",
        "{ req_s: \"ok\", c: { x: 1 } }", &bfbs, &data);
    const auto& v_schema = *reflection::GetSchema(bfbs.data());
    const auto& v_root = *v_schema.root_table();
    TEST_EQ(Verify(v_schema, v_root, data.data(), data.size()), true);

    // Null and truncated buffers for Verify / VerifySizePrefixed.
    TEST_EQ(Verify(v_schema, v_root, nullptr, 0), false);
    TEST_EQ(Verify(v_schema, v_root, nullptr, 16), false);
    TEST_EQ(VerifySizePrefixed(v_schema, v_root, nullptr, 0), false);
    const uint8_t tiny[4] = {16, 0, 0, 0};
    TEST_EQ(Verify(v_schema, v_root, tiny, 2), false);
    TEST_EQ(Verify(v_schema, v_root, tiny, 4), false);
    TEST_EQ(VerifySizePrefixed(v_schema, v_root, tiny, 4), false);

    // Valid size-prefixed buffer passes; truncated or oversized prefix fails.
    FlatBufferBuilder sp_fbb;
    auto sp_root =
        CopyTable(sp_fbb, v_schema, v_root, *GetAnyRoot(data.data()));
    sp_fbb.FinishSizePrefixed(sp_root);
    TEST_EQ(VerifySizePrefixed(v_schema, v_root, sp_fbb.GetBufferPointer(),
                               sp_fbb.GetSize()),
            true);
    const flatbuffers::span<const uint8_t> sp_span(sp_fbb.GetBufferPointer(),
                                                   sp_fbb.GetSize());
    std::vector<uint8_t> bad_sp(sp_span.begin(), sp_span.end());
    WriteScalar<uoffset_t>(bad_sp.data(), 0xffffffffu);
    TEST_EQ(VerifySizePrefixed(v_schema, v_root, bad_sp.data(), bad_sp.size()),
            false);

    // Out-of-bounds table field vtable slot must be rejected without OOB read.
    std::vector<uint8_t> bad_tbl = data;
    const auto* bad_root = GetAnyRoot(bad_tbl.data());
    const size_t vt_off =
        static_cast<size_t>(bad_root->GetVTable() - bad_tbl.data());
    const auto* c_field = v_root.fields()->LookupByKey("c");
    const flatbuffers::span<uint8_t> bad_tbl_span(bad_tbl.data(),
                                                  bad_tbl.size());
    WriteScalar<voffset_t>(&bad_tbl_span[vt_off + c_field->offset()], 0x7fff);
    TEST_EQ(Verify(v_schema, v_root, bad_tbl.data(), bad_tbl.size()), false);

    // Missing required string field must fail Verify.
    std::vector<uint8_t> missing_req = data;
    const auto* req_root = GetAnyRoot(missing_req.data());
    const size_t req_vt_off =
        static_cast<size_t>(req_root->GetVTable() - missing_req.data());
    const auto* req_s_field = v_root.fields()->LookupByKey("req_s");
    const flatbuffers::span<uint8_t> req_span(missing_req.data(),
                                              missing_req.size());
    WriteScalar<voffset_t>(&req_span[req_vt_off + req_s_field->offset()], 0);
    TEST_EQ(Verify(v_schema, v_root, missing_req.data(), missing_req.size()),
            false);

    // Sparse union enum values, OOB union vtable slot, missing union string
    // value, and union vector missing *_type companion vector.
    std::vector<uint8_t> su_bfbs, su_data;
    build_schema_and_buf(
        "table A { x: int; } union U { A = 5, S: string = 10 } "
        "table Root { u: U; us: [U]; } root_type Root;",
        "{ u_type: \"S\", u: \"hi\", us_type: [\"A\"], us: [{ x: 7 }] }",
        &su_bfbs, &su_data);
    const auto& su_schema = *reflection::GetSchema(su_bfbs.data());
    const auto& su_root = *su_schema.root_table();
    TEST_EQ(Verify(su_schema, su_root, su_data.data(), su_data.size()), true);

    // Missing string payload for non-NONE union discriminant must fail.
    std::vector<uint8_t> su_missing_val = su_data;
    const auto* su_r1 = GetAnyRoot(su_missing_val.data());
    const size_t su_vt1 =
        static_cast<size_t>(su_r1->GetVTable() - su_missing_val.data());
    const auto* u_f = su_root.fields()->LookupByKey("u");
    const flatbuffers::span<uint8_t> su_span1(su_missing_val.data(),
                                              su_missing_val.size());
    WriteScalar<voffset_t>(&su_span1[su_vt1 + u_f->offset()], 0);
    TEST_EQ(Verify(su_schema, su_root, su_missing_val.data(),
                   su_missing_val.size()),
            false);

    // OOB u_type vtable offset must fail without OOB read.
    std::vector<uint8_t> su_oob_utype = su_data;
    const auto* su_r2 = GetAnyRoot(su_oob_utype.data());
    const size_t su_vt2 =
        static_cast<size_t>(su_r2->GetVTable() - su_oob_utype.data());
    const auto* ut_f = su_root.fields()->LookupByKey("u_type");
    const flatbuffers::span<uint8_t> su_span2(su_oob_utype.data(),
                                              su_oob_utype.size());
    WriteScalar<voffset_t>(&su_span2[su_vt2 + ut_f->offset()], 0x7fff);
    TEST_EQ(
        Verify(su_schema, su_root, su_oob_utype.data(), su_oob_utype.size()),
        false);

    // Missing us_type companion vector on union vector must fail without SEGV.
    std::vector<uint8_t> su_null_tvec = su_data;
    const auto* su_r3 = GetAnyRoot(su_null_tvec.data());
    const size_t su_vt3 =
        static_cast<size_t>(su_r3->GetVTable() - su_null_tvec.data());
    const auto* ust_f = su_root.fields()->LookupByKey("us_type");
    const flatbuffers::span<uint8_t> su_span3(su_null_tvec.data(),
                                              su_null_tvec.size());
    WriteScalar<voffset_t>(&su_span3[su_vt3 + ust_f->offset()], 0);
    TEST_EQ(
        Verify(su_schema, su_root, su_null_tvec.data(), su_null_tvec.size()),
        false);

    // Malformed .bfbs struct with bytesize == 0 in vector must fail cleanly
    // (no divide-by-zero in Verifier::VerifyVectorOrString).
    std::vector<uint8_t> zs_bfbs, zs_data;
    build_schema_and_buf(
        "struct S { x: int; } table Root { ss: [S]; } "
        "root_type Root;",
        "{ ss: [{ x: 1 }] }", &zs_bfbs, &zs_data);
    auto* zs_schema =
        const_cast<reflection::Schema*>(reflection::GetSchema(zs_bfbs.data()));
    auto* zs_obj =
        const_cast<reflection::Object*>(zs_schema->objects()->LookupByKey("S"));
    reinterpret_cast<Table*>(zs_obj)->SetField<int32_t>(
        reflection::Object::VT_BYTESIZE, 0, 0);
    TEST_EQ(Verify(*zs_schema, *zs_schema->root_table(), zs_data.data(),
                   zs_data.size()),
            false);
  }

  // 5. ForAllFields sparse IDs, SetAnyFieldI/F on absent non-64-bit scalars,
  //    NaN/Inf float-to-int conversions, GetTypeSizeInline/vector elem bounds,
  //    and pointer_inside_vector null/external guards.
  {
    std::vector<uint8_t> bfbs, data;
    build_schema_and_buf(
        "table Root { "
        "  hp: short = 100; "
        "  opt_i: int = null; "
        "  f: float = 1.5; "
        "  v: [int]; "
        "  strs: [string]; "
        "} root_type Root;",
        "{ f: 2.0, v: [10, 20], strs: [\"alpha\", \"beta\"] }", &bfbs, &data);
    auto* mschema =
        const_cast<reflection::Schema*>(reflection::GetSchema(bfbs.data()));
    const auto* hp_f = mschema->root_table()->fields()->LookupByKey("hp");
    const auto* opt_f = mschema->root_table()->fields()->LookupByKey("opt_i");
    const auto* f_f = mschema->root_table()->fields()->LookupByKey("f");
    const auto* v_f = mschema->root_table()->fields()->LookupByKey("v");
    const auto* strs_f = mschema->root_table()->fields()->LookupByKey("strs");

    // Absent non-64-bit scalar default check must not assert.
    auto* rt = GetAnyRoot(data.data());
    TEST_EQ(SetAnyFieldI(rt, *hp_f, 100), true);
    TEST_EQ(SetAnyFieldI(rt, *hp_f, 200), false);
    TEST_EQ(SetAnyFieldF(rt, *hp_f, 100.0), true);
    TEST_EQ(SetAnyFieldF(rt, *hp_f, 101.0), false);
    // Absent optional scalar field returns false even for 0.
    TEST_EQ(SetAnyFieldI(rt, *opt_f, 0), false);
    TEST_EQ(SetField<int32_t>(rt, *opt_f, 0), false);
    TEST_EQ(SetAnyFieldS(rt, *hp_f, nullptr), false);

    // NaN and out-of-range float conversions must not trigger UBSan.
    TEST_EQ(SetField<float>(rt, *f_f, std::numeric_limits<float>::quiet_NaN()),
            true);
    TEST_EQ(GetAnyFieldI(*rt, *f_f), 0);
    SetAnyFieldF(rt, *f_f, 1e300);
    TEST_EQ(std::isinf(GetAnyFieldF(*rt, *f_f)), true);
    TEST_EQ(GetAnyFieldI(*rt, *f_f), (std::numeric_limits<int64_t>::max)());
    SetAnyFieldF(rt, *f_f, -1e300);
    TEST_EQ(GetAnyFieldI(*rt, *f_f), (std::numeric_limits<int64_t>::min)());
    TEST_EQ(GetAnyValueI(reflection::Int, nullptr), 0);
    TEST_EQ(GetAnyValueF(reflection::Double, nullptr), 0.0);
    TEST_EQ_STR(GetAnyValueS(reflection::String, nullptr, nullptr, -1).c_str(),
                "");

    // Bounds-checked vector element helpers + template instantiations.
    auto* v_any = GetFieldAnyV(*rt, *v_f);
    TEST_EQ(GetAnyVectorElemI(v_any, reflection::Int, 0), 10);
    TEST_EQ(GetAnyVectorElemI(v_any, reflection::Int, 1), 20);
    TEST_EQ(GetAnyVectorElemI(v_any, reflection::Int, 999), 0);
    TEST_EQ(GetAnyVectorElemF(v_any, reflection::Int, 999), 0.0);
    TEST_EQ_STR(GetAnyVectorElemS(v_any, reflection::Int, 999).c_str(), "");
    TEST_EQ(GetAnyVectorElemI(nullptr, reflection::Int, 0), 0);
    SetAnyVectorElemI(v_any, reflection::Int, 1, 35);
    TEST_EQ(GetAnyVectorElemI(v_any, reflection::Int, 1), 35);
    SetAnyVectorElemI(v_any, reflection::Int, 999, 77);
    const auto* elem_addr =
        GetAnyVectorElemAddressOf<const int32_t>(v_any, 0, sizeof(int32_t));
    TEST_NOTNULL(elem_addr);
    TEST_EQ(ReadScalar<int32_t>(elem_addr), 10);
    TEST_EQ(GetAnyVectorElemAddressOf<const int32_t>(
                v_any, 999, sizeof(int32_t)) == nullptr,
            true);
    auto* strs_any = GetFieldAnyV(*rt, *strs_f);
    const auto* s0 = GetAnyVectorElemPointer<const String>(strs_any, 0);
    TEST_NOTNULL(s0);
    TEST_EQ_STR(s0->c_str(), "alpha");
    TEST_EQ(GetAnyVectorElemPointer<const String>(strs_any, 999) == nullptr,
            true);

    // GetTypeSizeInline bounds checks on negative / out-of-range type_index.
    TEST_EQ(GetTypeSizeInline(reflection::Obj, -1, *mschema),
            sizeof(uoffset_t));
    TEST_EQ(GetTypeSizeInline(reflection::Obj, 999, *mschema),
            sizeof(uoffset_t));

    // pointer_inside_vector safely handles nullptr and external pointers.
    auto null_piv = flatbuffers::piv<Table>(nullptr, data);
    TEST_EQ(*null_piv == nullptr, true);
    uint8_t external_byte = 0;
    auto ext_piv = flatbuffers::piv(&external_byte, data);
    TEST_EQ(*ext_piv == nullptr, true);

    // ForAllFields with sparse out-of-range field ID must not overflow heap.
    auto* mut_field = const_cast<reflection::Field*>(
        mschema->root_table()->fields()->LookupByKey("strs"));
    reinterpret_cast<Table*>(mut_field)->SetField<uint16_t>(
        reflection::Field::VT_ID, 500, 0);
    std::vector<uint16_t> visited_ids;
    ForAllFields(mschema->root_table(), false,
                 [&visited_ids](const reflection::Field* f) {
                   visited_ids.push_back(f->id());
                 });
    TEST_EQ(visited_ids.size(), 5u);
    TEST_EQ(visited_ids.back(), 500);
    std::vector<uint16_t> rev_ids;
    ForAllFields(
        mschema->root_table(), true,
        [&rev_ids](const reflection::Field* f) { rev_ids.push_back(f->id()); });
    TEST_EQ(rev_ids.size(), 5u);
    TEST_EQ(rev_ids.front(), 500);
    ForAllFields(nullptr, false, [](const reflection::Field*) {});
  }

  // 6. ResizeContext preceding-vtable sign fix and Vector64/offset64 Verify.
  {
    std::vector<uint8_t> pv_bfbs;
    build_schema_and_buf(
        "table Item { x: int; } "
        "table Root { s: string; item: Item; } root_type Root;",
        nullptr, &pv_bfbs, nullptr);
    const auto& pv_schema = *reflection::GetSchema(pv_bfbs.data());
    std::vector<uint8_t> pv_buf(64, 0);
    const flatbuffers::span<uint8_t> pv(pv_buf.data(), pv_buf.size());
    // Layout: Item vtable at [4..10) precedes string s at [36..44) and Item
    // table at [56..64), so resizing s straddles Item's preceding vtable.
    WriteScalar<uoffset_t>(&pv[0], 16);
    WriteScalar<voffset_t>(&pv[4], 6);
    WriteScalar<voffset_t>(&pv[6], 8);
    WriteScalar<voffset_t>(&pv[8], 4);
    WriteScalar<soffset_t>(&pv[16], 16 - 28);
    WriteScalar<uoffset_t>(&pv[20], 36 - 20);
    WriteScalar<uoffset_t>(&pv[24], 56 - 24);
    WriteScalar<voffset_t>(&pv[28], 8);
    WriteScalar<voffset_t>(&pv[30], 12);
    WriteScalar<voffset_t>(&pv[32], 4);
    WriteScalar<voffset_t>(&pv[34], 8);
    WriteScalar<uoffset_t>(&pv[36], 3);
    pv[40] = 'a';
    pv[41] = 'b';
    pv[42] = 'c';
    pv[43] = '\0';
    WriteScalar<soffset_t>(&pv[56], 56 - 4);
    WriteScalar<int32_t>(&pv[60], 12345);
    TEST_EQ(Verify(pv_schema, *pv_schema.root_table(), pv_buf.data(),
                   pv_buf.size()),
            true);
    const auto* s_f = pv_schema.root_table()->fields()->LookupByKey("s");
    const auto* item_f = pv_schema.root_table()->fields()->LookupByKey("item");
    const auto* item_obj = pv_schema.objects()->LookupByKey("Item");
    const auto* x_f = item_obj->fields()->LookupByKey("x");
    SetString(pv_schema, "a_much_longer_string_between_vtable_and_table",
              GetFieldS(*GetAnyRoot(pv_buf.data()), *s_f), &pv_buf);
    TEST_EQ(Verify(pv_schema, *pv_schema.root_table(), pv_buf.data(),
                   pv_buf.size()),
            true);
    const auto* item_t = GetFieldT(*GetAnyRoot(pv_buf.data()), *item_f);
    TEST_NOTNULL(item_t);
    TEST_EQ(GetFieldI<int32_t>(*item_t, *x_f), 12345);

    // Vector64 & offset64 reflection verification (valid and truncated).
    std::vector<uint8_t> v64_bfbs;
    build_schema_and_buf(
        "table Root64 { far_s: string (offset64); big: [ubyte] (vector64); } "
        "root_type Root64;",
        nullptr, &v64_bfbs, nullptr);
    const auto& v64_schema = *reflection::GetSchema(v64_bfbs.data());
    FlatBufferBuilder64 fbb64;
    const std::vector<uint8_t> payload = {1, 2, 3, 4, 5, 6, 7, 8};
    const auto big_off = fbb64.CreateVector64(payload);
    const auto far_s = fbb64.CreateString<Offset64>("far");
    const auto r64_start = fbb64.StartTable();
    fbb64.AddOffset(4, far_s);
    fbb64.AddOffset(6, big_off);
    fbb64.Finish(Offset<Table>(fbb64.EndTable(r64_start)));
    TEST_EQ(Verify(v64_schema, *v64_schema.root_table(),
                   fbb64.GetBufferPointer(), fbb64.GetSize()),
            true);
    TEST_EQ(Verify(v64_schema, *v64_schema.root_table(),
                   fbb64.GetBufferPointer(), fbb64.GetSize() - 1),
            false);
  }

  // 7. Crafted union companion vtable slots, multi-element union vectors with
  //    NONE elements in CopyTable, and kMaxReflectionDepth in table/union
  //    vectors.
  {
    // Minimal 12-byte FlatBuffer whose 4-byte vtable ends at byte 12 (root=4,
    // table at [4..8) with vtable_rel=-4, vtable at [8..12) with vtsize=4,
    // table_size=4).
    std::vector<uint8_t> min_buf(12, 0);
    const flatbuffers::span<uint8_t> min_span(min_buf.data(), min_buf.size());
    WriteScalar<uoffset_t>(&min_span[0], 4);
    WriteScalar<soffset_t>(&min_span[4], -4);
    WriteScalar<voffset_t>(&min_span[8], 4);
    WriteScalar<voffset_t>(&min_span[10], 4);

    // Crafted u_type.offset = 3 (odd/small vtable offset) must be rejected in
    // VerifyObject without reading past the 4-byte vtable, and CopyTable must
    // bail out cleanly.
    std::vector<uint8_t> bad_ut_bfbs;
    build_schema_and_buf(
        "table A { x: int; } union U { A } "
        "table Root { u: U; } root_type Root;",
        nullptr, &bad_ut_bfbs, nullptr);
    auto* bad_ut_schema = const_cast<reflection::Schema*>(
        reflection::GetSchema(bad_ut_bfbs.data()));
    auto* bad_ut_field = const_cast<reflection::Field*>(
        bad_ut_schema->root_table()->fields()->LookupByKey("u_type"));
    TEST_NOTNULL(bad_ut_field);
    reinterpret_cast<Table*>(bad_ut_field)
        ->SetField<voffset_t>(reflection::Field::VT_OFFSET, 3, 0);
    TEST_EQ(Verify(*bad_ut_schema, *bad_ut_schema->root_table(), min_buf.data(),
                   min_buf.size()),
            false);
    FlatBufferBuilder bad_ut_fbb;
    TEST_EQ(CopyTable(bad_ut_fbb, *bad_ut_schema, *bad_ut_schema->root_table(),
                      *GetAnyRoot(min_buf.data()))
                .IsNull(),
            true);

    // Crafted us_type.offset = 3 (union vector companion odd/small vtable
    // offset) must be rejected in VerifyVector without reading past the vtable.
    std::vector<uint8_t> bad_uvt_bfbs;
    build_schema_and_buf(
        "table A { x: int; } union U { A } "
        "table Root { us: [U]; } root_type Root;",
        nullptr, &bad_uvt_bfbs, nullptr);
    auto* bad_uvt_schema = const_cast<reflection::Schema*>(
        reflection::GetSchema(bad_uvt_bfbs.data()));
    auto* bad_uvt_field = const_cast<reflection::Field*>(
        bad_uvt_schema->root_table()->fields()->LookupByKey("us_type"));
    TEST_NOTNULL(bad_uvt_field);
    reinterpret_cast<Table*>(bad_uvt_field)
        ->SetField<voffset_t>(reflection::Field::VT_OFFSET, 3, 0);
    TEST_EQ(Verify(*bad_uvt_schema, *bad_uvt_schema->root_table(),
                   min_buf.data(), min_buf.size()),
            false);

    // CopyTable on a valid buffer containing a multi-element union vector with
    // a NONE element ([A, NONE, B]) must preserve Verify() == true, element
    // order, and exact values.
    std::vector<uint8_t> none_uv_bfbs;
    build_schema_and_buf(
        "table A { x: int; } table B { y: int; } union U { A, B } "
        "table Root { us: [U]; } root_type Root;",
        nullptr, &none_uv_bfbs, nullptr);
    const auto& none_uv_schema = *reflection::GetSchema(none_uv_bfbs.data());
    const auto& none_uv_root = *none_uv_schema.root_table();
    const auto* us_type_f = none_uv_root.fields()->LookupByKey("us_type");
    const auto* us_f = none_uv_root.fields()->LookupByKey("us");
    const auto* a_obj = none_uv_schema.objects()->LookupByKey("A");
    const auto* b_obj = none_uv_schema.objects()->LookupByKey("B");
    const auto* x_f = a_obj->fields()->LookupByKey("x");
    const auto* y_f = b_obj->fields()->LookupByKey("y");
    FlatBufferBuilder src_fbb;
    const auto a_start = src_fbb.StartTable();
    src_fbb.AddElement<int32_t>(x_f->offset(), 101, 0);
    const auto a_off = src_fbb.EndTable(a_start);
    const auto b_start = src_fbb.StartTable();
    src_fbb.AddElement<int32_t>(y_f->offset(), 202, 0);
    const auto b_off = src_fbb.EndTable(b_start);
    const std::vector<uint8_t> utypes_vec = {1, 0, 2};
    const auto utypes_off = src_fbb.CreateVector(utypes_vec);
    src_fbb.StartVector<uoffset_t>(3);
    src_fbb.PushElement(Offset<void>(b_off));
    src_fbb.PushElement<uoffset_t>(0);
    src_fbb.PushElement(Offset<void>(a_off));
    const auto uvals_off = src_fbb.EndVector(3);
    const auto root_start = src_fbb.StartTable();
    src_fbb.AddOffset(us_type_f->offset(), utypes_off);
    src_fbb.AddOffset(us_f->offset(), Offset<void>(uvals_off));
    src_fbb.Finish(Offset<Table>(src_fbb.EndTable(root_start)));
    TEST_EQ(Verify(none_uv_schema, none_uv_root, src_fbb.GetBufferPointer(),
                   src_fbb.GetSize()),
            true);

    FlatBufferBuilder copy_none_fbb;
    const auto copied_none =
        CopyTable(copy_none_fbb, none_uv_schema, none_uv_root,
                  *GetAnyRoot(src_fbb.GetBufferPointer()), true);
    TEST_EQ(copied_none.IsNull(), false);
    copy_none_fbb.Finish(copied_none);
    TEST_EQ(Verify(none_uv_schema, none_uv_root,
                   copy_none_fbb.GetBufferPointer(), copy_none_fbb.GetSize()),
            true);
    const auto* copied_none_root = GetAnyRoot(copy_none_fbb.GetBufferPointer());
    const auto* copied_types =
        GetFieldV<uint8_t>(*copied_none_root, *us_type_f);
    const auto* copied_vals = GetFieldAnyV(*copied_none_root, *us_f);
    TEST_NOTNULL(copied_types);
    TEST_NOTNULL(copied_vals);
    TEST_EQ(copied_types->size(), 3u);
    TEST_EQ(copied_vals->size(), 3u);
    TEST_EQ(copied_types->Get(0), 1u);
    TEST_EQ(copied_types->Get(1), 0u);
    TEST_EQ(copied_types->Get(2), 2u);
    const auto* elem0 = GetAnyVectorElemPointer<const Table>(copied_vals, 0);
    const auto* elem1 = GetAnyVectorElemPointer<const Table>(copied_vals, 1);
    const auto* elem2 = GetAnyVectorElemPointer<const Table>(copied_vals, 2);
    TEST_NOTNULL(elem0);
    TEST_EQ(elem1 == nullptr, true);
    TEST_NOTNULL(elem2);
    TEST_EQ(GetFieldI<int32_t>(*elem0, *x_f), 101);
    TEST_EQ(GetFieldI<int32_t>(*elem2, *y_f), 202);

    // CopyTable on a 65-deep nested table-in-vector chain must hit
    // kMaxReflectionDepth and bail out cleanly without SIGABRT or corrupt
    // offsets.
    std::vector<uint8_t> deep_bfbs;
    build_schema_and_buf("table Node { kids: [Node]; } root_type Node;",
                         nullptr, &deep_bfbs, nullptr);
    const auto& deep_schema = *reflection::GetSchema(deep_bfbs.data());
    const auto& deep_root = *deep_schema.root_table();
    const auto* kids_f = deep_root.fields()->LookupByKey("kids");
    FlatBufferBuilder deep_fbb;
    uoffset_t cur_node = 0;
    for (int depth = 0; depth < 65; ++depth) {
      uoffset_t kids_off = 0;
      if (cur_node) {
        std::vector<Offset<Table>> kids;
        kids.push_back(Offset<Table>(cur_node));
        kids_off = deep_fbb.CreateVector(kids).o;
      }
      const auto n_start = deep_fbb.StartTable();
      if (kids_off)
        deep_fbb.AddOffset(kids_f->offset(), Offset<void>(kids_off));
      cur_node = deep_fbb.EndTable(n_start);
    }
    deep_fbb.Finish(Offset<Table>(cur_node));
    TEST_EQ(Verify(deep_schema, deep_root, deep_fbb.GetBufferPointer(),
                   deep_fbb.GetSize(), /*max_depth=*/128),
            true);
    FlatBufferBuilder deep_copy_fbb;
    TEST_EQ(CopyTable(deep_copy_fbb, deep_schema, deep_root,
                      *GetAnyRoot(deep_fbb.GetBufferPointer()))
                .IsNull(),
            true);

    // Same depth bound check for a 65-deep nested union-vector chain.
    std::vector<uint8_t> deep_uv_bfbs;
    build_schema_and_buf(
        "union U { Node } table Node { u: [U]; } root_type Node;", nullptr,
        &deep_uv_bfbs, nullptr);
    const auto& deep_uv_schema = *reflection::GetSchema(deep_uv_bfbs.data());
    const auto& deep_uv_root = *deep_uv_schema.root_table();
    const auto* deep_ut_f = deep_uv_root.fields()->LookupByKey("u_type");
    const auto* deep_u_f = deep_uv_root.fields()->LookupByKey("u");
    FlatBufferBuilder deep_uv_fbb;
    uoffset_t cur_uv_node = 0;
    for (int depth = 0; depth < 65; ++depth) {
      uoffset_t types_off = 0;
      uoffset_t vals_off = 0;
      if (cur_uv_node) {
        const std::vector<uint8_t> ts = {1};
        types_off = deep_uv_fbb.CreateVector(ts).o;
        std::vector<Offset<void>> vs;
        vs.push_back(Offset<void>(cur_uv_node));
        vals_off = deep_uv_fbb.CreateVector(vs).o;
      }
      const auto n_start = deep_uv_fbb.StartTable();
      if (types_off) {
        deep_uv_fbb.AddOffset(deep_ut_f->offset(), Offset<void>(types_off));
      }
      if (vals_off) {
        deep_uv_fbb.AddOffset(deep_u_f->offset(), Offset<void>(vals_off));
      }
      cur_uv_node = deep_uv_fbb.EndTable(n_start);
    }
    deep_uv_fbb.Finish(Offset<Table>(cur_uv_node));
    TEST_EQ(Verify(deep_uv_schema, deep_uv_root, deep_uv_fbb.GetBufferPointer(),
                   deep_uv_fbb.GetSize(), /*max_depth=*/128),
            true);
    FlatBufferBuilder deep_uv_copy_fbb;
    TEST_EQ(CopyTable(deep_uv_copy_fbb, deep_uv_schema, deep_uv_root,
                      *GetAnyRoot(deep_uv_fbb.GetBufferPointer()))
                .IsNull(),
            true);
  }

  // Verify GetAnyVectorElemPointer and FollowRelativeOffset reject offsets
  // >= FLATBUFFERS_MAX_BUFFER_SIZE (preventing 32-bit pointer wrap-around on
  // values such as 0xfffffffe).
  {
    std::vector<uoffset_t> fake_vec = {
        EndianScalar(static_cast<uoffset_t>(3)),
        EndianScalar(static_cast<uoffset_t>(FLATBUFFERS_MAX_BUFFER_SIZE)),
        EndianScalar(static_cast<uoffset_t>(0xfffffffeU)),
        EndianScalar(static_cast<uoffset_t>(0xffffffffU)),
    };
    const auto* vec = reinterpret_cast<const VectorOfAny*>(fake_vec.data());
    TEST_NULL(GetAnyVectorElemPointer<const String>(vec, 0));
    TEST_NULL(GetAnyVectorElemPointer<const String>(vec, 1));
    TEST_NULL(GetAnyVectorElemPointer<const String>(vec, 2));
    TEST_EQ_STR(GetAnyValueS(reflection::String,
                             reinterpret_cast<const uint8_t*>(&fake_vec[1]),
                             nullptr, -1)
                    .c_str(),
                "");
    TEST_EQ_STR(GetAnyValueS(reflection::String,
                             reinterpret_cast<const uint8_t*>(&fake_vec[2]),
                             nullptr, -1)
                    .c_str(),
                "");
    TEST_EQ_STR(GetAnyValueS(reflection::String,
                             reinterpret_cast<const uint8_t*>(&fake_vec[3]),
                             nullptr, -1)
                    .c_str(),
                "");
  }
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
