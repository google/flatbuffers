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

#include "flatc_test.h"

#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "flatbuffers/code_generator.h"
#include "flatbuffers/flatc.h"
#include "flatbuffers/flexbuffers.h"
#include "flatbuffers/idl.h"
#include "flatbuffers/util.h"
#include "test_assert.h"

namespace flatbuffers {
namespace tests {
namespace {

struct TestDiagnostics {
  std::vector<std::string> errors;
  std::vector<std::string> warnings;
};

TestDiagnostics* g_diag = nullptr;
std::map<std::string, std::string>* g_mem_files = nullptr;
bool g_stale_capacity_mode = false;

void RecordWarn(const flatbuffers::FlatCompiler*, const std::string& warn,
                bool) {
  if (g_diag) g_diag->warnings.push_back(warn);
}

void RecordError(const flatbuffers::FlatCompiler*, const std::string& err, bool,
                 bool) {
  if (g_diag) g_diag->errors.push_back(err);
}

bool InMemoryLoadFile(const char* name, bool /*binary*/, std::string* buf) {
  if (!g_mem_files || !name || !buf) return false;
  auto it = g_mem_files->find(name);
  if (it == g_mem_files->end()) return false;
  if (g_stale_capacity_mode && it->second.size() < 8) {
    // Populate trailing buffer bytes with a valid identifier and shrink to the
    // actual file length to verify identifier checking never reads past size().
    buf->assign("\x08\x00\x00\x00MONS", 8);
    buf->replace(0, it->second.size(), it->second);
    buf->resize(it->second.size());
  } else {
    *buf = it->second;
  }
  return true;
}

class ScopedInMemoryFS {
 public:
  explicit ScopedInMemoryFS(std::map<std::string, std::string>* files,
                            bool stale_capacity = false)
      : prev_files_(g_mem_files),
        prev_stale_(g_stale_capacity_mode),
        prev_fn_(flatbuffers::SetLoadFileFunction(InMemoryLoadFile)) {
    g_mem_files = files;
    g_stale_capacity_mode = stale_capacity;
  }

  ~ScopedInMemoryFS() {
    flatbuffers::SetLoadFileFunction(prev_fn_);
    g_mem_files = prev_files_;
    g_stale_capacity_mode = prev_stale_;
  }

 private:
  std::map<std::string, std::string>* prev_files_;
  bool prev_stale_;
  flatbuffers::LoadFileFunction prev_fn_;
};

class ScopedDiagnostics {
 public:
  explicit ScopedDiagnostics(TestDiagnostics* diag) : prev_(g_diag) {
    g_diag = diag;
  }
  ~ScopedDiagnostics() { g_diag = prev_; }

 private:
  TestDiagnostics* prev_;
};

class InMemoryFileSaver : public flatbuffers::FileSaver {
 public:
  bool SaveFile(const char* name, const char* buf, size_t len,
                bool /*binary*/) override {
    if (!name) return false;
    saved[name] = (buf && len) ? std::string(buf, len) : std::string();
    return true;
  }
  std::map<std::string, std::string> saved;
};

// Lightweight JSON code generator backed by public GenText / FlexBuffers APIs,
// matching NewTextCodeGenerator() without requiring private src/ headers.
class TestJsonCodeGenerator : public flatbuffers::CodeGenerator {
 public:
  Status GenerateCode(const flatbuffers::Parser& parser,
                      const std::string& path,
                      const std::string& filename) override {
    if (parser.opts.use_flexbuffers) {
      std::string json;
      parser.flex_root_.ToString(true, parser.opts.strict_json, json);
      if (parser.opts.file_saver &&
          !parser.opts.file_saver->SaveFile((path + filename + ".json").c_str(),
                                            json.c_str(), json.size(), true)) {
        return Status::ERROR;
      }
      return Status::OK;
    }
    if (!parser.builder_.GetSize() || !parser.root_struct_def_) {
      return Status::OK;
    }
    std::string text;
    const char* err =
        flatbuffers::GenText(parser, parser.builder_.GetBufferPointer(), &text);
    if (err) {
      status_detail = " (" + std::string(err) + ")";
      return Status::ERROR;
    }
    if (parser.opts.file_saver &&
        !parser.opts.file_saver->SaveFile((path + filename + ".json").c_str(),
                                          text, false)) {
      return Status::ERROR;
    }
    return Status::OK;
  }

  Status GenerateCode(const uint8_t*, int64_t,
                      const flatbuffers::CodeGenOptions&) override {
    return Status::NOT_IMPLEMENTED;
  }

  Status GenerateMakeRule(const flatbuffers::Parser&, const std::string&,
                          const std::string&, std::string&) override {
    return Status::NOT_IMPLEMENTED;
  }

  Status GenerateGrpcCode(const flatbuffers::Parser&, const std::string&,
                          const std::string&) override {
    return Status::NOT_IMPLEMENTED;
  }

  Status GenerateRootFile(const flatbuffers::Parser&,
                          const std::string&) override {
    return Status::NOT_IMPLEMENTED;
  }

