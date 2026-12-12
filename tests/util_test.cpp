#include "util_test.h"

#include <cerrno>

#include "flatbuffers/hash.h"
#include "flatbuffers/util.h"
#include "test_assert.h"

namespace flatbuffers {
namespace tests {
namespace {

void HashLookupTest() {
  TEST_EQ(FindHashFunction16("fnv1_16"), HashFnv1<uint16_t>);
  TEST_EQ(FindHashFunction16("fnv1a_16"), HashFnv1a<uint16_t>);
  TEST_EQ(FindHashFunction16("unknown") == nullptr, true);
  TEST_EQ(FindHashFunction32("fnv1_32"), HashFnv1<uint32_t>);
  TEST_EQ(FindHashFunction32("fnv1a_32"), HashFnv1a<uint32_t>);
  TEST_EQ(FindHashFunction32("unknown") == nullptr, true);
  TEST_EQ(FindHashFunction64("fnv1_64"), HashFnv1<uint64_t>);
  TEST_EQ(FindHashFunction64("fnv1a_64"), HashFnv1a<uint64_t>);
  TEST_EQ(FindHashFunction64("unknown") == nullptr, true);

  const std::string algorithm16("fnv1_16");
  const std::string algorithm32("fnv1a_32");
  const std::string algorithm64("unknown");
  const auto bounded16 = FindHashFunction16(algorithm16);
  const auto bounded32 = FindHashFunction32(algorithm32);
  TEST_ASSERT(bounded16 != nullptr);
  TEST_ASSERT(bounded32 != nullptr);
  TEST_EQ(bounded16(std::string("abc")), HashFnv1<uint16_t>("abc"));
  TEST_EQ(bounded32(std::string("abc")), HashFnv1a<uint32_t>("abc"));
  TEST_EQ(FindHashFunction64(algorithm64) == nullptr, true);

  std::string c_string_input("abc");
  c_string_input.push_back(static_cast<char>(0));
  c_string_input.append("tail");
  TEST_EQ(HashFnv1CString<uint16_t>(c_string_input), HashFnv1<uint16_t>("abc"));
  TEST_EQ(HashFnv1CString<uint32_t>(c_string_input), HashFnv1<uint32_t>("abc"));
  TEST_EQ(HashFnv1CString<uint64_t>(c_string_input), HashFnv1<uint64_t>("abc"));
  TEST_EQ(HashFnv1aCString<uint16_t>(c_string_input),
          HashFnv1a<uint16_t>("abc"));
  TEST_EQ(HashFnv1aCString<uint32_t>(c_string_input),
          HashFnv1a<uint32_t>("abc"));
  TEST_EQ(HashFnv1aCString<uint64_t>(c_string_input),
          HashFnv1a<uint64_t>("abc"));
  const auto bounded_fnv16 = FindHashFunction16CString(algorithm16);
  const auto bounded_fnv32 = FindHashFunction32CString(algorithm32);
  const auto bounded_fnv64 = FindHashFunction64CString(std::string("fnv1a_64"));
  TEST_ASSERT(bounded_fnv16 != nullptr);
  TEST_ASSERT(bounded_fnv32 != nullptr);
  TEST_ASSERT(bounded_fnv64 != nullptr);
  TEST_EQ(bounded_fnv16(c_string_input), HashFnv1<uint16_t>("abc"));
  TEST_EQ(bounded_fnv32(c_string_input), HashFnv1a<uint32_t>("abc"));
  TEST_EQ(bounded_fnv64(c_string_input), HashFnv1a<uint64_t>("abc"));

  const std::string embedded_nul("a\0b", 3);
  TEST_NE(HashFnv1aString<uint32_t>(embedded_nul), HashFnv1a<uint32_t>("a"));
  uint32_t c_string_hash = 0;
  TEST_ASSERT(TryHashFnv1aCString<uint32_t>(embedded_nul, c_string_hash));
  TEST_EQ(c_string_hash, HashFnv1a<uint32_t>("a"));
  const std::string leading_nul("\0x", 2);
  TEST_ASSERT(!TryHashFnv1aCString<uint32_t>(leading_nul, c_string_hash));
  TEST_EQ(c_string_hash, HashFnv1a<uint32_t>("a"));
  TEST_EQ(FindHashFunction16(std::string("fnv1_16\0x", 9)) == nullptr, true);
}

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

static void BoundedStringNumericTest() {
  int64_t signed_value = 7;
  TEST_EQ(StringToNumber(std::string("0"), &signed_value), true);
  TEST_EQ(signed_value, 0);
  TEST_EQ(StringToNumber(std::string("  -0X2A"), &signed_value), true);
  TEST_EQ(signed_value, -42);
  TEST_EQ(StringToNumber(std::string("0x"), &signed_value), false);
  TEST_EQ(signed_value, 0);

  uint64_t unsigned_value = 0;
  TEST_EQ(StringToNumber(std::string("-1"), &unsigned_value), false);
  TEST_EQ(unsigned_value, (flatbuffers::numeric_limits<uint64_t>::max)());

  uint8_t small_value = 0;
  TEST_EQ(StringToNumber(std::string("255"), &small_value), true);
  TEST_EQ(small_value, 255);
  TEST_EQ(StringToNumber(std::string("256"), &small_value), false);
  TEST_EQ(small_value, 255);

  double floating_value = 0;
  TEST_EQ(StringToNumber(std::string("1.25"), &floating_value), true);
  TEST_EQ(floating_value, 1.25);

  // Keep the established NUL-terminated conversion behavior for compatibility.
  const std::string embedded_nul("12\0tail", 7);
  TEST_EQ(StringToNumber(embedded_nul, &signed_value), true);
  TEST_EQ(signed_value, 12);

  TEST_EQ(StringToInt(std::string("-17")), -17);
  TEST_EQ(StringToInt(std::string("invalid")), 0);
  TEST_EQ(StringToInt(std::string("ff"), 16), 255);
  TEST_EQ(StringToUInt(std::string("255")), 255U);
  TEST_EQ(StringToUInt(std::string("ff"), 16), 255U);
  TEST_EQ(StringToUInt(std::string("-1")),
          (flatbuffers::numeric_limits<uint64_t>::max)());
  const char bounded_decimal[] = {'-', '1', '7'};
  TEST_EQ(
      StringToInt(span<const char>(bounded_decimal, sizeof(bounded_decimal))),
      -17);
  const char truncated_prefix[] = {'0', 'x'};
  TEST_EQ(StringToInt(
              span<const char>(truncated_prefix, sizeof(truncated_prefix)), 16),
          0);
  const char bounded_float[] = {'-', '2', '.', '5', 'e', '1'};
  double parsed_bounded_float = 0.0;
  TEST_ASSERT(
      StringToNumber(span<const char>(bounded_float, sizeof(bounded_float)),
                     &parsed_bounded_float));
  TEST_EQ(parsed_bounded_float, -25.0);
  const char invalid_bounded_float[] = {'1', '.', '2', 'x'};
  parsed_bounded_float = 77.0;
  TEST_ASSERT(!StringToNumber(
      span<const char>(invalid_bounded_float, sizeof(invalid_bounded_float)),
      &parsed_bounded_float));
  TEST_EQ(parsed_bounded_float, 0.0);
  const char embedded_nul_float[] = {'1', '\0', '2'};
  parsed_bounded_float = 77.0;
  TEST_ASSERT(!StringToNumber(
      span<const char>(embedded_nul_float, sizeof(embedded_nul_float)),
      &parsed_bounded_float));
  TEST_EQ(parsed_bounded_float, 0.0);

  const char* numeric_inputs[] = {"0",
                                  "0009",
                                  "  -0X2A",
                                  "0x",
                                  "0X10",
                                  "09",
                                  "010",
                                  "-0",
                                  "-1",
                                  "18446744073709551615",
                                  "18446744073709551616",
                                  "-18446744073709551616",
                                  "9223372036854775807",
                                  "9223372036854775808",
                                  "-9223372036854775808",
                                  "-9223372036854775809",
                                  "  +00042",
                                  "junk42",
                                  "0x10junk"};
  for (const char* input : numeric_inputs) {
    int64_t legacy_signed = 0;
    int64_t bounded_signed = 0;
    const bool legacy_signed_ok = StringToNumber(input, &legacy_signed);
    const bool bounded_signed_ok =
        StringToNumber(std::string(input), &bounded_signed);
    TEST_EQ(bounded_signed_ok, legacy_signed_ok);
    TEST_EQ(bounded_signed, legacy_signed);

    uint64_t legacy_unsigned = 0;
    uint64_t bounded_unsigned = 0;
    const bool legacy_unsigned_ok = StringToNumber(input, &legacy_unsigned);
    const bool bounded_unsigned_ok =
        StringToNumber(std::string(input), &bounded_unsigned);
    TEST_EQ(bounded_unsigned_ok, legacy_unsigned_ok);
    TEST_EQ(bounded_unsigned, legacy_unsigned);
  }

  int64_t legacy_overflow = 0;
  int64_t bounded_overflow = 0;
  errno = 0;
  const bool legacy_overflow_ok =
      StringToNumber("999999999999999999999999x", &legacy_overflow);
  const int legacy_overflow_errno = errno;
  errno = 0;
  const bool bounded_overflow_ok = StringToNumber(
      std::string("999999999999999999999999x"), &bounded_overflow);
  TEST_EQ(bounded_overflow_ok, legacy_overflow_ok);
  TEST_EQ(bounded_overflow, legacy_overflow);
  TEST_EQ(errno, legacy_overflow_errno);
}

void NumericUtilsTest() {
  HashLookupTest();
  BoundedStringNumericTest();
  NumericUtilsTestInteger<uint64_t>("-1", "18446744073709551616");
  NumericUtilsTestInteger<uint8_t>("-1", "256");
  NumericUtilsTestInteger<int64_t>("-9223372036854775809",
                                   "9223372036854775808");
  NumericUtilsTestInteger<int8_t>("-129", "128");
  NumericUtilsTestFloat<float>("-3.4029e+38", "+3.4029e+38");
  NumericUtilsTestFloat<float>("-1.7977e+308", "+1.7977e+308");
}

void StripPrefixTest() {
  TEST_EQ(StripPrefix("folder/file", "folder/"), std::string("file"));
  TEST_EQ(StripPrefix("folder/file", "other/"), std::string("folder/file"));
  TEST_EQ(StripPrefix("x", "longer"), std::string("x"));
  TEST_EQ(StripPrefix("folder/file", ""), std::string("folder/file"));

  const std::string embedded_nul("abc\0tail", 8);
  TEST_EQ(StripPrefix(embedded_nul, "abc"), std::string("\0tail", 5));
  const std::string nul_prefix("a\0x", 3);
  const std::string nul_path("a\0yzz", 5);
  TEST_EQ(StripPrefix(nul_path, nul_prefix), std::string("zz"));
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

void BoundedUTF8Test() {
  // One ASCII letter, a euro sign, and a grinning face.
  const std::string text = "A\xE2\x82\xAC\xF0\x9F\x98\x80";
  auto cursor = text.begin();
  TEST_EQ(0x41, internal::ReadUTF8(cursor, 1));
  auto prefix = cursor;
  TEST_EQ(-1, internal::ReadUTF8(prefix, 2));
  TEST_ASSERT(prefix == cursor);
  TEST_EQ(0x20AC, internal::ReadUTF8(cursor, 3));
  TEST_EQ(0x1F600, internal::ReadUTF8(cursor, 4));
  TEST_ASSERT(cursor == text.end());
  TEST_EQ(-1, internal::ReadUTF8(cursor, 0));

  const std::string malformed("\xE2\x28\xAC", 3);
  auto malformed_cursor = malformed.begin();
  TEST_EQ(-1, internal::ReadUTF8(malformed_cursor, malformed.size()));
  auto after_lead = malformed.begin();
  ++after_lead;
  TEST_ASSERT(malformed_cursor == after_lead);

  const span<const char> bounded(text.data(), text.size());
  size_t consumed = 99;
  TEST_EQ(0x41, internal::ReadUTF8(bounded, 0, consumed));
  TEST_EQ(static_cast<size_t>(1), consumed);
  TEST_EQ(0x20AC, internal::ReadUTF8(bounded, 1, consumed));
  TEST_EQ(static_cast<size_t>(3), consumed);
  const span<const char> truncated(text.data() + 1, 2);
  TEST_EQ(-1, internal::ReadUTF8(truncated, 0, consumed));
  TEST_EQ(static_cast<size_t>(0), consumed);
  TEST_EQ(-1, internal::ReadUTF8(bounded, bounded.size(), consumed));
  TEST_EQ(static_cast<size_t>(0), consumed);

  std::string escaped;
  TEST_EQ(true, EscapeString(text.data(), 4, &escaped, false, false));
  TEST_EQ_STR("\"A\\u20AC\"", escaped.c_str());
  escaped.clear();
  TEST_EQ(true, EscapeString(text.data() + 1, 3, &escaped, false, true));
  TEST_EQ(escaped, std::string("\"") + text.substr(1, 3) + "\"");
}

void BufferToHexTextTest() {
  const uint8_t bytes[] = {0xAB, 0x00, 0xFF};
  TEST_EQ(std::string("0xAB,0x00,0xFF"),
          BufferToHexText(bytes, sizeof(bytes), 80, "", ""));
  TEST_EQ(std::string("prefixsuffix"),
          BufferToHexText(nullptr, sizeof(bytes), 80, "prefix", "suffix"));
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

}  // namespace tests
}  // namespace flatbuffers
