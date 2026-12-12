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

#include <algorithm>
#include <cstdlib>

#include "flatbuffers/idl.h"
#include "flatbuffers/reflection.h"

namespace {

const size_t kMaxInputSize = 1 << 20;

bool EqualBuffers(const flatbuffers::Parser& lhs,
                  const flatbuffers::Parser& rhs) {
  const size_t lhs_size = lhs.builder_.GetSize();
  const size_t rhs_size = rhs.builder_.GetSize();
  if (lhs_size != rhs_size) return false;
  return std::equal(lhs.builder_.GetBufferPointer(),
                    lhs.builder_.GetBufferPointer() + lhs_size,
                    rhs.builder_.GetBufferPointer());
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size < FLATBUFFERS_MIN_BUFFER_SIZE || size > kMaxInputSize) return 0;

  // Exercise the extent-aware production entry point on arbitrary malformed
  // input too. Previously the fuzzer returned before Parser::Deserialize for
  // every input rejected by the generated verifier, leaving its bounded
  // rejection path uncovered for truncated and structurally invalid buffers.
  flatbuffers::Parser bounded_parser;
  const bool bounded_ok = bounded_parser.Deserialize(data, size);

  flatbuffers::Verifier verifier(data, size);
  if (!reflection::VerifySchemaBuffer(verifier)) {
    if (bounded_ok) std::abort();
    return 0;
  }

  flatbuffers::Parser pointer_parser;
  const bool pointer_ok =
      pointer_parser.Deserialize(reflection::GetSchema(data));
  if (bounded_ok != pointer_ok) std::abort();
  if (!bounded_ok) return 0;

  bounded_parser.Serialize();
  pointer_parser.Serialize();
  if (!EqualBuffers(bounded_parser, pointer_parser)) std::abort();
  return 0;
}