  bool IsSchemaOnly() const override { return false; }
  bool SupportsBfbsGeneration() const override { return false; }
  bool SupportsRootFileGeneration() const override { return false; }
  flatbuffers::IDLOptions::Language Language() const override {
    return flatbuffers::IDLOptions::kJson;
  }
  std::string LanguageName() const override { return "json"; }
};

void WriteLe16(std::string* buf, size_t offset, uint16_t val) {
  (*buf)[offset] = static_cast<char>(val & 0xFF);
  (*buf)[offset + 1] = static_cast<char>((val >> 8) & 0xFF);
}

void WriteLe32(std::string* buf, size_t offset, uint32_t val) {
  (*buf)[offset] = static_cast<char>(val & 0xFF);
  (*buf)[offset + 1] = static_cast<char>((val >> 8) & 0xFF);
  (*buf)[offset + 2] = static_cast<char>((val >> 16) & 0xFF);
  (*buf)[offset + 3] = static_cast<char>((val >> 24) & 0xFF);
}

void TestCommandLineSafety() {
  TestDiagnostics diag;
  ScopedDiagnostics guard(&diag);

  // Default InitParams (null warn_fn / error_fn) must not crash on errors.
  {
    flatbuffers::FlatCompiler::InitParams null_params;
    flatbuffers::FlatCompiler null_flatc(null_params);
    std::vector<const char*> only_prog = {"flatc"};
    auto opts = null_flatc.ParseFromCommandLineArguments(
        static_cast<int>(only_prog.size()), only_prog.data());
    TEST_EQ(opts.filenames.size(), 0);
    TEST_EQ(null_flatc.Compile(opts), -1);
    TEST_EQ(null_flatc.RegisterCodeGenerator(
                flatbuffers::FlatCOption{"t", "json", "", "json"}, nullptr),
            false);
  }

  flatbuffers::FlatCompiler::InitParams params;
  params.warn_fn = RecordWarn;
  params.error_fn = RecordError;
  flatbuffers::FlatCompiler flatc(params);

  // Registering a null generator must fail cleanly.
  diag.errors.clear();
  TEST_EQ(flatc.RegisterCodeGenerator(
              flatbuffers::FlatCOption{"t", "json", "", "json"}, nullptr),
          false);
  TEST_ASSERT(!diag.errors.empty());

  TEST_EQ(flatc.RegisterCodeGenerator(
              flatbuffers::FlatCOption{"t", "json", "", "json"},
              std::make_shared<TestJsonCodeGenerator>()),
          true);

  // argc <= 0 and argv == nullptr.
  diag.errors.clear();
  flatc.ParseFromCommandLineArguments(0, nullptr);
  TEST_EQ(diag.errors.size(), 1);

  diag.errors.clear();
  flatc.ParseFromCommandLineArguments(-5, nullptr);
  TEST_EQ(diag.errors.size(), 1);

  // Null argv[0] with argc == 1.
  {
    diag.errors.clear();
    std::vector<const char*> args = {nullptr};
    flatc.ParseFromCommandLineArguments(static_cast<int>(args.size()),
                                        args.data());
    TEST_EQ(diag.errors.size(), 1);
  }

  // Null argv[0] with valid following args.
  {
    diag.errors.clear();
    std::vector<const char*> args = {nullptr, "-t", "schema.fbs"};
    auto opts = flatc.ParseFromCommandLineArguments(
        static_cast<int>(args.size()), args.data());
    TEST_EQ(diag.errors.size(), 0);
    TEST_EQ_STR(opts.program_name.c_str(), "");
    TEST_EQ(opts.filenames.size(), 1);
  }

  // Null argument element in argv.
  {
    diag.errors.clear();
    std::vector<const char*> args = {"flatc", nullptr};
    flatc.ParseFromCommandLineArguments(static_cast<int>(args.size()),
                                        args.data());
    TEST_EQ(diag.errors.size(), 1);
  }

  // Empty argument string and single '-' after filename.
  {
    diag.errors.clear();
    std::vector<const char*> args = {"flatc", "-t", "", "-"};
    flatc.ParseFromCommandLineArguments(static_cast<int>(args.size()),
                                        args.data());
    TEST_EQ(diag.errors.size(), 1);
  }

  // Every value-taking CLI option must reject both a missing value and a null
  // value without reading past argv or dereferencing nullptr.
  const std::vector<const char*> value_options = {
      "-o",
      "-I",
      "--bfbs-filenames",
      "--conform",
      "--conform-includes",
      "--include-prefix",
      "--go-namespace",
      "--go-import",
      "--go-module-name",
      "--cpp-include",
      "--cpp-ptr-type",
      "--cpp-str-type",
      "--cpp-field-case-style",
      "--java-package-prefix",
      "--object-prefix",
      "--object-suffix",
      "--proto-namespace-suffix",
      "--proto-id-gap",
      "--root-type",
      "--filename-suffix",
      "--filename-ext",
      "--cpp-std",
      "--python-version",
      "--annotate",
      "--grpc-filename-suffix",
      "--grpc-additional-header",
      "--grpc-search-path",
  };

  for (const char* opt : value_options) {
    // Missing argument at end of argv.
    {
      diag.errors.clear();
      std::vector<const char*> args = {"flatc", opt};
      flatc.ParseFromCommandLineArguments(static_cast<int>(args.size()),
                                          args.data());
      TEST_EQ(diag.errors.size(), 1);
    }
    // Explicit null argument following the option.
    {
      diag.errors.clear();
      std::vector<const char*> args = {"flatc", opt, nullptr};
      flatc.ParseFromCommandLineArguments(static_cast<int>(args.size()),
                                          args.data());
      TEST_EQ(diag.errors.size(), 1);
    }
  }

  // Invalid enum values for --cpp-field-case-style and --proto-id-gap.
  {
    diag.errors.clear();
    std::vector<const char*> args = {"flatc", "--cpp-field-case-style",
                                     "bogus"};
    flatc.ParseFromCommandLineArguments(static_cast<int>(args.size()),
                                        args.data());
    TEST_EQ(diag.errors.size(), 1);
  }
  {
    diag.errors.clear();
    std::vector<const char*> args = {"flatc", "--proto-id-gap", "bogus"};
    flatc.ParseFromCommandLineArguments(static_cast<int>(args.size()),
                                        args.data());
    TEST_EQ(diag.errors.size(), 1);
  }

  // Valid option parsing for string-valued options.
  {
    diag.errors.clear();
    std::vector<const char*> args = {"flatc",
                                     "-t",
                                     "--cpp-field-case-style",
                                     "lower",
                                     "--proto-id-gap",
                                     "error",
                                     "schema.fbs",
                                     "--",
                                     "data.bin"};
    auto opts = flatc.ParseFromCommandLineArguments(
        static_cast<int>(args.size()), args.data());
    TEST_EQ(diag.errors.size(), 0);
    TEST_EQ(opts.opts.cpp_object_api_field_case_style,
            flatbuffers::IDLOptions::CaseStyle_Lower);
    TEST_EQ(opts.opts.proto_id_gap_action,
            flatbuffers::IDLOptions::ProtoIdGapAction::ERROR);
    TEST_EQ(opts.filenames.size(), 2);
    TEST_EQ(opts.binary_files_from, 1);
  }
}

void TestBinaryValidation() {
  TestDiagnostics diag;
  ScopedDiagnostics diag_guard(&diag);

  flatbuffers::FlatCompiler::InitParams params;
  params.warn_fn = RecordWarn;
  params.error_fn = RecordError;
  flatbuffers::FlatCompiler flatc(params);
  TEST_EQ(flatc.RegisterCodeGenerator(
              flatbuffers::FlatCOption{"t", "json", "", "json"},
              std::make_shared<TestJsonCodeGenerator>()),
          true);

  const std::string schema_with_id =
      "table Root { x: int; }\n"
      "root_type Root;\n"
      "file_identifier \"MONS\";\n";
  const std::string schema_no_id =
      "table Root { x: int; }\n"
      "root_type Root;\n";
  const std::string schema_struct_and_table =
      "struct Pair { a: int; b: int; }\n"
      "table Empty {}\n";

  // Build valid normal and size-prefixed FlatBuffers for schema_with_id.
  std::string valid_bin;
  std::string valid_size_prefixed_bin;
  {
    flatbuffers::Parser p;
    TEST_ASSERT(p.Parse(schema_with_id.c_str()));
    TEST_ASSERT(p.Parse("{ x: 42 }"));
    valid_bin.assign(
        reinterpret_cast<const char*>(p.builder_.GetBufferPointer()),
        p.builder_.GetSize());

    flatbuffers::IDLOptions sp_opts;
    sp_opts.size_prefixed = true;
    flatbuffers::Parser p_sp(sp_opts);
    TEST_ASSERT(p_sp.Parse(schema_with_id.c_str()));
    TEST_ASSERT(p_sp.Parse("{ x: 99 }"));
    valid_size_prefixed_bin.assign(
        reinterpret_cast<const char*>(p_sp.builder_.GetBufferPointer()),
        p_sp.builder_.GetSize());
  }

  auto run_binary = [&](const std::string& schema, const std::string& bin,
                        bool size_prefixed, bool raw_binary,
                        bool stale_capacity, InMemoryFileSaver* saver_out) {
    diag.errors.clear();
    diag.warnings.clear();
    std::map<std::string, std::string> files;
    files["s.fbs"] = schema;
    files["in.bin"] = bin;
    ScopedInMemoryFS fs(&files, stale_capacity);

    std::vector<const char*> args = {"flatc", "-t"};
    if (size_prefixed) args.push_back("--size-prefixed");
    if (raw_binary) args.push_back("--raw-binary");
    args.push_back("s.fbs");
    args.push_back("--");
    args.push_back("in.bin");

    auto opts = flatc.ParseFromCommandLineArguments(
        static_cast<int>(args.size()), args.data());
    TEST_EQ(diag.errors.size(), 0);
    opts.opts.file_saver = saver_out;
    return flatc.Compile(opts);
  };

  // Valid normal binary succeeds.
  {
    InMemoryFileSaver saver;
    TEST_EQ(run_binary(schema_with_id, valid_bin, false, false, false, &saver),
            0);
    TEST_EQ(diag.errors.size(), 0);
    TEST_ASSERT(saver.saved.count("in.json") == 1);
    TEST_ASSERT(saver.saved["in.json"].find("42") != std::string::npos);
  }

  // Valid size-prefixed binary succeeds.
  {
    InMemoryFileSaver saver;
    TEST_EQ(run_binary(schema_with_id, valid_size_prefixed_bin, true, false,
                       false, &saver),
            0);
    TEST_EQ(diag.errors.size(), 0);
    TEST_ASSERT(saver.saved.count("in.json") == 1);
    TEST_ASSERT(saver.saved["in.json"].find("99") != std::string::npos);
  }

  // Valid --raw-binary without file_identifier succeeds.
  {
    InMemoryFileSaver saver;
    TEST_EQ(run_binary(schema_no_id, valid_bin, false, true, false, &saver), 0);
    TEST_EQ(diag.errors.size(), 0);
    TEST_ASSERT(saver.saved["in.json"].find("42") != std::string::npos);
  }

  // Truncated binaries (0..7 bytes) with identifier check & stale trailing
  // bytes in string buffer must be rejected without reading past size().
  for (size_t len = 0; len < 8; ++len) {
    InMemoryFileSaver saver;
    std::string truncated(len, '\x01');
    TEST_EQ(run_binary(schema_with_id, truncated, false, false, true, &saver),
            -1);
    TEST_EQ(diag.errors.size(), 1);
    TEST_EQ(saver.saved.count("in.json"), 0);
  }

  // Truncated --size-prefixed binaries (0..11 bytes).
  for (size_t len = 0; len < 12; ++len) {
    InMemoryFileSaver saver;
    std::string truncated(len, '\x01');
    TEST_EQ(run_binary(schema_with_id, truncated, true, false, false, &saver),
            -1);
    TEST_EQ(diag.errors.size(), 1);
  }

  // Truncated --raw-binary (0..3 bytes) must not trigger misaligned/OOB reads.
  for (size_t len = 0; len < 4; ++len) {
    InMemoryFileSaver saver;
    std::string truncated(len, '\x02');
    TEST_EQ(run_binary(schema_with_id, truncated, false, true, false, &saver),
            -1);
    TEST_EQ(diag.errors.size(), 1);
  }

  // Valid file_identifier "MONS" with out-of-bounds root offset (0xFFFFFFFF)
  // and zero root offset (0).
  {
    InMemoryFileSaver saver;
    std::string bad(8, '\0');
    WriteLe32(&bad, 0, 0xFFFFFFFFU);
    bad.replace(4, 4, "MONS");
    TEST_EQ(run_binary(schema_with_id, bad, false, false, false, &saver), -1);
    TEST_EQ(diag.errors.size(), 1);
  }
  {
    InMemoryFileSaver saver;
    std::string bad(12, '\0');
    WriteLe32(&bad, 0, 0U);
    bad.replace(4, 4, "MONS");
    TEST_EQ(run_binary(schema_with_id, bad, false, false, false, &saver), -1);
    TEST_EQ(diag.errors.size(), 1);
  }

  // Valid file_identifier and root_offset=8, but out-of-bounds vtable relative
  // offset (positive 0x7FFFFFFF and negative INT32_MIN = 0x80000000).
  {
    InMemoryFileSaver saver;
    std::string bad(12, '\0');
    WriteLe32(&bad, 0, 8U);
    bad.replace(4, 4, "MONS");
    WriteLe32(&bad, 8, 0x7FFFFFFFU);
    TEST_EQ(run_binary(schema_with_id, bad, false, false, false, &saver), -1);
    TEST_EQ(diag.errors.size(), 1);
  }
  {
    InMemoryFileSaver saver;
    std::string bad(12, '\0');
    WriteLe32(&bad, 0, 8U);
    bad.replace(4, 4, "MONS");
    WriteLe32(&bad, 8, 0x80000000U);  // INT32_MIN
    TEST_EQ(run_binary(schema_with_id, bad, false, false, false, &saver), -1);
    TEST_EQ(diag.errors.size(), 1);
  }

  // Invalid vtable header sizes (vtable_size=2, odd=5, OOB=0xFFFE) and invalid
  // table_size (2, OOB=0xFFFE).
  {
    const uint16_t bad_vtable_sizes[] = {0, 2, 5, 0xFFFE};
    for (uint16_t vtsize : bad_vtable_sizes) {
      InMemoryFileSaver saver;
      std::string bad(16, '\0');
      WriteLe32(&bad, 0, 12U);  // root at 12
      bad.replace(4, 4, "MONS");
      WriteLe16(&bad, 8, vtsize);
      WriteLe16(&bad, 10, 4);
      WriteLe32(&bad, 12, 4U);  // vtable at 12 - 4 = 8
      TEST_EQ(run_binary(schema_with_id, bad, false, false, false, &saver), -1);
      TEST_EQ(diag.errors.size(), 1);
    }
  }
  {
    const uint16_t bad_table_sizes[] = {0, 2, 0xFFFE};
    for (uint16_t tsize : bad_table_sizes) {
      InMemoryFileSaver saver;
      std::string bad(16, '\0');
      WriteLe32(&bad, 0, 12U);
      bad.replace(4, 4, "MONS");
      WriteLe16(&bad, 8, 4);
      WriteLe16(&bad, 10, tsize);
      WriteLe32(&bad, 12, 4U);
      TEST_EQ(run_binary(schema_with_id, bad, false, false, false, &saver), -1);
      TEST_EQ(diag.errors.size(), 1);
    }
  }

  // Out-of-bounds root vtable field slots: overlapping (2), exact off-by-one
  // (field_offset == table_size == 4), and huge (0xFFFE).
  {
    const uint16_t bad_slots[] = {2, 4, 0xFFFE};
    for (uint16_t slot : bad_slots) {
      InMemoryFileSaver saver;
      std::string bad(20, '\0');
      WriteLe32(&bad, 0, 16U);  // root at 16
      bad.replace(4, 4, "MONS");
      WriteLe16(&bad, 8, 6);      // vtable_size = 6 (1 slot)
      WriteLe16(&bad, 10, 4);     // table_size = 4
      WriteLe16(&bad, 12, slot);  // invalid field offset
      WriteLe32(&bad, 16, 8U);    // vtable at 16 - 8 = 8
      TEST_EQ(run_binary(schema_with_id, bad, false, false, false, &saver), -1);
      TEST_EQ(diag.errors.size(), 1);
    }
  }

  // Inline field size exceeding table_size: table_size=5, field_offset=4 for a
  // 4-byte int field overflows table_size by 3 bytes.
  {
    InMemoryFileSaver saver;
    std::string bad(21, '\0');
    WriteLe32(&bad, 0, 16U);  // root at 16
    bad.replace(4, 4, "MONS");
    WriteLe16(&bad, 8, 6);    // vtable_size = 6 (1 slot)
    WriteLe16(&bad, 10, 5);   // table_size = 5 (only 1 byte at offset 4)
    WriteLe16(&bad, 12, 4);   // int field at offset 4 needs 4 bytes
    WriteLe32(&bad, 16, 8U);  // vtable at 16 - 8 = 8
    TEST_EQ(run_binary(schema_with_id, bad, false, false, false, &saver), -1);
    TEST_EQ(diag.errors.size(), 1);
  }

  // Corrupt nested string offset (0x7FFFFFFF), truncated string length, and
  // non-NUL-terminated string inside a valid root table with matching "MONS".
  {
    const std::string str_schema =
        "table Root { name: string; }\n"
        "root_type Root;\n"
        "file_identifier \"MONS\";\n";
    // 24-byte binary: valid root table with 1 string field whose relative
    // offset is 0x7FFFFFFF.
    {
      InMemoryFileSaver saver;
      std::string bad(24, '\0');
      WriteLe32(&bad, 0, 16U);  // root at 16
      bad.replace(4, 4, "MONS");
      WriteLe16(&bad, 8, 6);    // vtable_size = 6
      WriteLe16(&bad, 10, 8);   // table_size = 8
      WriteLe16(&bad, 12, 4);   // name field at offset 4
      WriteLe32(&bad, 16, 8U);  // vtable at 16 - 8 = 8
      WriteLe32(&bad, 20, 0x7FFFFFFFU);
      TEST_EQ(run_binary(str_schema, bad, false, false, false, &saver), -1);
      TEST_EQ(diag.errors.size(), 1);
    }
    // Truncated string length (claims 100 bytes in 28-byte buffer).
    {
      InMemoryFileSaver saver;
      std::string bad(28, '\0');
      WriteLe32(&bad, 0, 16U);
      bad.replace(4, 4, "MONS");
      WriteLe16(&bad, 8, 6);
      WriteLe16(&bad, 10, 8);
      WriteLe16(&bad, 12, 4);
      WriteLe32(&bad, 16, 8U);
      WriteLe32(&bad, 20, 4U);    // string starts at 24
      WriteLe32(&bad, 24, 100U);  // out-of-bounds length
      TEST_EQ(run_binary(str_schema, bad, false, false, false, &saver), -1);
      TEST_EQ(diag.errors.size(), 1);
    }
    // Non-NUL-terminated string (len=2, bytes='a','b','X').
    {
      InMemoryFileSaver saver;
      std::string bad(31, '\0');
      WriteLe32(&bad, 0, 16U);
      bad.replace(4, 4, "MONS");
      WriteLe16(&bad, 8, 6);
      WriteLe16(&bad, 10, 8);
      WriteLe16(&bad, 12, 4);
      WriteLe32(&bad, 16, 8U);
      WriteLe32(&bad, 20, 4U);  // string starts at 24
      WriteLe32(&bad, 24, 2U);  // len = 2
      bad[28] = 'a';
      bad[29] = 'b';
      bad[30] = 'X';  // missing NUL terminator
      TEST_EQ(run_binary(str_schema, bad, false, false, false, &saver), -1);
      TEST_EQ(diag.errors.size(), 1);
    }
  }

  // Corrupt nested vector (overflowing length, corrupt string element offset).
  {
    const std::string vec_schema =
        "table Root { nums: [int]; }\n"
        "root_type Root;\n"
        "file_identifier \"MONS\";\n";
    InMemoryFileSaver saver;
    std::string bad(28, '\0');
    WriteLe32(&bad, 0, 16U);
    bad.replace(4, 4, "MONS");
    WriteLe16(&bad, 8, 6);
    WriteLe16(&bad, 10, 8);
    WriteLe16(&bad, 12, 4);
    WriteLe32(&bad, 16, 8U);
    WriteLe32(&bad, 20, 4U);           // vector starts at 24
    WriteLe32(&bad, 24, 0x40000001U);  // len * 4 would overflow 32-bit / OOB
    TEST_EQ(run_binary(vec_schema, bad, false, false, false, &saver), -1);
    TEST_EQ(diag.errors.size(), 1);
  }
  {
    const std::string str_vec_schema =
        "table Root { items: [string]; }\n"
        "root_type Root;\n"
        "file_identifier \"MONS\";\n";
    InMemoryFileSaver saver;
    std::string bad(32, '\0');
    WriteLe32(&bad, 0, 16U);
    bad.replace(4, 4, "MONS");
    WriteLe16(&bad, 8, 6);
    WriteLe16(&bad, 10, 8);
    WriteLe16(&bad, 12, 4);
    WriteLe32(&bad, 16, 8U);
    WriteLe32(&bad, 20, 4U);           // vector at 24
    WriteLe32(&bad, 24, 1U);           // 1 element at 28
    WriteLe32(&bad, 28, 0x7FFFFFFFU);  // OOB string offset
    TEST_EQ(run_binary(str_vec_schema, bad, false, false, false, &saver), -1);
    TEST_EQ(diag.errors.size(), 1);
  }

  // Corrupt nested sub-table offset and cyclic/deeply nested table.
  {
    const std::string node_schema =
        "table Node { child: Node; }\n"
        "root_type Node;\n"
        "file_identifier \"MONS\";\n";
    // Corrupt child table offset.
    {
      InMemoryFileSaver saver;
      std::string bad(24, '\0');
      WriteLe32(&bad, 0, 16U);
      bad.replace(4, 4, "MONS");
      WriteLe16(&bad, 8, 6);
      WriteLe16(&bad, 10, 8);
      WriteLe16(&bad, 12, 4);
      WriteLe32(&bad, 16, 8U);
      WriteLe32(&bad, 20, 0x00010000U);  // OOB child table offset
      TEST_EQ(run_binary(node_schema, bad, false, false, false, &saver), -1);
      TEST_EQ(diag.errors.size(), 1);
    }
    // Deeply nested chain of 70 Node tables exceeding kMaxVerifyDepth (64).
    {
      flatbuffers::FlatBufferBuilder fbb;
      auto leaf = fbb.StartTable();
      flatbuffers::Offset<flatbuffers::Table> cur(fbb.EndTable(leaf));
      for (int i = 0; i < 70; ++i) {
        auto start = fbb.StartTable();
        fbb.AddOffset(4, cur);
        cur = flatbuffers::Offset<flatbuffers::Table>(fbb.EndTable(start));
      }
      fbb.Finish(cur, "MONS");
      std::string deep_bin(
          reinterpret_cast<const char*>(fbb.GetBufferPointer()), fbb.GetSize());
      InMemoryFileSaver saver;
      TEST_EQ(run_binary(node_schema, deep_bin, false, false, false, &saver),
              -1);
      TEST_EQ(diag.errors.size(), 1);
    }
  }

  // Union without preceding type field & valid union/union-vector round-trip.
  {
    const std::string union_schema =
        "table Item { v: int; }\n"
        "union U { Item }\n"
        "table Root { u: U; }\n"
        "root_type Root;\n"
        "file_identifier \"MONS\";\n";
    // Valid union succeeds.
    {
      flatbuffers::Parser p;
      TEST_ASSERT(p.Parse(union_schema.c_str()));
      TEST_ASSERT(p.Parse("{ u_type: Item, u: { v: 7 } }"));
      std::string ok_bin(
          reinterpret_cast<const char*>(p.builder_.GetBufferPointer()),
          p.builder_.GetSize());
      InMemoryFileSaver saver;
      TEST_EQ(run_binary(union_schema, ok_bin, false, false, false, &saver), 0);
      TEST_EQ(diag.errors.size(), 0);
      TEST_ASSERT(saver.saved["in.json"].find("7") != std::string::npos);
    }
    // Union payload present while u_type slot is 0 (absent) must be rejected.
    {
      InMemoryFileSaver saver;
      std::string bad(24, '\0');
      WriteLe32(&bad, 0, 16U);
      bad.replace(4, 4, "MONS");
      WriteLe16(&bad, 8, 8);   // vtable_size = 8 (u_type + u)
      WriteLe16(&bad, 10, 8);  // table_size = 8
      WriteLe16(&bad, 12, 0);  // u_type absent
      WriteLe16(&bad, 14, 4);  // u present at offset 4
      WriteLe32(&bad, 16, 8U);
      WriteLe32(&bad, 20, 4U);
      TEST_EQ(run_binary(union_schema, bad, false, false, false, &saver), -1);
      TEST_EQ(diag.errors.size(), 1);
    }
  }

  // Union vector with mismatched type-vector length must be rejected.
  {
    const std::string uvec_schema =
        "table Item { v: int; }\n"
        "union U { Item }\n"
        "table Root { u: [U]; }\n"
        "root_type Root;\n"
        "file_identifier \"MONS\";\n";
    // Valid union vector succeeds.
    {
      flatbuffers::Parser p;
      TEST_ASSERT(p.Parse(uvec_schema.c_str()));
      TEST_ASSERT(p.Parse("{ u_type: [Item], u: [ { v: 11 } ] }"));
      std::string ok_bin(
          reinterpret_cast<const char*>(p.builder_.GetBufferPointer()),
          p.builder_.GetSize());
      InMemoryFileSaver saver;
      TEST_EQ(run_binary(uvec_schema, ok_bin, false, false, false, &saver), 0);
      TEST_EQ(diag.errors.size(), 0);
      TEST_ASSERT(saver.saved["in.json"].find("11") != std::string::npos);
    }
    // Type vector of length 0 paired with union vector of length 1 -> rejected.
    {
      InMemoryFileSaver saver;
      std::string bad(40, '\0');
      WriteLe32(&bad, 0, 16U);  // root at 16
      bad.replace(4, 4, "MONS");
      WriteLe16(&bad, 8, 8);    // vtable_size = 8 (u_type, u)
      WriteLe16(&bad, 10, 12);  // table_size = 12
      WriteLe16(&bad, 12, 4);   // u_type at offset 4 (pos 20)
      WriteLe16(&bad, 14, 8);   // u at offset 8 (pos 24)
      WriteLe32(&bad, 16, 8U);  // vtable at 8
      WriteLe32(&bad, 20, 8U);  // u_type vec at 28 (len 0)
      WriteLe32(&bad, 24, 8U);  // u vec at 32 (len 1)
      WriteLe32(&bad, 28, 0U);  // u_type len = 0
      WriteLe32(&bad, 32, 1U);  // u len = 1
      WriteLe32(&bad, 36, 4U);  // element offset
      TEST_EQ(run_binary(uvec_schema, bad, false, false, false, &saver), -1);
      TEST_EQ(diag.errors.size(), 1);
    }
  }

  // Corrupt nested flexbuffer and corrupt nested_flatbuffer must be rejected.
  {
    const std::string nested_schema =
        "table Inner { v: int; }\n"
        "table Outer {\n"
        "  flex: [ubyte] (flexbuffer);\n"
        "  nested: [ubyte] (nested_flatbuffer: \"Inner\");\n"
        "}\n"
        "root_type Outer;\n"
        "file_identifier \"MONS\";\n";
    // Corrupt nested flexbuffer bytes inside valid Outer table.
    {
      flatbuffers::FlatBufferBuilder fbb;
      const uint8_t bad_flex[] = {0xFF, 0x14, 0x01};
      auto vec = fbb.CreateVector(bad_flex, sizeof(bad_flex));
      auto start = fbb.StartTable();
      fbb.AddOffset(4, vec);
      fbb.Finish(flatbuffers::Offset<flatbuffers::Table>(fbb.EndTable(start)),
                 "MONS");
      std::string bad(reinterpret_cast<const char*>(fbb.GetBufferPointer()),
                      fbb.GetSize());
      InMemoryFileSaver saver;
      TEST_EQ(run_binary(nested_schema, bad, false, false, false, &saver), -1);
      TEST_EQ(diag.errors.size(), 1);
    }
    // Corrupt nested_flatbuffer (out-of-bounds root offset inside byte vector).
    {
      flatbuffers::FlatBufferBuilder fbb;
      const uint8_t bad_nested[] = {0xFF, 0xFF, 0xFF, 0xFF};
      auto vec = fbb.CreateVector(bad_nested, sizeof(bad_nested));
      auto start = fbb.StartTable();
      fbb.AddOffset(6, vec);
      fbb.Finish(flatbuffers::Offset<flatbuffers::Table>(fbb.EndTable(start)),
                 "MONS");
      std::string bad(reinterpret_cast<const char*>(fbb.GetBufferPointer()),
                      fbb.GetSize());
      InMemoryFileSaver saver;
      TEST_EQ(run_binary(nested_schema, bad, false, false, false, &saver), -1);
      TEST_EQ(diag.errors.size(), 1);
    }
  }

  // Diamond DAG exceeding kMaxVerifyTables (1,000,000) within depth 25.
  {
    const std::string dag_schema =
        "table Dag { left: Dag; right: Dag; }\n"
        "root_type Dag;\n"
        "file_identifier \"MONS\";\n";
    flatbuffers::FlatBufferBuilder fbb;
    auto leaf_start = fbb.StartTable();
    flatbuffers::Offset<flatbuffers::Table> cur(fbb.EndTable(leaf_start));
    for (int i = 0; i < 25; ++i) {
      auto start = fbb.StartTable();
      fbb.AddOffset(4, cur);
      fbb.AddOffset(6, cur);
      cur = flatbuffers::Offset<flatbuffers::Table>(fbb.EndTable(start));
    }
    fbb.Finish(cur, "MONS");
    std::string dag_bin(reinterpret_cast<const char*>(fbb.GetBufferPointer()),
                        fbb.GetSize());
    InMemoryFileSaver saver;
    TEST_EQ(run_binary(dag_schema, dag_bin, false, false, false, &saver), -1);
    TEST_EQ(diag.errors.size(), 1);
  }

  // Valid normal binary and valid --size-prefixed binary with 1 trailing byte
  // (odd total size) must align cleanly without UBSan misaligned loads.
  {
    InMemoryFileSaver saver;
    std::string odd_bin = valid_bin;
    odd_bin.push_back('\x7f');
    TEST_EQ(run_binary(schema_with_id, odd_bin, false, false, false, &saver),
            0);
    TEST_EQ(diag.errors.size(), 0);
    TEST_ASSERT(saver.saved["in.json"].find("42") != std::string::npos);
  }
  {
    InMemoryFileSaver saver;
    std::string odd_sp_bin = valid_size_prefixed_bin;
    odd_sp_bin.push_back('\x7f');
    TEST_EQ(run_binary(schema_with_id, odd_sp_bin, true, false, false, &saver),
            0);
    TEST_EQ(diag.errors.size(), 0);
    TEST_ASSERT(saver.saved["in.json"].find("99") != std::string::npos);
  }

  // Size-prefixed binary with size_prefix overflowing buffer length and 0.
  {
    InMemoryFileSaver saver;
    std::string bad(12, '\0');
    WriteLe32(&bad, 0, 0xFFFFFFFFU);
    WriteLe32(&bad, 4, 0x10000000U);
    bad.replace(8, 4, "MONS");
    TEST_EQ(run_binary(schema_with_id, bad, true, false, false, &saver), -1);
    TEST_EQ(diag.errors.size(), 1);
  }
  {
    InMemoryFileSaver saver;
    std::string bad(12, '\0');
    WriteLe32(&bad, 0, 0U);
    TEST_EQ(run_binary(schema_with_id, bad, true, true, false, &saver), -1);
    TEST_EQ(diag.errors.size(), 1);
  }

  // Valid minimal empty table binary (vtable_size=4, table_size=4) passes.
  {
    flatbuffers::Parser p;
    TEST_ASSERT(p.Parse("table Empty {} root_type Empty;"));
    TEST_ASSERT(p.Parse("{}"));
    const std::string empty_table_bin(
        reinterpret_cast<const char*>(p.builder_.GetBufferPointer()),
        p.builder_.GetSize());
    InMemoryFileSaver saver;
    TEST_EQ(run_binary("table Empty {} root_type Empty;", empty_table_bin,
                       false, true, false, &saver),
            0);
    TEST_EQ(diag.errors.size(), 0);
    TEST_ASSERT(saver.saved.count("in.json") == 1);
  }

  // --root-type pointing to a fixed struct or unknown type must fail cleanly.
  {
    diag.errors.clear();
    std::map<std::string, std::string> files;
    files["s.fbs"] = schema_struct_and_table;
    ScopedInMemoryFS fs(&files);
    InMemoryFileSaver saver;

    std::vector<const char*> args = {"flatc", "-t", "--root-type", "Pair",
                                     "s.fbs"};
    auto opts = flatc.ParseFromCommandLineArguments(
        static_cast<int>(args.size()), args.data());
    opts.opts.file_saver = &saver;
    TEST_EQ(flatc.Compile(opts), -1);
    TEST_EQ(diag.errors.size(), 1);
  }
  {
    diag.errors.clear();
    std::map<std::string, std::string> files;
    files["s.fbs"] = schema_struct_and_table;
    ScopedInMemoryFS fs(&files);
    InMemoryFileSaver saver;

    std::vector<const char*> args = {"flatc", "-t", "--root-type", "NoSuchType",
                                     "s.fbs"};
    auto opts = flatc.ParseFromCommandLineArguments(
        static_cast<int>(args.size()), args.data());
    opts.opts.file_saver = &saver;
    TEST_EQ(flatc.Compile(opts), -1);
    TEST_EQ(diag.errors.size(), 1);
  }
}

void TestErrorEarlyReturnAndFlexBuffers() {
  TestDiagnostics diag;
  ScopedDiagnostics diag_guard(&diag);

  flatbuffers::FlatCompiler::InitParams params;
  params.warn_fn = RecordWarn;
  params.error_fn = RecordError;
  flatbuffers::FlatCompiler flatc(params);
  TEST_EQ(flatc.RegisterCodeGenerator(
              flatbuffers::FlatCOption{"t", "json", "", "json"},
              std::make_shared<TestJsonCodeGenerator>()),
          true);

  // Corrupt FlexBuffers input with non-exiting error_fn must stop after
  // VerifyBuffer() fails rather than calling GetRoot()/ToString().
  {
    diag.errors.clear();
    std::map<std::string, std::string> files;
    files["bad.flex"] = std::string("\xff\x14\x01", 3);
    ScopedInMemoryFS fs(&files);
    InMemoryFileSaver saver;

    std::vector<const char*> args = {"flatc", "-t", "--flexbuffers",
                                     "bad.flex"};
    auto opts = flatc.ParseFromCommandLineArguments(
        static_cast<int>(args.size()), args.data());
    opts.opts.file_saver = &saver;
    TEST_EQ(flatc.Compile(opts), -1);
    TEST_EQ(diag.errors.size(), 1);
    TEST_EQ(saver.saved.size(), 0);
  }

  // Empty FlexBuffers input must fail cleanly.
  {
    diag.errors.clear();
    std::map<std::string, std::string> files;
    files["empty.flex"] = std::string();
    ScopedInMemoryFS fs(&files);
    InMemoryFileSaver saver;

    std::vector<const char*> args = {"flatc", "-t", "--flexbuffers",
                                     "empty.flex"};
    auto opts = flatc.ParseFromCommandLineArguments(
        static_cast<int>(args.size()), args.data());
    opts.opts.file_saver = &saver;
    TEST_EQ(flatc.Compile(opts), -1);
    TEST_EQ(diag.errors.size(), 1);
  }

  // Valid FlexBuffers binary succeeds.
  {
    flexbuffers::Builder fbb;
    fbb.Int(123);
    fbb.Finish();
    const auto& buf = fbb.GetBuffer();

    diag.errors.clear();
    std::map<std::string, std::string> files;
    files["ok.flex"] =
        std::string(reinterpret_cast<const char*>(buf.data()), buf.size());
    ScopedInMemoryFS fs(&files);
    InMemoryFileSaver saver;

    std::vector<const char*> args = {"flatc", "-t", "--flexbuffers", "ok.flex"};
    auto opts = flatc.ParseFromCommandLineArguments(
        static_cast<int>(args.size()), args.data());
    opts.opts.file_saver = &saver;
    TEST_EQ(flatc.Compile(opts), 0);
    TEST_EQ(diag.errors.size(), 0);
    TEST_EQ_STR(saver.saved["ok.json"].c_str(), "123");
  }

  // Embedded NUL byte in textual schema must be rejected as binary.
  {
    diag.errors.clear();
    std::map<std::string, std::string> files;
    files["nul.fbs"] = std::string("table T {}\0extra", 16);
    ScopedInMemoryFS fs(&files);
    InMemoryFileSaver saver;

    std::vector<const char*> args = {"flatc", "-t", "nul.fbs"};
    auto opts = flatc.ParseFromCommandLineArguments(
        static_cast<int>(args.size()), args.data());
    opts.opts.file_saver = &saver;
    TEST_EQ(flatc.Compile(opts), -1);
    TEST_EQ(diag.errors.size(), 1);
  }

  // Missing input file must return -1 with a single error (no cascade).
  {
    diag.errors.clear();
    std::map<std::string, std::string> files;
    ScopedInMemoryFS fs(&files);
    InMemoryFileSaver saver;

    std::vector<const char*> args = {"flatc", "-t", "missing.fbs"};
    auto opts = flatc.ParseFromCommandLineArguments(
        static_cast<int>(args.size()), args.data());
    opts.opts.file_saver = &saver;
    TEST_EQ(flatc.Compile(opts), -1);
    TEST_EQ(diag.errors.size(), 1);
  }

  // --annotate error paths must return -1 with a single error.
  {
    diag.errors.clear();
    std::map<std::string, std::string> files;
    files["bad.fbs"] = "table { broken syntax";
    files["data.bin"] = std::string(4, '\0');
    ScopedInMemoryFS fs(&files);
    InMemoryFileSaver saver;

    // Missing schema file.
    {
      std::vector<const char*> args = {"flatc", "--annotate", "missing.bfbs",
                                       "data.bin"};
      auto opts = flatc.ParseFromCommandLineArguments(
          static_cast<int>(args.size()), args.data());
      opts.opts.file_saver = &saver;
      TEST_EQ(flatc.Compile(opts), -1);
      TEST_EQ(diag.errors.size(), 1);
    }
    // Unsupported extension.
    {
      diag.errors.clear();
      std::vector<const char*> args = {"flatc", "--annotate", "schema.txt",
                                       "data.bin"};
      auto opts = flatc.ParseFromCommandLineArguments(
          static_cast<int>(args.size()), args.data());
      opts.opts.file_saver = &saver;
      TEST_EQ(flatc.Compile(opts), -1);
      TEST_EQ(diag.errors.size(), 1);
    }
    // Unparseable .fbs schema.
    {
      diag.errors.clear();
      std::vector<const char*> args = {"flatc", "--annotate", "bad.fbs",
                                       "data.bin"};
      auto opts = flatc.ParseFromCommandLineArguments(
          static_cast<int>(args.size()), args.data());
      opts.opts.file_saver = &saver;
      TEST_EQ(flatc.Compile(opts), -1);
      TEST_EQ(diag.errors.size(), 1);
    }
  }

  // --conform with missing schema must return -1 without running GenerateCode.
  {
    diag.errors.clear();
    std::map<std::string, std::string> files;
    files["a.fbs"] = "table T { x: int; } root_type T;";
    ScopedInMemoryFS fs(&files);
    InMemoryFileSaver saver;

    std::vector<const char*> args = {"flatc", "--conform", "missing.fbs",
                                     "a.fbs"};
    auto opts = flatc.ParseFromCommandLineArguments(
        static_cast<int>(args.size()), args.data());
    opts.opts.file_saver = &saver;
    TEST_EQ(flatc.Compile(opts), -1);
    TEST_EQ(diag.errors.size(), 1);
  }
}

void TestUsageFormatting() {
  flatbuffers::FlatCompiler::InitParams params;
  params.warn_fn = RecordWarn;
  params.error_fn = RecordError;
  flatbuffers::FlatCompiler flatc(params);

  const std::string short_usage = flatc.GetShortUsageString("flatc");
  TEST_ASSERT(short_usage.find("Usage: flatc [") == 0);
  TEST_ASSERT(short_usage.find("]...") != std::string::npos);
  TEST_ASSERT(short_usage.find("BINARY_FILE...]") != std::string::npos);
  TEST_ASSERT(short_usage.find(", ]") == std::string::npos);

  const std::string full_usage = flatc.GetUsageString("flatc");
  TEST_ASSERT(full_usage.find("Usage: flatc [OPTION]... FILE...") == 0);

  // Very long program name exercises iterative text wrapping safely.
  const std::string long_prog(4000, 'a');
  const std::string wrapped_short = flatc.GetShortUsageString(long_prog);
  TEST_ASSERT(wrapped_short.find("Usage:") == 0);
  TEST_ASSERT(wrapped_short.find(std::string(80, 'a')) != std::string::npos);
  const std::string wrapped_full = flatc.GetUsageString(long_prog);
  TEST_ASSERT(wrapped_full.find("Usage: " + long_prog) == 0);
}

}  // namespace

void FlatCompilerSafeBuffersTest() {
  TestCommandLineSafety();
  TestBinaryValidation();
  TestErrorEarlyReturnAndFlexBuffers();
  TestUsageFormatting();
}

}  // namespace tests
}  // namespace flatbuffers
