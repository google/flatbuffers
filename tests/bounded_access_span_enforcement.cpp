#include "flatbuffers/bounded_access_span.h"

namespace flatbuffers {
namespace bounded {

// Compile-only C++11 coverage for the zero-copy bridge from an extent-carrying
// FlatBuffers span to the strict bounded access API.
void BoundedSpanCompilerEnforcement(span<const uint8_t> input) {
  const BufferView buffer = MakeBufferView(input);
  const uint8_t* element = nullptr;
  flatbuffers::TryGetSpanElement(input, 0, element);
  uint8_t byte = 0;
  buffer.GetByte(0, byte);
  const uint8_t* bytes = nullptr;
  buffer.GetSpan(0, buffer.size(), bytes);
}

}  // namespace bounded
}  // namespace flatbuffers
