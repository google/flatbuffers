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

#ifndef FLATBUFFERS_BOUNDED_NUMERIC_H_
#define FLATBUFFERS_BOUNDED_NUMERIC_H_

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <string>
#include <type_traits>

#include "flatbuffers/stl_emulation.h"

namespace flatbuffers {
namespace bounded {
namespace detail {

inline bool IsAsciiDigit(char c) { return c >= '0' && c <= '9'; }

inline int DigitValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'z') return c - 'a' + 10;
  if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
  return -1;
}

inline bool IsSpace(unsigned char c) {
  if (c == ' ' || (c >= '\t' && c <= '\r')) return true;
#if defined(FLATBUFFERS_LOCALE_INDEPENDENT) && \
    (FLATBUFFERS_LOCALE_INDEPENDENT > 0)
  return false;
#else
  return c >= 0x80 && std::isspace(c) != 0;
#endif
}

}  // namespace detail

// Reads one character from a length-bearing input after checking its index.
inline bool ReadCharacter(const std::string& input, size_t index, char& value) {
  if (index >= input.size()) return false;
  value = input[index];
  return true;
}

inline bool ReadCharacter(span<const char> input, size_t index, char& value) {
  if (index >= input.size() ||
      index > static_cast<size_t>((std::numeric_limits<ptrdiff_t>::max)())) {
    return false;
  }
  std::copy_n(std::next(input.data(), static_cast<ptrdiff_t>(index)), 1,
              &value);
  return true;
}

// Parses an integer from the NUL-terminated prefix of any length-bearing
// character range. Embedded NUL bytes retain the established C-string
// conversion behavior. The span overload reads without copying its input.
template <typename T, typename Input>
inline bool ParseInteger(const Input& input, T* value, int base = 0,
                         bool check_errno = true) {
  static_assert(
      std::is_same<T, int64_t>::value || std::is_same<T, uint64_t>::value,
      "ParseInteger supports int64_t and uint64_t");
  assert(value != nullptr);
  if (check_errno) errno = 0;

  const size_t input_size = input.size();
  size_t first_digit = 0;
  char character = 0;
  int actual_base = base;
  if (actual_base <= 0) {
    while (first_digit < input_size &&
           ReadCharacter(input, first_digit, character) && character != '\0' &&
           !detail::IsAsciiDigit(character)) {
      ++first_digit;
    }
    actual_base = 10;
    char prefix = 0;
    char prefix_character = 0;
    if (first_digit < input_size && ReadCharacter(input, first_digit, prefix) &&
        prefix == '0' && first_digit + 1 < input_size &&
        ReadCharacter(input, first_digit + 1, prefix_character) &&
        prefix_character != '\0' &&
        (prefix_character == 'x' || prefix_character == 'X')) {
      actual_base = 16;
    }
  }
  if (actual_base < 2 || actual_base > 36) {
    errno = EINVAL;
    *value = 0;
    return false;
  }

  size_t cursor = 0;
  while (cursor < input_size && ReadCharacter(input, cursor, character) &&
         character != '\0' &&
         detail::IsSpace(static_cast<unsigned char>(character))) {
    ++cursor;
  }
  bool negative = false;
  if (cursor < input_size && ReadCharacter(input, cursor, character) &&
      (character == '+' || character == '-')) {
    negative = character == '-';
    ++cursor;
  }

  if (actual_base == 16 && input_size - cursor >= 3) {
    char first = 0;
    char second = 0;
    char third = 0;
    if (ReadCharacter(input, cursor, first) &&
        ReadCharacter(input, cursor + 1, second) &&
        ReadCharacter(input, cursor + 2, third) && first == '0' &&
        second != '\0' && (second == 'x' || second == 'X') &&
        detail::DigitValue(third) >= 0 &&
        detail::DigitValue(third) < actual_base) {
      cursor += 2;
    }
  }

  const bool is_signed = std::is_signed<T>::value;
  uint64_t limit = (std::numeric_limits<uint64_t>::max)();
  if (is_signed) {
    const uint64_t signed_max =
        static_cast<uint64_t>((std::numeric_limits<int64_t>::max)());
    limit = negative ? signed_max + 1 : signed_max;
  }

  const uint64_t base_value = static_cast<uint64_t>(actual_base);
  const uint64_t max_quotient = limit / base_value;
  const uint64_t max_remainder = limit % base_value;
  uint64_t magnitude = 0;
  bool saw_digit = false;
  bool overflow = false;
  while (cursor < input_size && ReadCharacter(input, cursor, character) &&
         character != '\0') {
    const int digit = detail::DigitValue(character);
    if (digit < 0 || digit >= actual_base) break;
    saw_digit = true;
    const uint64_t digit_value = static_cast<uint64_t>(digit);
    if (magnitude > max_quotient ||
        (magnitude == max_quotient && digit_value > max_remainder)) {
      overflow = true;
      magnitude = limit;
    } else if (!overflow) {
      magnitude = magnitude * base_value + digit_value;
    }
    ++cursor;
  }

  if (overflow) errno = ERANGE;
  if (!saw_digit ||
      (cursor < input_size &&
       (!ReadCharacter(input, cursor, character) || character != '\0'))) {
    *value = 0;
    return false;
  }

  if (is_signed) {
    if (negative) {
      if (magnitude ==
          static_cast<uint64_t>((std::numeric_limits<int64_t>::max)()) + 1) {
        *value = (std::numeric_limits<int64_t>::min)();
      } else {
        *value = static_cast<int64_t>(-static_cast<int64_t>(magnitude));
      }
    } else {
      *value = static_cast<int64_t>(magnitude);
    }
  } else if (overflow) {
    *value = (std::numeric_limits<uint64_t>::max)();
  } else {
    *value = negative ? static_cast<uint64_t>(0) - magnitude : magnitude;
  }
  return !check_errno || !overflow;
}

}  // namespace bounded
}  // namespace flatbuffers

#endif  // FLATBUFFERS_BOUNDED_NUMERIC_H_
