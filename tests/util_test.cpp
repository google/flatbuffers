#include "util_test.h"

#include <cstddef>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

#if (defined(__linux__) || defined(__APPLE__)) && \
    !defined(FLATBUFFERS_NO_FILE_TESTS)
#include <unistd.h>
#endif

#include "flatbuffers/flexbuffers.h"
#include "flatbuffers/util.h"
#include "test_assert.h"

namespace flatbuffers {
namespace tests {
namespace {

template <typename T>
void NumericUtilsTestInteger(const char* lower, const char* upper) {
  T x;
  TEST_EQ(flatbuffers::StringToNumber("1q", &x), false);
  TEST_EQ(x, 0);
  TEST_EQ(flatbuffers::StringToNumber(upper, &x), false);
  TEST_EQ(x, flatbuffers::numeric_limits<T>::max());
  TEST_EQ(flatbuffers::StringToNumber(lower, &x), false);
  auto expval = flatbuffers::is_unsigned<T>::value
                    ? flatbuffers::numeric_limits<T>::max()
                    : flatbuffers::numeric_limits<T>::lowest();
  TEST_EQ(x, expval);
}

template <typename T>
void NumericUtilsTestFloat(const char* lower, const char* upper) {
  T f;
  TEST_EQ(flatbuffers::StringToNumber("", &f), false);
  TEST_EQ(flatbuffers::StringToNumber("1q", &f), false);
  TEST_EQ(f, 0);
  TEST_EQ(flatbuffers::StringToNumber(upper, &f), true);
  TEST_EQ(f, +flatbuffers::numeric_limits<T>::infinity());
  TEST_EQ(flatbuffers::StringToNumber(lower, &f), true);
  TEST_EQ(f, -flatbuffers::numeric_limits<T>::infinity());
}
}  // namespace

void NumericUtilsTest() {
  NumericUtilsTestInteger<uint64_t>("-1", "18446744073709551616");
  NumericUtilsTestInteger<uint8_t>("-1", "256");
  NumericUtilsTestInteger<int64_t>("-9223372036854775809",
                                   "9223372036854775808");
  NumericUtilsTestInteger<int8_t>("-129", "128");
  NumericUtilsTestFloat<float>("-3.4029e+38", "+3.4029e+38");
  NumericUtilsTestFloat<float>("-1.7977e+308", "+1.7977e+308");
}

void IsAsciiUtilsTest() {
  char c = -128;
  for (int cnt = 0; cnt < 256; cnt++) {
    auto alpha = (('a' <= c) && (c <= 'z')) || (('A' <= c) && (c <= 'Z'));
    auto dec = (('0' <= c) && (c <= '9'));
    auto hex = (('a' <= c) && (c <= 'f')) || (('A' <= c) && (c <= 'F'));
    TEST_EQ(flatbuffers::is_alpha(c), alpha);
    TEST_EQ(flatbuffers::is_alnum(c), alpha || dec);
    TEST_EQ(flatbuffers::is_digit(c), dec);
    TEST_EQ(flatbuffers::is_xdigit(c), dec || hex);
    c += 1;
  }
}

void UtilConvertCase() {
  {
    struct TestCase {
      std::string input;
      flatbuffers::Case output_case;
      std::string expected_output;
    };

    std::vector<TestCase> cases;

    // Tests for the common cases
    cases.push_back({"the_quick_brown_fox", flatbuffers::Case::kUpperCamel,
                     "TheQuickBrownFox"});
    cases.push_back({"the_quick_brown_fox", flatbuffers::Case::kLowerCamel,
                     "theQuickBrownFox"});
    cases.push_back({"the_quick_brown_fox", flatbuffers::Case::kSnake,
                     "the_quick_brown_fox"});
    cases.push_back({"the_quick_brown_fox", flatbuffers::Case::kScreamingSnake,
                     "THE_QUICK_BROWN_FOX"});
    cases.push_back({"the_quick_brown_fox", flatbuffers::Case::kAllLower,
                     "the_quick_brown_fox"});
    cases.push_back({"the_quick_brown_fox", flatbuffers::Case::kAllUpper,
                     "THE_QUICK_BROWN_FOX"});
    cases.push_back({"the_quick_brown_fox", flatbuffers::Case::kUnknown,
                     "the_quick_brown_fox"});
    cases.push_back({"the_quick_brown_fox", flatbuffers::Case::kKeep,
                     "the_quick_brown_fox"});
    cases.push_back({"the_quick_brown_fox", flatbuffers::Case::kSnake2,
                     "the_quick_brown_fox"});

    // Tests for some snake_cases where the _ is oddly placed or
    // missing.
    cases.push_back({"single", flatbuffers::Case::kUpperCamel, "Single"});
    cases.push_back({"Single", flatbuffers::Case::kUpperCamel, "Single"});
    cases.push_back({"_leading", flatbuffers::Case::kUpperCamel, "_Leading"});
    cases.push_back({"trailing_", flatbuffers::Case::kUpperCamel, "Trailing_"});
    cases.push_back({"double__underscore", flatbuffers::Case::kUpperCamel,
                     "Double_underscore"});
    cases.push_back({"single", flatbuffers::Case::kLowerCamel, "single"});
    cases.push_back({"Single", flatbuffers::Case::kLowerCamel, "single"});
    cases.push_back({"_leading", flatbuffers::Case::kLowerCamel, "_Leading"});
    cases.push_back({"trailing_", flatbuffers::Case::kLowerCamel, "trailing_"});
    cases.push_back({"double__underscore", flatbuffers::Case::kLowerCamel,
                     "double_underscore"});

    // Tests for some output snake_cases
    cases.push_back({"single", flatbuffers::Case::kSnake, "single"});
    cases.push_back({"single", flatbuffers::Case::kScreamingSnake, "SINGLE"});
    cases.push_back(
        {"_leading", flatbuffers::Case::kScreamingSnake, "_LEADING"});
    cases.push_back(
        {"trailing_", flatbuffers::Case::kScreamingSnake, "TRAILING_"});
    cases.push_back({"double__underscore", flatbuffers::Case::kScreamingSnake,
                     "DOUBLE__UNDERSCORE"});

    for (auto& test_case : cases) {
      TEST_EQ(test_case.expected_output,
              flatbuffers::ConvertCase(test_case.input, test_case.output_case));
    }
  }

  // Tests for the non snake_case inputs.
  {
    struct TestCase {
      flatbuffers::Case input_case;
      std::string input;
      flatbuffers::Case output_case;
      std::string expected_output;
    };

    std::vector<TestCase> cases;

    cases.push_back({flatbuffers::Case::kUpperCamel, "TheQuickBrownFox",
                     flatbuffers::Case::kSnake, "the_quick_brown_fox"});
    cases.push_back({flatbuffers::Case::kLowerCamel, "theQuickBrownFox",
                     flatbuffers::Case::kSnake, "the_quick_brown_fox"});
    cases.push_back({flatbuffers::Case::kSnake, "the_quick_brown_fox",
                     flatbuffers::Case::kSnake, "the_quick_brown_fox"});
    cases.push_back({flatbuffers::Case::kScreamingSnake, "THE_QUICK_BROWN_FOX",
                     flatbuffers::Case::kSnake, "THE_QUICK_BROWN_FOX"});
    cases.push_back({flatbuffers::Case::kAllUpper, "SINGLE",
                     flatbuffers::Case::kSnake, "SINGLE"});
    cases.push_back({flatbuffers::Case::kAllLower, "single",
                     flatbuffers::Case::kSnake, "single"});
    cases.push_back({flatbuffers::Case::kUpperCamel, "ABCtest",
                     flatbuffers::Case::kSnake, "abctest"});
    cases.push_back({flatbuffers::Case::kUpperCamel, "tHe_qUiCk_BrOwN_fOx",
                     flatbuffers::Case::kKeep, "tHe_qUiCk_BrOwN_fOx"});
    cases.push_back({flatbuffers::Case::kLowerCamel, "theQuick12345Fox",
                     flatbuffers::Case::kSnake, "the_quick_12345_fox"});
    cases.push_back({flatbuffers::Case::kLowerCamel, "a12b34c45",
                     flatbuffers::Case::kSnake, "a_12b_34c_45"});
    cases.push_back({flatbuffers::Case::kLowerCamel, "a12b34c45",
                     flatbuffers::Case::kSnake2, "a12_b34_c45"});
    cases.push_back({flatbuffers::Case::kUpperCamel, "Int32Stamped",
                     flatbuffers::Case::kSnake, "int_32_stamped"});
    cases.push_back({flatbuffers::Case::kUpperCamel, "101DogsTest",
                     flatbuffers::Case::kSnake, "101_dogs_test"});
    cases.push_back({flatbuffers::Case::kUpperCamel, "Int32Stamped",
                     flatbuffers::Case::kScreamingSnake, "INT_32_STAMPED"});
    cases.push_back({flatbuffers::Case::kUpperCamel, "101DogsTest",
                     flatbuffers::Case::kScreamingSnake, "101_DOGS_TEST"});

    for (auto& test_case : cases) {
      TEST_EQ(test_case.expected_output,
              flatbuffers::ConvertCase(test_case.input, test_case.output_case,
                                       test_case.input_case));
    }
  }
}

void UtilSafeBuffersTest() {
  // 1. EscapeString bounds checks: truncated multi-byte UTF-8 at end of
  // non-NUL-terminated heap buffers must not read past `length` (previously
  // triggered ASan heap-buffer-overflow via unbounded FromUTF8).
  {
    const std::vector<std::vector<char>> truncated_cases = {
        {'A', static_cast<char>(0xC2)},
        {static_cast<char>(0xE2)},
        {static_cast<char>(0xE2), static_cast<char>(0x82)},
        {static_cast<char>(0xF0)},
        {static_cast<char>(0xF0), static_cast<char>(0x9F)},
        {static_cast<char>(0xF0), static_cast<char>(0x9F),
         static_cast<char>(0x98)},
    };
    const std::vector<std::string> expected_escaped = {
        "\"A\\xC2\"", "\"\\xE2\"",      "\"\\xE2\\x82\"",
        "\"\\xF0\"",  "\"\\xF0\\x9F\"", "\"\\xF0\\x9F\\x98\"",
    };
    for (size_t idx = 0; idx < truncated_cases.size(); ++idx) {
      // Copy into an exact-sized heap vector so ASan redzones immediately
      // follow the final byte with no NUL terminator.
      std::vector<char> exact(truncated_cases[idx]);
      std::string strict_out;
      TEST_EQ(EscapeString(exact.data(), exact.size(), &strict_out,
                           /*allow_non_utf8=*/false, /*natural_utf8=*/false),
              false);

      std::string escaped_out;
      TEST_EQ(EscapeString(exact.data(), exact.size(), &escaped_out,
                           /*allow_non_utf8=*/true, /*natural_utf8=*/false),
              true);
      TEST_EQ_STR(escaped_out.c_str(), expected_escaped[idx].c_str());

      std::string natural_out;
      TEST_EQ(EscapeString(exact.data(), exact.size(), &natural_out,
                           /*allow_non_utf8=*/true, /*natural_utf8=*/true),
              true);
      TEST_EQ_STR(natural_out.c_str(), expected_escaped[idx].c_str());
    }
  }

  // 2. Out-of-slice disclosure regression: when bytes immediately after
  // `length` form valid UTF-8 continuations (e.g., U+00A9 = 0xC2 0xA9),
  // EscapeString must NOT consume bytes beyond `length`.
  {
    const char backing[4] = {static_cast<char>(0xC2), static_cast<char>(0xA9),
                             'X', '\0'};
    std::string out_len1;
    TEST_EQ(EscapeString(backing, 1, &out_len1, /*allow_non_utf8=*/true,
                         /*natural_utf8=*/false),
            true);
    TEST_EQ_STR(out_len1.c_str(), "\"\\xC2\"");

    std::string out_strict;
    TEST_EQ(EscapeString(backing, 1, &out_strict, /*allow_non_utf8=*/false,
                         /*natural_utf8=*/false),
            false);

    // Valid full 2-byte slice produces U+00A9.
    std::string out_len2;
    TEST_EQ(EscapeString(backing, 2, &out_len2, /*allow_non_utf8=*/false,
                         /*natural_utf8=*/false),
            true);
    TEST_EQ_STR(out_len2.c_str(), "\"\\u00A9\"");

    // 4-byte SMP code point U+1F600 (0xF0 0x9F 0x98 0x80) encodes to UTF-16
    // surrogate pair escapes and round-trips in natural_utf8 mode.
    const char emoji[4] = {static_cast<char>(0xF0), static_cast<char>(0x9F),
                           static_cast<char>(0x98), static_cast<char>(0x80)};
    std::string emoji_escaped;
    TEST_EQ(EscapeString(emoji, sizeof(emoji), &emoji_escaped, false, false),
            true);
    TEST_EQ_STR(emoji_escaped.c_str(), "\"\\uD83D\\uDE00\"");

    std::string emoji_natural;
    TEST_EQ(EscapeString(emoji, sizeof(emoji), &emoji_natural, false, true),
            true);
    TEST_EQ(emoji_natural.size(), static_cast<size_t>(6));

    // Embedded NUL byte and nullptr guards.
    const char with_nul[3] = {'a', '\0', 'b'};
    std::string nul_escaped;
    TEST_EQ(
        EscapeString(with_nul, sizeof(with_nul), &nul_escaped, false, false),
        true);
    TEST_EQ_STR(nul_escaped.c_str(), "\"a\\u0000b\"");

    std::string empty_null;
    TEST_EQ(EscapeString(nullptr, 0, &empty_null, false, false), true);
    TEST_EQ_STR(empty_null.c_str(), "\"\"");
    TEST_EQ(EscapeString(nullptr, 4, &empty_null, true, false), false);
    TEST_EQ(EscapeString("abc", 3, nullptr, true, false), false);
  }

  // 3. End-to-end FlexBuffers Blob ToString() regressions: non-NUL-terminated
  // blob ending in a UTF-8 lead byte must not read past blob end or consume
  // adjacent sibling blob metadata (e.g., 0xA9 length byte -> "\u00A9").
  {
    flexbuffers::Builder fbb;
    const uint8_t raw_blob[2] = {0x41, 0xC2};
    fbb.Blob(raw_blob, sizeof(raw_blob));
    fbb.Finish();
    const std::string text = flexbuffers::GetRoot(fbb.GetBuffer()).ToString();
    TEST_EQ_STR(text.c_str(), "\"A\\xC2\"");
  }
  {
    flexbuffers::Builder fbb;
    auto start = fbb.StartVector();
    const uint8_t b1[1] = {0xC2};
    const std::vector<uint8_t> b2(0xA9, 0x42);
    fbb.Blob(b1, sizeof(b1));
    fbb.Blob(b2.data(), b2.size());
    fbb.EndVector(start, false, false);
    fbb.Finish();
    auto vec = flexbuffers::GetRoot(fbb.GetBuffer()).AsVector();
    TEST_EQ_STR(vec[0].ToString().c_str(), "\"\\xC2\"");
  }

  // 4. FromUTF8 / ToUTF8 defensive checks.
  {
    TEST_EQ(FromUTF8(nullptr), -1);
    const char* null_ptr = nullptr;
    TEST_EQ(FromUTF8(&null_ptr), -1);

    const char ascii_nul[2] = {'Z', '\0'};
    const char* p = ascii_nul;
    TEST_EQ(FromUTF8(&p), static_cast<int>('Z'));
    TEST_EQ(static_cast<std::ptrdiff_t>(p - ascii_nul),
            static_cast<std::ptrdiff_t>(1));
    TEST_EQ(FromUTF8(&p), 0);
    TEST_EQ(static_cast<std::ptrdiff_t>(p - ascii_nul),
            static_cast<std::ptrdiff_t>(2));

    // Truncated multi-byte sequence before NUL returns -1 without reading past
    // NUL.
    const char trunc_utf8[3] = {static_cast<char>(0xE2),
                                static_cast<char>(0x82), '\0'};
    const char* tp = trunc_utf8;
    TEST_EQ(FromUTF8(&tp), -1);

    // Invalid continuation byte immediately stops scanning.
    std::vector<char> bad_cont = {static_cast<char>(0xF0), 'A'};
    const char* bp = bad_cont.data();
    TEST_EQ(FromUTF8(&bp), -1);

    // Overlong encoding (0xC0 0xAF), UTF-16 surrogate (0xED 0xA0 0x80), and
    // > U+10FFFF (0xF4 0x90 0x80 0x80) rejected.
    const char overlong[3] = {static_cast<char>(0xC0), static_cast<char>(0xAF),
                              '\0'};
    const char* op = overlong;
    TEST_EQ(FromUTF8(&op), -1);
    const char surrogate[4] = {static_cast<char>(0xED), static_cast<char>(0xA0),
                               static_cast<char>(0x80), '\0'};
    const char* sp = surrogate;
    TEST_EQ(FromUTF8(&sp), -1);
    const char above_max[5] = {static_cast<char>(0xF4), static_cast<char>(0x90),
                               static_cast<char>(0x80), static_cast<char>(0x80),
                               '\0'};
    const char* ap = above_max;
    TEST_EQ(FromUTF8(&ap), -1);

    // Valid ToUTF8 -> FromUTF8 round-trip and nullptr guard.
    TEST_EQ(ToUTF8(0x1F600, nullptr), -1);
    std::string encoded;
    TEST_EQ(ToUTF8(0x1F600, &encoded), 4);
    const char* ep = encoded.c_str();
    TEST_EQ(FromUTF8(&ep), 0x1F600);
    TEST_EQ(static_cast<std::ptrdiff_t>(ep - encoded.c_str()),
            static_cast<std::ptrdiff_t>(4));
  }

  // 5. StringToNumber / StringToIntegerImpl span-based prefix & sign handling.
  {
    int64_t i64 = 0;
    TEST_EQ(StringToNumber("0x1a", &i64), true);
    TEST_EQ(i64, static_cast<int64_t>(0x1a));
    TEST_EQ(StringToNumber("  -0X20", &i64), true);
    TEST_EQ(i64, static_cast<int64_t>(-0x20));
    TEST_EQ(StringToNumber("0", &i64), true);
    TEST_EQ(i64, static_cast<int64_t>(0));
    TEST_EQ(StringToNumber("", &i64), false);
    TEST_EQ(StringToIntegerImpl<int64_t>(nullptr, "42"), false);

    uint64_t u64 = 0;
    TEST_EQ(StringToNumber("  -42", &u64), false);
    TEST_EQ(u64, (flatbuffers::numeric_limits<uint64_t>::max)());
    TEST_EQ(StringToNumber("-0", &u64), true);
    TEST_EQ(u64, static_cast<uint64_t>(0));
    TEST_EQ(StringToNumber("0xFF", &u64), true);
    TEST_EQ(u64, static_cast<uint64_t>(0xFF));
  }

  // 6. BufferToHexText safe span handling and max_length boundary values.
  {
    TEST_EQ_STR(BufferToHexText(nullptr, 16, 80, "[", "]").c_str(), "[]");
    const uint8_t bytes[3] = {0x01, 0xAB, 0xFF};
    TEST_EQ_STR(BufferToHexText(bytes, sizeof(bytes), 80, "", "").c_str(),
                "0x01,0xAB,0xFF");
    // Must not overflow start_offset + max_length when max_length == SIZE_MAX.
    TEST_EQ_STR(BufferToHexText(bytes, sizeof(bytes),
                                (std::numeric_limits<size_t>::max)(), "", "")
                    .c_str(),
                "0x01,0xAB,0xFF");
    // Small max_length wraps cleanly without underflow.
    TEST_EQ_STR(BufferToHexText(bytes, sizeof(bytes), 0, "", ";").c_str(),
                "0x01,;\n0xAB,;\n0xFF;");
  }

  // 7. Path and string utility bounds/null safety.
  {
    TEST_EQ_STR(RelativeToRootPath("", "").c_str(), "//");
    const std::string abs_ab = PosixPath(AbsolutePath("/a/b"));
    const std::string expected_empty_project =
        (!abs_ab.empty() && abs_ab.front() == '/') ? ("/" + abs_ab)
                                                   : ("//" + abs_ab);
    TEST_EQ_STR(RelativeToRootPath("", "/a/b").c_str(),
                expected_empty_project.c_str());
    TEST_EQ_STR(RelativeToRootPath("/a/b", "").c_str(), "//../../");
    TEST_EQ_STR(RelativeToRootPath("/a/b", "/a/b/c.fbs").c_str(), "//c.fbs");
    TEST_EQ_STR(RelativeToRootPath("/a/b/d", "/a/c/x.fbs").c_str(),
                "//../../c/x.fbs");

    TEST_EQ_STR(ConCatPathFileName("", "").c_str(), "");
    TEST_EQ_STR(ConCatPathFileName(".", "").c_str(), "");
    TEST_EQ_STR(ConCatPathFileName("./", "a.fbs").c_str(), "a.fbs");
    TEST_EQ_STR(ConCatPathFileName("dir\\", "a.fbs").c_str(), "dir/a.fbs");

    TEST_EQ_STR(StripPrefix("abc", "abcdef").c_str(), "abc");
    TEST_EQ_STR(StripPrefix("abcdef", "abc").c_str(), "def");
    TEST_EQ_STR(StripPrefix("", "abc").c_str(), "");

    TEST_EQ_STR(PosixPath(static_cast<const char*>(nullptr)).c_str(), "");
    TEST_EQ_STR(RemoveStringQuotes("").c_str(), "");
    TEST_EQ_STR(RemoveStringQuotes("\"").c_str(), "\"");
    TEST_EQ_STR(RemoveStringQuotes("\"hi\"").c_str(), "hi");

    TEST_EQ(FileExists(nullptr), false);
    TEST_EQ(DirExists(nullptr), false);
    TEST_EQ(ReadEnvironmentVariable(nullptr), false);
    std::string dummy;
    TEST_EQ(LoadFile(nullptr, true, &dummy), false);
    TEST_EQ(LoadFile("nonexistent_flatbuffers_file_xyz", true, nullptr), false);
    TEST_EQ(SaveFile(nullptr, "a", 1, true), false);
    TEST_EQ(SaveFile("nonexistent_flatbuffers_dir_xyz", nullptr, 4, true),
            false);
  }

#ifndef FLATBUFFERS_NO_FILE_TESTS
  // 8. SaveFile / LoadFile empty 0-byte and binary round-trip + error check.
  {
    std::string tmp_dir;
    std::string file_path = "util_safe_buffers_test.bin";
    if (ReadEnvironmentVariable("TEST_TMPDIR", &tmp_dir) && !tmp_dir.empty()) {
      file_path = ConCatPathFileName(tmp_dir, file_path);
    }

    // 0-byte binary file round-trip (must not dereference empty string[0]).
    TEST_EQ(SaveFile(file_path.c_str(), nullptr, 0, true), true);
    std::string loaded = "stale";
    TEST_EQ(LoadFile(file_path.c_str(), true, &loaded), true);
    TEST_EQ(loaded.empty(), true);

    // Non-empty binary payload with embedded NULs round-trip.
    const char payload[5] = {'\x00', '\x01', '\xC2', '\x00', '\xFF'};
    TEST_EQ(SaveFile(file_path.c_str(), payload, sizeof(payload), true), true);
    TEST_EQ(LoadFile(file_path.c_str(), true, &loaded), true);
    TEST_EQ(loaded.size(), sizeof(payload));
    TEST_EQ(loaded[2], static_cast<char>(0xC2));
    std::remove(file_path.c_str());

    // Unwritable path reports false.
    TEST_EQ(SaveFile("/nonexistent_flatbuffers_dir_xyz/out.bin", payload,
                     sizeof(payload), true),
            false);

#if defined(__linux__) || defined(__APPLE__)
    // Non-seekable pipe stream in binary mode must fall back cleanly instead of
    // casting tellg() == -1 to SIZE_MAX and throwing std::length_error.
    {
      int fds[2] = {-1, -1};
      TEST_EQ(pipe(fds), 0);
      const char pipe_msg[] = "hello-pipe";
      const ssize_t written = write(fds[1], pipe_msg, sizeof(pipe_msg) - 1);
      TEST_EQ(written, static_cast<ssize_t>(sizeof(pipe_msg) - 1));
      close(fds[1]);
      const std::string pipe_path = "/dev/fd/" + NumToString(fds[0]);
      std::string pipe_loaded;
      TEST_EQ(LoadFile(pipe_path.c_str(), true, &pipe_loaded), true);
      TEST_EQ_STR(pipe_loaded.c_str(), "hello-pipe");
      close(fds[0]);
    }
#endif
  }
#endif  // FLATBUFFERS_NO_FILE_TESTS
}

}  // namespace tests
}  // namespace flatbuffers
