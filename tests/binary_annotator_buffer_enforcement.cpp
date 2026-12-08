#include <cstddef>
#include <cstdint>

#include "binary_annotator_buffer.h"

bool BinaryAnnotatorBufferEnforcementProbe(const uint8_t* data, size_t size,
                                           size_t offset) {
  const flatbuffers::bounded::BufferView buffer(data, size);
  flatbuffers::BinarySizePrefix prefix = {0};
  return flatbuffers::ReadBinarySizePrefix(buffer, offset, prefix);
}
