/*
 * Copyright 2015 Google Inc. All rights reserved.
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

#ifndef FLATBUFFERS_HASH_H_
#define FLATBUFFERS_HASH_H_

#include <cstdint>
#include <cstring>
#include <string>

#include "flatbuffers/flatbuffers.h"

namespace flatbuffers {

template <typename T>
struct FnvTraits {
  static const T kFnvPrime;
  static const T kOffsetBasis;
};

template <>
struct FnvTraits<uint32_t> {
  static const uint32_t kFnvPrime = 0x01000193;
  static const uint32_t kOffsetBasis = 0x811C9DC5;
};

template <>
struct FnvTraits<uint64_t> {
  static const uint64_t kFnvPrime = 0x00000100000001b3ULL;
  static const uint64_t kOffsetBasis = 0xcbf29ce484222645ULL;
};

template <typename T>
T HashFnv1(const char* input) {
  T hash = FnvTraits<T>::kOffsetBasis;
  for (const char* c = input; *c; ++c) {
    hash *= FnvTraits<T>::kFnvPrime;
    hash ^= static_cast<unsigned char>(*c);
  }
  return hash;
}

template <typename T>
T HashFnv1a(const char* input) {
  T hash = FnvTraits<T>::kOffsetBasis;
  for (const char* c = input; *c; ++c) {
    hash ^= static_cast<unsigned char>(*c);
    hash *= FnvTraits<T>::kFnvPrime;
  }
  return hash;
}

// Bounded counterparts that preserve the legacy C-string stopping rule.
// Unlike the pointer overloads, these functions never read beyond the
// std::string's stored extent when the input contains no NUL terminator.
template <typename T>
T HashFnv1CString(const std::string& input) {
  T hash = FnvTraits<T>::kOffsetBasis;
  for (std::string::const_iterator c = input.begin();
       c != input.end() && *c != '\0'; ++c) {
    hash *= FnvTraits<T>::kFnvPrime;
    hash ^= static_cast<unsigned char>(*c);
  }
  return hash;
}

template <typename T>
T HashFnv1aCString(const std::string& input) {
  T hash = FnvTraits<T>::kOffsetBasis;
  for (std::string::const_iterator c = input.begin();
       c != input.end() && *c != '\0'; ++c) {
    hash ^= static_cast<unsigned char>(*c);
    hash *= FnvTraits<T>::kFnvPrime;
  }
  return hash;
}

// Length-bearing overloads for callers that already own a bounded string.
// Iterating the std::string range includes embedded NUL bytes and avoids
// rescanning through the legacy C-string overload.
template <typename T>
T HashFnv1String(const std::string& input) {
  T hash = FnvTraits<T>::kOffsetBasis;
  for (std::string::const_iterator c = input.begin(); c != input.end(); ++c) {
    hash *= FnvTraits<T>::kFnvPrime;
    hash ^= static_cast<unsigned char>(*c);
  }
  return hash;
}

// Hashes a bounded string with the legacy C-string stopping rule. The scan
// never advances past the string's carried extent and returns false for an
// empty string or one beginning with NUL, matching the legacy caller's
// no-content behavior.
template <typename T>
bool TryHashFnv1aCString(const std::string& input, T& hash) {
  if (input.empty() || input[0] == '\0') return false;
  T result = FnvTraits<T>::kOffsetBasis;
  for (std::string::const_iterator c = input.begin();
       c != input.end() && *c != '\0'; ++c) {
    result ^= static_cast<unsigned char>(*c);
    result *= FnvTraits<T>::kFnvPrime;
  }
  hash = result;
  return true;
}

template <typename T>
T HashFnv1aString(const std::string& input) {
  T hash = FnvTraits<T>::kOffsetBasis;
  for (std::string::const_iterator c = input.begin(); c != input.end(); ++c) {
    hash ^= static_cast<unsigned char>(*c);
    hash *= FnvTraits<T>::kFnvPrime;
  }
  return hash;
}

template <>
inline uint16_t HashFnv1<uint16_t>(const char* input) {
  uint32_t hash = HashFnv1<uint32_t>(input);
  return (hash >> 16) ^ (hash & 0xffff);
}

template <>
inline uint16_t HashFnv1a<uint16_t>(const char* input) {
  uint32_t hash = HashFnv1a<uint32_t>(input);
  return (hash >> 16) ^ (hash & 0xffff);
}

template <>
inline uint16_t HashFnv1String<uint16_t>(const std::string& input) {
  uint32_t hash = HashFnv1String<uint32_t>(input);
  return (hash >> 16) ^ (hash & 0xffff);
}

template <>
inline uint16_t HashFnv1aString<uint16_t>(const std::string& input) {
  uint32_t hash = HashFnv1aString<uint32_t>(input);
  return (hash >> 16) ^ (hash & 0xffff);
}

template <>
inline uint16_t HashFnv1CString<uint16_t>(const std::string& input) {
  uint32_t hash = HashFnv1CString<uint32_t>(input);
  return (hash >> 16) ^ (hash & 0xffff);
}

template <>
inline uint16_t HashFnv1aCString<uint16_t>(const std::string& input) {
  uint32_t hash = HashFnv1aCString<uint32_t>(input);
  return (hash >> 16) ^ (hash & 0xffff);
}

template <typename T>
struct NamedHashFunction {
  const char* name;

  typedef T (*HashFunction)(const char*);
  typedef T (*HashFunctionForString)(const std::string&);
  HashFunction function;
};

const NamedHashFunction<uint16_t> kHashFunctions16[] = {
    {"fnv1_16", HashFnv1<uint16_t>},
    {"fnv1a_16", HashFnv1a<uint16_t>},
};

const NamedHashFunction<uint32_t> kHashFunctions32[] = {
    {"fnv1_32", HashFnv1<uint32_t>},
    {"fnv1a_32", HashFnv1a<uint32_t>},
};

const NamedHashFunction<uint64_t> kHashFunctions64[] = {
    {"fnv1_64", HashFnv1<uint64_t>},
    {"fnv1a_64", HashFnv1a<uint64_t>},
};

inline NamedHashFunction<uint16_t>::HashFunction FindHashFunction16(
    const char* name) {
  for (const auto& hash_function : kHashFunctions16) {
    if (std::strcmp(name, hash_function.name) == 0) {
      return hash_function.function;
    }
  }
  return nullptr;
}

inline NamedHashFunction<uint32_t>::HashFunction FindHashFunction32(
    const char* name) {
  for (const auto& hash_function : kHashFunctions32) {
    if (std::strcmp(name, hash_function.name) == 0) {
      return hash_function.function;
    }
  }
  return nullptr;
}

inline NamedHashFunction<uint64_t>::HashFunction FindHashFunction64(
    const char* name) {
  for (const auto& hash_function : kHashFunctions64) {
    if (std::strcmp(name, hash_function.name) == 0) {
      return hash_function.function;
    }
  }
  return nullptr;
}

// Extent-aware lookup and dispatch for in-tree callers that retain the input
// string. The original C-string overloads and function-pointer table remain
// intact for source and ABI compatibility.
inline NamedHashFunction<uint16_t>::HashFunctionForString FindHashFunction16(
    const std::string& name) {
  typedef NamedHashFunction<uint16_t>::HashFunctionForString Function;
  if (name == "fnv1_16")
    return static_cast<Function>(&HashFnv1String<uint16_t>);
  if (name == "fnv1a_16")
    return static_cast<Function>(&HashFnv1aString<uint16_t>);
  return nullptr;
}

inline NamedHashFunction<uint32_t>::HashFunctionForString FindHashFunction32(
    const std::string& name) {
  typedef NamedHashFunction<uint32_t>::HashFunctionForString Function;
  if (name == "fnv1_32")
    return static_cast<Function>(&HashFnv1String<uint32_t>);
  if (name == "fnv1a_32")
    return static_cast<Function>(&HashFnv1aString<uint32_t>);
  return nullptr;
}

inline NamedHashFunction<uint64_t>::HashFunctionForString FindHashFunction64(
    const std::string& name) {
  typedef NamedHashFunction<uint64_t>::HashFunctionForString Function;
  if (name == "fnv1_64")
    return static_cast<Function>(&HashFnv1String<uint64_t>);
  if (name == "fnv1a_64")
    return static_cast<Function>(&HashFnv1aString<uint64_t>);
  return nullptr;
}

// Length-carrying dispatch for callers that must preserve the C-string
// algorithms' stop-at-NUL semantics. The legacy pointer function table stays
// intact while owned input uses its stored extent.
inline NamedHashFunction<uint16_t>::HashFunctionForString
FindHashFunction16CString(const std::string& name) {
  typedef NamedHashFunction<uint16_t>::HashFunctionForString Function;
  if (name == "fnv1_16")
    return static_cast<Function>(&HashFnv1CString<uint16_t>);
  if (name == "fnv1a_16")
    return static_cast<Function>(&HashFnv1aCString<uint16_t>);
  return nullptr;
}

inline NamedHashFunction<uint32_t>::HashFunctionForString
FindHashFunction32CString(const std::string& name) {
  typedef NamedHashFunction<uint32_t>::HashFunctionForString Function;
  if (name == "fnv1_32")
    return static_cast<Function>(&HashFnv1CString<uint32_t>);
  if (name == "fnv1a_32")
    return static_cast<Function>(&HashFnv1aCString<uint32_t>);
  return nullptr;
}

inline NamedHashFunction<uint64_t>::HashFunctionForString
FindHashFunction64CString(const std::string& name) {
  typedef NamedHashFunction<uint64_t>::HashFunctionForString Function;
  if (name == "fnv1_64")
    return static_cast<Function>(&HashFnv1CString<uint64_t>);
  if (name == "fnv1a_64")
    return static_cast<Function>(&HashFnv1aCString<uint64_t>);
  return nullptr;
}

}  // namespace flatbuffers

#endif  // FLATBUFFERS_HASH_H_
