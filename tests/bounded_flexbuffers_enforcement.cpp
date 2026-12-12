#include <cstddef>
#include <cstdint>
#include <string>

#include "flatbuffers/bounded_flexbuffers_view.h"

void BoundedFlexbuffersEnforcementProbe(const uint8_t* data, size_t size) {
  flatbuffers::bounded::FlexBufferView view;
  if (!flatbuffers::bounded::FlexBufferView::Create(data, size, view)) return;
  int64_t integer = 0;
  uint64_t unsigned_integer = 0;
  bool boolean = false;
  double floating_point = 0;
  size_t count = 0;
  flatbuffers::bounded::StringView string;
  flatbuffers::bounded::FlexVectorView vector;
  flatbuffers::bounded::FlexMapView map;
  flatbuffers::bounded::FlexTypedVectorView typed_vector;
  flatbuffers::bounded::FlexValueView element;
  flatbuffers::bounded::StringView key;
  int64_t vector_integer = 0;
  view.GetInt(integer);
  view.GetUInt(unsigned_integer);
  view.GetBool(boolean);
  view.GetDouble(floating_point);
  view.GetString(string);
  view.GetVectorSize(count);
  view.GetVector(vector);
  view.GetTypedVector(typed_vector);
  view.GetMap(map);
  vector.GetValue(0, element);
  vector.GetString(0, string);
  vector.GetMap(0, map);
  vector.GetVector(0, vector);
  map.GetKey(0, key);
  map.GetValue(0, element);
  element.GetIntFromString(integer);
  element.GetUIntFromString(unsigned_integer);
  map.GetVectorInt(std::string(), 0, vector_integer);
  map.GetVector(std::string(), vector);
  map.GetMap(std::string(), map);
  map.GetInt(std::string(), integer);
  map.GetUInt(std::string(), unsigned_integer);
  map.GetBool(std::string(), boolean);
  map.GetDouble(std::string(), floating_point);
  map.GetString(std::string(), string);
  typed_vector.GetValue(0, element);
  typed_vector.GetKey(0, key);
  typed_vector.GetInt(0, integer);
  typed_vector.GetUInt(0, unsigned_integer);
  typed_vector.GetBool(0, boolean);
  typed_vector.GetDouble(0, floating_point);
  std::string rendered;
  view.ToString(true, true, rendered);
}
