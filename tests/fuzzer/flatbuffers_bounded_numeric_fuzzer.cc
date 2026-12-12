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
#include <stddef.h>
#include <stdint.h>

#include <cstdlib>
#include <string>

#include "flatbuffers/util.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size > 65536) return 0;
  const std::string input =
      size ? std::string(reinterpret_cast<const char*>(data), size)
           : std::string();

  int64_t legacy_signed = 0;
  int64_t bounded_signed = 0;
  const bool legacy_signed_ok =
      flatbuffers::StringToNumber(input.c_str(), &legacy_signed);
  const bool bounded_signed_ok =
      flatbuffers::StringToNumber(input, &bounded_signed);
  if (legacy_signed_ok != bounded_signed_ok ||
      legacy_signed != bounded_signed) {
    std::abort();
  }

  uint64_t legacy_unsigned = 0;
  uint64_t bounded_unsigned = 0;
  const bool legacy_unsigned_ok =
      flatbuffers::StringToNumber(input.c_str(), &legacy_unsigned);
  const bool bounded_unsigned_ok =
      flatbuffers::StringToNumber(input, &bounded_unsigned);
  if (legacy_unsigned_ok != bounded_unsigned_ok ||
      legacy_unsigned != bounded_unsigned) {
    std::abort();
  }

  const int bases[] = {0, 2, 8, 10, 16, 36};
  for (size_t i = 0; i < sizeof(bases) / sizeof(bases[0]); ++i) {
    if (flatbuffers::StringToInt(input.c_str(), bases[i]) !=
            flatbuffers::StringToInt(input, bases[i]) ||
        flatbuffers::StringToUInt(input.c_str(), bases[i]) !=
            flatbuffers::StringToUInt(input, bases[i])) {
      std::abort();
    }
  }
  return 0;
}
