#include <flatbuffers/flatbuffers.h>
#include <flatbuffers/util.h>

int main() {
  flatbuffers::FlatBufferBuilder builder;
  if (flatbuffers::StripExtension("test.fbs") != "test") return 1;
  return 0;
}
