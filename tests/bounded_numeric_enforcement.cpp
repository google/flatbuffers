#include <cstdint>
#include <string>

#include "flatbuffers/bounded_numeric.h"

namespace {
void InstantiateBoundedIntegerConversions() {
  int64_t signed_value = 0;
  uint64_t unsigned_value = 0;
  flatbuffers::bounded::ParseInteger(std::string("0x2a"), &signed_value);
  flatbuffers::bounded::ParseInteger(std::string("42"), &unsigned_value, 10);
  const char digits[] = {'4', '2'};
  flatbuffers::bounded::ParseInteger(
      flatbuffers::span<const char>(digits, sizeof(digits)), &unsigned_value,
      10);
}
}  // namespace
