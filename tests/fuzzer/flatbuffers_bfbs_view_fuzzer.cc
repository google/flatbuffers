#include <cstddef>
#include <cstdint>

#include "binary_annotator.h"
#include "bfbs_view.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  flatbuffers::BfbsView view;
  if (flatbuffers::BfbsView::Create(data, size, view)) {
    const reflection::Object* root = nullptr;
    view.GetRootTable(root);
    std::string file_identifier;
    view.GetStringField(view.schema(), reflection::Schema::VT_FILE_IDENT,
                        file_identifier);
    if (root) {
      std::string root_name;
      std::string root_declaration_file;
      view.GetStringField(root, reflection::Object::VT_NAME, root_name);
      view.GetStringField(root, reflection::Object::VT_DECLARATION_FILE,
                          root_declaration_file);
    }
    view.ForAllObjects([&](const reflection::Object* object) {
      view.ForAllDocumentationField(
          object, reflection::Object::VT_DOCUMENTATION,
          [](const std::string&) {});
      view.ForAllFields(object, false, [&](const reflection::Field* field) {
        view.ForAllDocumentationField(
            field, reflection::Field::VT_DOCUMENTATION,
            [](const std::string&) {});
      });
    });
    view.ForAllEnums([&](const reflection::Enum* enum_def) {
      view.ForAllDocumentationField(
          enum_def, reflection::Enum::VT_DOCUMENTATION,
          [](const std::string&) {});
      view.ForAllEnumValues(
          enum_def, [&](const reflection::EnumVal* enum_value) {
            view.ForAllDocumentationField(
                enum_value, reflection::EnumVal::VT_DOCUMENTATION,
                [](const std::string&) {});
            std::string enum_value_name;
            int64_t enum_value_number = 0;
            view.GetStringField(enum_value, reflection::EnumVal::VT_NAME,
                                enum_value_name);
            view.GetScalarField(enum_value, reflection::EnumVal::VT_VALUE,
                                int64_t{0}, enum_value_number);
          });
    });
  }

  // Inputs may also frame a BFBS followed by an arbitrary FlatBuffer. This
  // reaches the production BinaryAnnotator path with both caller extents.
  flatbuffers::bounded::BufferView input(data, size);
  uint32_t schema_size_value;
  if (!input.Read(0, schema_size_value)) return 0;
  const size_t prefix_size = sizeof(flatbuffers::uoffset_t);
  const size_t schema_size = static_cast<size_t>(schema_size_value);
  if (schema_size > input.size() - prefix_size) return 0;
  const size_t binary_offset = prefix_size + schema_size;
  flatbuffers::bounded::BufferView schema_bytes;
  flatbuffers::bounded::BufferView binary_bytes;
  if (!input.Subview(prefix_size, schema_size, schema_bytes) ||
      !input.Subview(binary_offset, input.size() - binary_offset,
                     binary_bytes)) {
    return 0;
  }
  const uint8_t* schema_data = nullptr;
  const uint8_t* binary_data = nullptr;
  if (!schema_bytes.GetSpan(0, schema_bytes.size(), schema_data) ||
      !binary_bytes.GetSpan(0, binary_bytes.size(), binary_data)) {
    return 0;
  }

  flatbuffers::BinaryAnnotator annotator(
      schema_data, schema_bytes.size(), binary_data, binary_bytes.size(),
      false);
  annotator.Annotate();
  return 0;
}
