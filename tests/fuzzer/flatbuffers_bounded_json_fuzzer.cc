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

#include <string>

#include "flatbuffers/idl.h"

namespace {
flatbuffers::Parser parser;
const size_t kMaxInputSize = 65536;
}  // namespace

extern "C" int LLVMFuzzerInitialize(int*, char***) {
  const char schema[] =
      "table Child { value:uint (id:0); label:string (id:1); }"
      " table Root { value:uint (id:0); label:string (id:1); "
      "payload:[ubyte] (flexbuffer, id:2); nums:[uint] (id:3); "
      "labels:[string] (id:4); child:Child (id:5); "
      "children:[Child] (id:6); nested:[ubyte] "
      "(nested_flatbuffer: \"Child\", id:7); } root_type Root;";
  if (!parser.Parse(schema)) return 1;
  parser.opts.json_nested_flexbuffers = true;
  parser.opts.json_nested_flatbuffers = true;
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size > kMaxInputSize) return 0;
  std::string output;
  parser.opts.size_prefixed = false;
  flatbuffers::GenText(parser, data, size, &output);
  output.clear();
  parser.opts.size_prefixed = true;
  flatbuffers::GenText(parser, data, size, &output);
  return 0;
}
