#include "reflection_test.h"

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
  std::vector<uint8_t> resizingbuf(flatbuf, flatbuf + length);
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

  // Verify table field vtable offsets in reflection::Verify and CopyTable.
  {
    struct ReflectionTableFieldOffsetTests {
      static bool PatchFieldOffset(std::vector<uint8_t>& schema_buf,
                                   const char* object_name,
                                   const char* field_name,
                                   voffset_t new_offset) {
        const auto* s = reflection::GetSchema(schema_buf.data());
        if (!s || !s->objects()) return false;
        const auto* obj = s->objects()->LookupByKey(object_name);
        if (!obj || !obj->fields()) return false;
        const auto* fld = obj->fields()->LookupByKey(field_name);
        if (!fld) return false;
        const auto* fld_tbl = reinterpret_cast<const flatbuffers::Table*>(fld);
        const auto off_pos =
            fld_tbl->GetOptionalFieldOffset(reflection::Field::VT_OFFSET);
        if (!off_pos) return false;
        const size_t byte_pos =
            static_cast<size_t>(reinterpret_cast<const uint8_t*>(fld_tbl) -
                                schema_buf.data()) +
            off_pos;
        flatbuffers::WriteScalar<voffset_t>(schema_buf.data() + byte_pos,
                                            new_offset);
        return true;
      }

      static std::vector<uint8_t> BuildSyntheticSchema(
          uint32_t field_count, voffset_t first_offset,
          reflection::BaseType base_type, reflection::BaseType elem_type,
          bool clear_fields_slot, bool is_struct) {
        flatbuffers::FlatBufferBuilder sfbb;
        std::vector<flatbuffers::Offset<reflection::Field>> field_vec;
        field_vec.reserve(field_count);
        for (uint32_t i = 0; i < field_count; ++i) {
          const std::string fname = "f" + flatbuffers::NumToString(i);
          const auto ftype = reflection::CreateType(sfbb, base_type, elem_type);
          const voffset_t foff =
              i == 0 ? first_offset
                     : static_cast<voffset_t>(
                           FieldIndexToOffset(0) +
                           static_cast<voffset_t>((i % 32765) *
                                                  sizeof(voffset_t)));
          field_vec.push_back(
              reflection::CreateField(sfbb, sfbb.CreateString(fname), ftype,
                                      static_cast<uint16_t>(i & 0xFFFF), foff));
        }
        const auto obj_off = reflection::CreateObject(
            sfbb, sfbb.CreateString("T"), sfbb.CreateVector(field_vec),
            is_struct, 1, 0);
        std::vector<flatbuffers::Offset<reflection::Object>> objs;
        objs.push_back(obj_off);
        std::vector<flatbuffers::Offset<reflection::Enum>> enums;
        const auto schema_off =
            reflection::CreateSchema(sfbb, sfbb.CreateVector(objs),
                                     sfbb.CreateVector(enums), 0, 0, obj_off);
        sfbb.Finish(schema_off, reflection::SchemaIdentifier());
        std::vector<uint8_t> out(sfbb.GetBufferPointer(),
                                 sfbb.GetBufferPointer() + sfbb.GetSize());
        if (clear_fields_slot) {
          const auto* s = reflection::GetSchema(out.data());
          const auto* rt =
              reinterpret_cast<const flatbuffers::Table*>(s->root_table());
          const uint8_t* vt = rt->GetVTable();
          const size_t vt_off = static_cast<size_t>(vt - out.data());
          flatbuffers::WriteScalar<voffset_t>(
              out.data() + vt_off + reflection::Object::VT_FIELDS, 0);
        }
        return out;
      }

      static void AssertValidEmptyTable(const uint8_t* buf, size_t len) {
        flatbuffers::Verifier v(buf, len);
        TEST_ASSERT(len >= FLATBUFFERS_MIN_BUFFER_SIZE);
        TEST_NE(v.VerifyOffset<uoffset_t>(0), 0u);
        const auto* tbl = flatbuffers::GetAnyRoot(buf);
        TEST_EQ(tbl->VerifyTableStart(v), true);
        const auto* vt = tbl->GetVTable();
        TEST_EQ(flatbuffers::ReadScalar<voffset_t>(vt),
                static_cast<voffset_t>(FieldIndexToOffset(0)));
        TEST_EQ(flatbuffers::ReadScalar<voffset_t>(vt + sizeof(voffset_t)),
                static_cast<voffset_t>(sizeof(soffset_t)));
      }

      static void ValidControlTest(const std::string& bfbs_bytes,
                                   const uint8_t* valid_buf, size_t valid_len) {
        const auto* root_tbl = flatbuffers::GetAnyRoot(valid_buf);
        // Valid maximum even table field offset (0xFFFC = 65532) on an absent
        // optional field must verify and copy cleanly.
        std::vector<uint8_t> max_off_schema(bfbs_bytes.begin(),
                                            bfbs_bytes.end());
        TEST_ASSERT(PatchFieldOffset(max_off_schema, "MyGame.Example.Monster",
                                     "double_inf_default", 0xFFFC));
        flatbuffers::Verifier sv(max_off_schema.data(), max_off_schema.size());
        TEST_EQ(reflection::VerifySchemaBuffer(sv), true);
        const auto* s = reflection::GetSchema(max_off_schema.data());
        TEST_EQ(flatbuffers::Verify(*s, *s->root_table(), valid_buf, valid_len),
                true);
        flatbuffers::FlatBufferBuilder fbb;
        const auto copied =
            flatbuffers::CopyTable(fbb, *s, *s->root_table(), *root_tbl, true);
        fbb.Finish(copied, MonsterIdentifier());
        flatbuffers::Verifier mv(fbb.GetBufferPointer(), fbb.GetSize());
        TEST_EQ(VerifyMonsterBuffer(mv), true);
        const auto* copied_root =
            flatbuffers::GetAnyRoot(fbb.GetBufferPointer());
        TEST_EQ(
            flatbuffers::GetFieldI<int16_t>(
                *copied_root, *s->root_table()->fields()->LookupByKey("hp")),
            80);
        TEST_EQ_STR(
            flatbuffers::GetFieldS(
                *copied_root, *s->root_table()->fields()->LookupByKey("name"))
                ->c_str(),
            "MyMonster");

        // Large valid table (> 64 fields) exercises the heap offset buffer.
        const auto large_schema_buf =
            BuildSyntheticSchema(70, FieldIndexToOffset(0), reflection::Int,
                                 reflection::None, false, false);
        flatbuffers::Verifier lsv(large_schema_buf.data(),
                                  large_schema_buf.size());
        TEST_EQ(reflection::VerifySchemaBuffer(lsv), true);
        const auto* large_schema =
            reflection::GetSchema(large_schema_buf.data());
        flatbuffers::FlatBufferBuilder empty_fbb;
        const auto empty_tbl = empty_fbb.EndTable(empty_fbb.StartTable());
        empty_fbb.Finish(flatbuffers::Offset<flatbuffers::Table>(empty_tbl));
        TEST_EQ(flatbuffers::Verify(*large_schema, *large_schema->root_table(),
                                    empty_fbb.GetBufferPointer(),
                                    empty_fbb.GetSize()),
                true);
        flatbuffers::FlatBufferBuilder large_copy_fbb;
        const auto large_copied = flatbuffers::CopyTable(
            large_copy_fbb, *large_schema, *large_schema->root_table(),
            *flatbuffers::GetAnyRoot(empty_fbb.GetBufferPointer()), false);
        large_copy_fbb.Finish(large_copied);
        TEST_EQ(flatbuffers::Verify(*large_schema, *large_schema->root_table(),
                                    large_copy_fbb.GetBufferPointer(),
                                    large_copy_fbb.GetSize()),
                true);

        // Struct object (is_struct = true) uses struct byte offsets rather than
        // table vtable offsets.
        const auto struct_schema_buf = BuildSyntheticSchema(
            0, 0, reflection::None, reflection::None, false, true);
        const auto* struct_schema =
            reflection::GetSchema(struct_schema_buf.data());
        TEST_EQ(flatbuffers::Verify(
                    *struct_schema, *struct_schema->root_table(),
                    empty_fbb.GetBufferPointer(), empty_fbb.GetSize()),
                true);
        flatbuffers::FlatBufferBuilder struct_copy_fbb;
        const auto struct_copied = flatbuffers::CopyTable(
            struct_copy_fbb, *struct_schema, *struct_schema->root_table(),
            *flatbuffers::GetAnyRoot(empty_fbb.GetBufferPointer()), false);
        TEST_EQ(struct_copied.o, 0u);
      }

      static void RejectInvalidTest(const std::string& bfbs_bytes,
                                    const uint8_t* valid_buf,
                                    size_t valid_len) {
        const auto* root_tbl = flatbuffers::GetAnyRoot(valid_buf);
        flatbuffers::FlatBufferBuilder min_fbb;
        const auto min_name = min_fbb.CreateString("Minimal");
        MonsterBuilder min_builder(min_fbb);
        min_builder.add_name(min_name);
        FinishMonsterBuffer(min_fbb, min_builder.Finish());

        // 1. Invalid non-union table vtable offsets: header aliases (< 4),
        // odd offsets, and uint16_t overflow bounds (>= 0xFFFE).
        const voffset_t invalid_offsets[] = {0, 1,      2,      3,
                                             5, 0xFFFD, 0xFFFE, 0xFFFF};
        for (voffset_t bad_off : invalid_offsets) {
          std::vector<uint8_t> sbuf(bfbs_bytes.begin(), bfbs_bytes.end());
          TEST_ASSERT(PatchFieldOffset(sbuf, "MyGame.Example.Monster",
                                       "friendly", bad_off));
          flatbuffers::Verifier sv(sbuf.data(), sbuf.size());
          TEST_EQ(reflection::VerifySchemaBuffer(sv), true);
          const auto* s = reflection::GetSchema(sbuf.data());
          const auto* rt = s->root_table();
          TEST_EQ(flatbuffers::Verify(*s, *rt, valid_buf, valid_len), false);
          TEST_EQ(flatbuffers::Verify(*s, *rt, min_fbb.GetBufferPointer(),
                                      min_fbb.GetSize()),
                  false);

          flatbuffers::FlatBufferBuilder fbb;
          const auto copied =
              flatbuffers::CopyTable(fbb, *s, *rt, *root_tbl, false);
          fbb.Finish(copied, MonsterIdentifier());
          AssertValidEmptyTable(fbb.GetBufferPointer(), fbb.GetSize());
        }

        // 2. Duplicate valid table field offsets (mana.offset = hp.offset = 8)
        // previously triggered EndTable duplicate-slot assertion in debug and
        // clobbered vtable entries in release.
        {
          std::vector<uint8_t> sbuf(bfbs_bytes.begin(), bfbs_bytes.end());
          TEST_ASSERT(
              PatchFieldOffset(sbuf, "MyGame.Example.Monster", "mana", 8));
          flatbuffers::Verifier sv(sbuf.data(), sbuf.size());
          TEST_EQ(reflection::VerifySchemaBuffer(sv), true);
          const auto* s = reflection::GetSchema(sbuf.data());
          const auto* rt = s->root_table();
          TEST_EQ(flatbuffers::Verify(*s, *rt, valid_buf, valid_len), false);
          flatbuffers::FlatBufferBuilder fbb;
          const auto copied =
              flatbuffers::CopyTable(fbb, *s, *rt, *root_tbl, false);
          fbb.Finish(copied, MonsterIdentifier());
          AssertValidEmptyTable(fbb.GetBufferPointer(), fbb.GetSize());
        }

        // 3. Malformed nested table schema (Stat.val.offset = 0) while root
        // Monster schema is valid: Verify rejects and direct CopyTable emits a
        // valid empty nested table without desynchronizing parent offsets.
        {
          std::vector<uint8_t> sbuf(bfbs_bytes.begin(), bfbs_bytes.end());
          TEST_ASSERT(PatchFieldOffset(sbuf, "MyGame.Example.Stat", "val", 0));
          flatbuffers::Verifier sv(sbuf.data(), sbuf.size());
          TEST_EQ(reflection::VerifySchemaBuffer(sv), true);
          const auto* s = reflection::GetSchema(sbuf.data());
          const auto* rt = s->root_table();
          TEST_EQ(flatbuffers::Verify(*s, *rt, valid_buf, valid_len), false);
          flatbuffers::FlatBufferBuilder fbb;
          const auto copied =
              flatbuffers::CopyTable(fbb, *s, *rt, *root_tbl, true);
          fbb.Finish(copied, MonsterIdentifier());
          flatbuffers::Verifier mv(fbb.GetBufferPointer(), fbb.GetSize());
          TEST_EQ(VerifyMonsterBuffer(mv), true);
          const auto* copied_root =
              flatbuffers::GetAnyRoot(fbb.GetBufferPointer());
          TEST_EQ(flatbuffers::GetFieldI<int16_t>(
                      *copied_root, *rt->fields()->LookupByKey("hp")),
                  80);
          TEST_EQ_STR(flatbuffers::GetFieldS(*copied_root,
                                             *rt->fields()->LookupByKey("name"))
                          ->c_str(),
                      "MyMonster");
        }

        // 4. Odd header offset (1) with two identical child tables in
        // testarrayoftables previously corrupted vt1_size/vt2_size and caused
        // a heap-buffer-overflow read in EndTable vtable deduplication memcmp.
        {
          std::vector<uint8_t> sbuf(bfbs_bytes.begin(), bfbs_bytes.end());
          TEST_ASSERT(
              PatchFieldOffset(sbuf, "MyGame.Example.Monster", "friendly", 1));
          const auto* s = reflection::GetSchema(sbuf.data());
          const auto* rt = s->root_table();
          std::vector<uint8_t> buf(2560, 0);
          const size_t vt_elem = 8;
          const size_t vt_root = 1032;
          const size_t p_root = 2064;
          const size_t p_vec = 2128;
          const size_t p_e1 = 2160;
          const size_t p_e2 = 2224;
          const size_t p_str = 2288;
          flatbuffers::WriteScalar<uoffset_t>(buf.data(),
                                              static_cast<uoffset_t>(p_root));
          flatbuffers::WriteScalar<voffset_t>(buf.data() + vt_elem, 0x0400);
          flatbuffers::WriteScalar<voffset_t>(buf.data() + vt_elem + 4, 16);
          flatbuffers::WriteScalar<voffset_t>(buf.data() + vt_elem + 8, 8);
          flatbuffers::WriteScalar<voffset_t>(buf.data() + vt_elem + 10, 12);
          flatbuffers::WriteScalar<voffset_t>(buf.data() + vt_root, 0x0400);
          flatbuffers::WriteScalar<voffset_t>(buf.data() + vt_root + 10, 8);
          flatbuffers::WriteScalar<voffset_t>(buf.data() + vt_root + 26, 12);
          flatbuffers::WriteScalar<uoffset_t>(buf.data() + p_str, 1);
          buf[p_str + 4] = 'M';
          flatbuffers::WriteScalar<soffset_t>(
              buf.data() + p_root, static_cast<soffset_t>(p_root - vt_root));
          flatbuffers::WriteScalar<uoffset_t>(
              buf.data() + p_root + 8,
              static_cast<uoffset_t>(p_str - (p_root + 8)));
          flatbuffers::WriteScalar<uoffset_t>(
              buf.data() + p_root + 12,
              static_cast<uoffset_t>(p_vec - (p_root + 12)));
          flatbuffers::WriteScalar<uoffset_t>(buf.data() + p_vec, 2);
          flatbuffers::WriteScalar<uoffset_t>(
              buf.data() + p_vec + 4,
              static_cast<uoffset_t>(p_e1 - (p_vec + 4)));
          flatbuffers::WriteScalar<uoffset_t>(
              buf.data() + p_vec + 8,
              static_cast<uoffset_t>(p_e2 - (p_vec + 8)));
          const size_t elems[2] = {p_e1, p_e2};
          for (size_t pe : elems) {
            flatbuffers::WriteScalar<soffset_t>(
                buf.data() + pe, static_cast<soffset_t>(pe - vt_elem));
            flatbuffers::WriteScalar<int16_t>(buf.data() + pe + 8, 80);
            flatbuffers::WriteScalar<uoffset_t>(
                buf.data() + pe + 12,
                static_cast<uoffset_t>(p_str - (pe + 12)));
          }
          TEST_EQ(flatbuffers::Verify(*s, *rt, buf.data(), buf.size()), false);
          flatbuffers::FlatBufferBuilder fbb;
          const auto copied = flatbuffers::CopyTable(
              fbb, *s, *rt, *flatbuffers::GetAnyRoot(buf.data()), true);
          fbb.Finish(copied, MonsterIdentifier());
          AssertValidEmptyTable(fbb.GetBufferPointer(), fbb.GetSize());
        }

        // 5. Max uint16_t overflow offset (0xFFFE) previously wrapped
        // max_voffset_ + 2 to 0 in EndTable and wrote out of bounds.
        {
          std::vector<uint8_t> sbuf(bfbs_bytes.begin(), bfbs_bytes.end());
          TEST_ASSERT(PatchFieldOffset(sbuf, "MyGame.Example.Monster",
                                       "friendly", 0xFFFE));
          const auto* s = reflection::GetSchema(sbuf.data());
          const auto* rt = s->root_table();
          std::vector<uint8_t> buf(65600, 0);
          const size_t vt = 4;
          const size_t tab = 65544;
          flatbuffers::WriteScalar<uoffset_t>(buf.data(),
                                              static_cast<uoffset_t>(tab));
          flatbuffers::WriteScalar<voffset_t>(buf.data() + vt, 0xFFFF);
          flatbuffers::WriteScalar<voffset_t>(buf.data() + vt + 2, 16);
          flatbuffers::WriteScalar<voffset_t>(buf.data() + vt + 0xFFFE, 4);
          flatbuffers::WriteScalar<soffset_t>(buf.data() + tab,
                                              static_cast<soffset_t>(tab - vt));
          buf[tab + 4] = 1;
          flatbuffers::FlatBufferBuilder fbb;
          const auto copied = flatbuffers::CopyTable(
              fbb, *s, *rt, *flatbuffers::GetAnyRoot(buf.data()), false);
          fbb.Finish(copied, MonsterIdentifier());
          AssertValidEmptyTable(fbb.GetBufferPointer(), fbb.GetSize());
        }

        // 6. Union and Vector<Union> fields at offset 4 place their implicit
        // companion type field at offset 2 (vtable header table_object_size).
        {
          std::vector<uint8_t> sbuf(bfbs_bytes.begin(), bfbs_bytes.end());
          TEST_ASSERT(
              PatchFieldOffset(sbuf, "MyGame.Example.Monster", "test", 4));
          const auto* s = reflection::GetSchema(sbuf.data());
          const auto* rt = s->root_table();
          TEST_EQ(flatbuffers::Verify(*s, *rt, valid_buf, valid_len), false);
          flatbuffers::FlatBufferBuilder fbb;
          const auto copied =
              flatbuffers::CopyTable(fbb, *s, *rt, *root_tbl, false);
          fbb.Finish(copied, MonsterIdentifier());
          AssertValidEmptyTable(fbb.GetBufferPointer(), fbb.GetSize());
        }
        {
          const auto uv_schema_buf =
              BuildSyntheticSchema(1, FieldIndexToOffset(0), reflection::Vector,
                                   reflection::Union, false, false);
          const auto* uv_schema = reflection::GetSchema(uv_schema_buf.data());
          TEST_EQ(flatbuffers::Verify(*uv_schema, *uv_schema->root_table(),
                                      min_fbb.GetBufferPointer(),
                                      min_fbb.GetSize()),
                  false);
        }

        // 7. Table with > 32765 fields or missing fields vector must be
        // rejected.
        {
          const auto too_many_buf = BuildSyntheticSchema(
              32766, FieldIndexToOffset(0), reflection::Int, reflection::None,
              false, false);
          const auto* too_many_schema =
              reflection::GetSchema(too_many_buf.data());
          TEST_EQ(flatbuffers::Verify(
                      *too_many_schema, *too_many_schema->root_table(),
                      min_fbb.GetBufferPointer(), min_fbb.GetSize()),
                  false);
        }
        {
          const auto null_fields_buf = BuildSyntheticSchema(
              0, 0, reflection::None, reflection::None, true, false);
          const auto* null_fields_schema =
              reflection::GetSchema(null_fields_buf.data());
          TEST_EQ(flatbuffers::Verify(
                      *null_fields_schema, *null_fields_schema->root_table(),
                      min_fbb.GetBufferPointer(), min_fbb.GetSize()),
                  false);
        }
      }
    };

    ReflectionTableFieldOffsetTests::ValidControlTest(bfbsfile, flatbuf,
                                                      length);
    ReflectionTableFieldOffsetTests::RejectInvalidTest(bfbsfile, flatbuf,
                                                       length);
  }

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
