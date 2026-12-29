#include "util_test.h"

#include <climits>
#include <cstdint>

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

  // NumToString integer formatting across signed, unsigned, char, and bool
  // types (including boundaries and all 2-digit decimal pairs 00..99).
  TEST_EQ_STR(flatbuffers::NumToString(false).c_str(), "0");
  TEST_EQ_STR(flatbuffers::NumToString(true).c_str(), "1");
  TEST_EQ_STR(flatbuffers::NumToString(static_cast<signed char>(-128)).c_str(),
              "-128");
  TEST_EQ_STR(flatbuffers::NumToString(static_cast<signed char>(-1)).c_str(),
              "-1");
  TEST_EQ_STR(flatbuffers::NumToString(static_cast<signed char>(127)).c_str(),
              "127");
  TEST_EQ_STR(flatbuffers::NumToString(static_cast<unsigned char>(0)).c_str(),
              "0");
  TEST_EQ_STR(flatbuffers::NumToString(static_cast<unsigned char>(255)).c_str(),
              "255");
  TEST_EQ_STR(flatbuffers::NumToString(static_cast<char>(65)).c_str(), "65");

  TEST_EQ_STR(
      flatbuffers::NumToString(std::numeric_limits<int16_t>::min()).c_str(),
      "-32768");
  TEST_EQ_STR(
      flatbuffers::NumToString(std::numeric_limits<int16_t>::max()).c_str(),
      "32767");
  TEST_EQ_STR(
      flatbuffers::NumToString(std::numeric_limits<uint16_t>::max()).c_str(),
      "65535");

  TEST_EQ_STR(
      flatbuffers::NumToString(std::numeric_limits<int32_t>::min()).c_str(),
      "-2147483648");
  TEST_EQ_STR(flatbuffers::NumToString(static_cast<int32_t>(-100)).c_str(),
              "-100");
  TEST_EQ_STR(flatbuffers::NumToString(static_cast<int32_t>(-99)).c_str(),
              "-99");
  TEST_EQ_STR(flatbuffers::NumToString(static_cast<int32_t>(-10)).c_str(),
              "-10");
  TEST_EQ_STR(flatbuffers::NumToString(static_cast<int32_t>(-9)).c_str(), "-9");
  TEST_EQ_STR(flatbuffers::NumToString(static_cast<int32_t>(-1)).c_str(), "-1");
  TEST_EQ_STR(flatbuffers::NumToString(static_cast<int32_t>(0)).c_str(), "0");
  TEST_EQ_STR(flatbuffers::NumToString(static_cast<int32_t>(1)).c_str(), "1");
  TEST_EQ_STR(
      flatbuffers::NumToString(std::numeric_limits<int32_t>::max()).c_str(),
      "2147483647");
  TEST_EQ_STR(
      flatbuffers::NumToString(std::numeric_limits<uint32_t>::max()).c_str(),
      "4294967295");

  TEST_EQ_STR(
      flatbuffers::NumToString(std::numeric_limits<int64_t>::min()).c_str(),
      "-9223372036854775808");
  TEST_EQ_STR(
      flatbuffers::NumToString(std::numeric_limits<int64_t>::min() + 1).c_str(),
      "-9223372036854775807");
  TEST_EQ_STR(flatbuffers::NumToString(INT64_C(-4294967296)).c_str(),
              "-4294967296");
  TEST_EQ_STR(flatbuffers::NumToString(INT64_C(-4294967295)).c_str(),
              "-4294967295");
  TEST_EQ_STR(
      flatbuffers::NumToString(std::numeric_limits<int64_t>::max()).c_str(),
      "9223372036854775807");
  TEST_EQ_STR(flatbuffers::NumToString(UINT64_C(0)).c_str(), "0");
  TEST_EQ_STR(flatbuffers::NumToString(UINT64_C(4294967295)).c_str(),
              "4294967295");
  TEST_EQ_STR(flatbuffers::NumToString(UINT64_C(4294967296)).c_str(),
              "4294967296");
  TEST_EQ_STR(flatbuffers::NumToString(UINT64_C(9223372036854775808)).c_str(),
              "9223372036854775808");
  TEST_EQ_STR(flatbuffers::NumToString(std::numeric_limits<uint64_t>::max() - 1)
                  .c_str(),
              "18446744073709551614");
  TEST_EQ_STR(
      flatbuffers::NumToString(std::numeric_limits<uint64_t>::max()).c_str(),
      "18446744073709551615");

  // Exhaustively check all 2-digit decimal pairs 00..99 in 32-bit, 64-bit, and
  // tail positions.
  for (int pair = 0; pair < 100; ++pair) {
    char d0 = static_cast<char>('0' + pair / 10);
    char d1 = static_cast<char>('0' + pair % 10);
    std::string expected_tail;
    if (pair >= 10) expected_tail.push_back(d0);
    expected_tail.push_back(d1);
    TEST_EQ_STR(flatbuffers::NumToString(pair).c_str(), expected_tail.c_str());

    std::string expected_1xx = "1";
    expected_1xx.push_back(d0);
    expected_1xx.push_back(d1);
    TEST_EQ_STR(flatbuffers::NumToString(100 + pair).c_str(),
                expected_1xx.c_str());

    std::string expected_u64 = "100000000";
    expected_u64.push_back(d0);
    expected_u64.push_back(d1);
    TEST_EQ_STR(flatbuffers::NumToString(UINT64_C(10000000000) +
                                         static_cast<uint64_t>(pair))
                    .c_str(),
                expected_u64.c_str());
  }

  // IntToStringHex across all 16 hex digits, zero, widths <= 0, overflow
  // widths, 8-digit max, wide padding (> 8), and EscapeString/BufferToHexText.
  static const char kExpectedHex[17] = "0123456789ABCDEF";
  for (int d = 0; d < 16; ++d) {
    std::string exp1(1, kExpectedHex[d]);
    std::string exp2 = std::string("0") + kExpectedHex[d];
    TEST_EQ_STR(flatbuffers::IntToStringHex(d, 1).c_str(), exp1.c_str());
    TEST_EQ_STR(flatbuffers::IntToStringHex(d, 2).c_str(), exp2.c_str());
  }
  TEST_EQ_STR(flatbuffers::IntToStringHex(0, -5).c_str(), "0");
  TEST_EQ_STR(flatbuffers::IntToStringHex(0, 0).c_str(), "0");
  TEST_EQ_STR(flatbuffers::IntToStringHex(0x23, 8).c_str(), "00000023");
  TEST_EQ_STR(flatbuffers::IntToStringHex(0x1234, 2).c_str(), "1234");
  TEST_EQ_STR(flatbuffers::IntToStringHex(0x7FFFFFFF, 8).c_str(), "7FFFFFFF");
  TEST_EQ_STR(flatbuffers::IntToStringHex(0x23, 12).c_str(), "000000000023");
  TEST_EQ_STR(flatbuffers::IntToStringHex(0x23, 40).c_str(),
              (std::string(38, '0') + "23").c_str());

  const char raw_bytes[2] = {0x01, static_cast<char>(0xAB)};
  std::string escaped;
  TEST_EQ(flatbuffers::EscapeString(raw_bytes, 2, &escaped, true, false), true);
  TEST_EQ_STR(escaped.c_str(), "\"\\u0001\\xAB\"");
  const uint8_t hex_bytes[3] = {0x00, 0x23, 0xFF};
  TEST_EQ_STR(flatbuffers::BufferToHexText(hex_bytes, 3, 80, "", "").c_str(),
              "0x00,0x23,0xFF");

  // Non-integral fallback (unscoped enum) and long/unsigned long types.
  enum TestEnum { kTestEnumVal = 42 };
  TEST_EQ_STR(flatbuffers::NumToString(kTestEnumVal).c_str(), "42");
  TEST_EQ_STR(flatbuffers::NumToString(static_cast<long>(-123456L)).c_str(),
              "-123456");
  TEST_EQ_STR(
      flatbuffers::NumToString(static_cast<unsigned long>(123456UL)).c_str(),
      "123456");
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

}  // namespace tests
}  // namespace flatbuffers
