#include "bfbs_generator_test.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

#include "bfbs_gen.h"
#include "flatbuffers/buffer.h"
#include "monster_test_bfbs_generated.h"
#include "test_assert.h"

namespace flatbuffers {
namespace tests {
namespace {

class TestBfbsGenerator : public BaseBfbsGenerator {
 public:
  TestBfbsGenerator()
      : generated_(false),
        schema_(nullptr),
        object_index_parity_(false),
        enum_index_parity_(false),
        bounded_iteration_parity_(false),
        field_iteration_parity_(false),
        enum_value_iteration_parity_(false),
        enum_value_accessor_parity_(false),
        root_metadata_parity_(false),
        object_metadata_parity_(false),
        type_accessor_parity_(false),
        documentation_iteration_parity_(false),
        documentation_count_(0) {}

  using BaseBfbsGenerator::GenerateCode;

  Status GenerateCode(const Parser&, const std::string&,
                      const std::string&) FLATBUFFERS_OVERRIDE {
    return NOT_IMPLEMENTED;
  }

  Status GenerateFromBfbsView(const BfbsView& schema_view,
                              const CodeGenOptions&) FLATBUFFERS_OVERRIDE {
    generated_ = true;
    schema_ = schema_view.schema();
    const reflection::Schema* schema = schema_;
    if (!schema) return FAILED_VERIFICATION;
    const reflection::Object* bounded_root = nullptr;
    std::string bounded_root_name;
    std::string bounded_root_file;
    std::string bounded_file_ident;
    root_metadata_parity_ =
        GetSchemaRootTable(bounded_root) &&
        bounded_root == schema->root_table() &&
        schema_view.GetSchemaStringField(reflection::Schema::VT_FILE_IDENT,
                                         bounded_file_ident);
    if (root_metadata_parity_ && bounded_root) {
      root_metadata_parity_ =
          GetSchemaStringField(bounded_root, reflection::Object::VT_NAME,
                               bounded_root_name) &&
          GetSchemaStringField(bounded_root,
                               reflection::Object::VT_DECLARATION_FILE,
                               bounded_root_file) &&
          bounded_root_name == bounded_root->name()->str() &&
          bounded_root_file == bounded_root->declaration_file()->str();
    }
    root_metadata_parity_ = root_metadata_parity_ &&
                            bounded_file_ident == schema->file_ident()->str();
    object_metadata_parity_ = true;
    for (uoffset_t object_index = 0; object_index < schema->objects()->size();
         ++object_index) {
      const reflection::Object* object = schema->objects()->Get(object_index);
      std::string name;
      std::string declaration_file;
      object_metadata_parity_ =
          object_metadata_parity_ &&
          IsSchemaObjectStruct(object) == object->is_struct() &&
          GetSchemaObjectFieldCount(object) == object->fields()->size() &&
          GetSchemaStringField(object, reflection::Object::VT_NAME, name) &&
          GetSchemaStringField(object, reflection::Object::VT_DECLARATION_FILE,
                               declaration_file) &&
          name == object->name()->str() &&
          declaration_file == object->declaration_file()->str() &&
          ReadSchemaScalarField(object, reflection::Object::VT_MINALIGN,
                                int32_t{0}) == object->minalign() &&
          ReadSchemaScalarField(object, reflection::Object::VT_BYTESIZE,
                                int32_t{0}) == object->bytesize();
    }
    for (uoffset_t enum_index = 0; enum_index < schema->enums()->size();
         ++enum_index) {
      const reflection::Enum* enum_def = schema->enums()->Get(enum_index);
      std::string name;
      std::string declaration_file;
      object_metadata_parity_ =
          object_metadata_parity_ &&
          GetSchemaStringField(enum_def, reflection::Enum::VT_NAME, name) &&
          GetSchemaStringField(enum_def, reflection::Enum::VT_DECLARATION_FILE,
                               declaration_file) &&
          name == enum_def->name()->str() &&
          declaration_file == enum_def->declaration_file()->str() &&
          GetSchemaEnumUnderlyingType(enum_def) ==
              enum_def->underlying_type()->base_type();
    }
    type_accessor_parity_ = true;
    for (uoffset_t object_index = 0; object_index < schema->objects()->size();
         ++object_index) {
      const reflection::Object* object = schema->objects()->Get(object_index);
      for (uoffset_t field_index = 0; field_index < object->fields()->size();
           ++field_index) {
        const reflection::Type* type =
            object->fields()->Get(field_index)->type();
        const auto expected_object = [&](reflection::BaseType selected) {
          return type->index() >= 0 && selected == reflection::Obj &&
                         static_cast<uoffset_t>(type->index()) <
                             schema->objects()->size()
                     ? schema->objects()->Get(
                           static_cast<uoffset_t>(type->index()))
                     : nullptr;
        };
        const auto expected_enum = [&](reflection::BaseType selected) {
          return type->index() >= 0 && selected != reflection::Obj &&
                         static_cast<uoffset_t>(type->index()) <
                             schema->enums()->size()
                     ? schema->enums()->Get(
                           static_cast<uoffset_t>(type->index()))
                     : nullptr;
        };
        const reflection::Object* base_object =
            expected_object(type->base_type());
        const reflection::Object* element_object =
            expected_object(type->element());
        const bool field_type_parity =
            GetSchemaFieldType(object->fields()->Get(field_index)) == type &&
            GetObject(type) == base_object &&
            GetObject(type, true) == element_object &&
            GetEnum(type) == expected_enum(type->base_type()) &&
            GetEnum(type, true) == expected_enum(type->element()) &&
            IsStruct(type) == (base_object && base_object->is_struct()) &&
            IsStruct(type, true) ==
                (element_object && element_object->is_struct()) &&
            IsTable(type) != IsStruct(type) &&
            IsTable(type, true) != IsStruct(type, true);
        type_accessor_parity_ = type_accessor_parity_ && field_type_parity;
      }
    }
    bounded_iteration_parity_ = true;
    size_t bounded_object_count = 0;
    size_t bounded_enum_count = 0;
    bounded_iteration_parity_ =
        ForAllSchemaObjects([&](const reflection::Object* object) {
          bounded_iteration_parity_ =
              bounded_iteration_parity_ &&
              object == schema->objects()->Get(
                            static_cast<uoffset_t>(bounded_object_count));
          ++bounded_object_count;
        }) &&
        ForAllSchemaEnums([&](const reflection::Enum* enum_def) {
          bounded_iteration_parity_ =
              bounded_iteration_parity_ &&
              enum_def == schema->enums()->Get(
                              static_cast<uoffset_t>(bounded_enum_count));
          ++bounded_enum_count;
        }) &&
        bounded_object_count == schema->objects()->size() &&
        bounded_enum_count == schema->enums()->size() &&
        bounded_iteration_parity_;
    documentation_iteration_parity_ = true;
    auto check_documentation =
        [&](const void* owner_table, voffset_t field,
            const flatbuffers::Vector<flatbuffers::Offset<flatbuffers::String>>*
                documentation) {
          if (!documentation) return;
          size_t index = 0;
          ForAllSchemaDocumentationField(
              owner_table, field, [&](const std::string& text) {
                documentation_iteration_parity_ =
                    documentation_iteration_parity_ &&
                    index < documentation->size() &&
                    text == documentation->Get(static_cast<uoffset_t>(index))
                                ->str();
                ++index;
              });
          documentation_iteration_parity_ =
              documentation_iteration_parity_ && index == documentation->size();
          documentation_count_ += index;
        };
    for (uoffset_t object_index = 0; object_index < schema->objects()->size();
         ++object_index) {
      const auto* object = schema->objects()->Get(object_index);
      check_documentation(object, reflection::Object::VT_DOCUMENTATION,
                          object->documentation());
      for (uoffset_t field_index = 0; field_index < object->fields()->size();
           ++field_index) {
        check_documentation(
            object->fields()->Get(field_index),
            reflection::Field::VT_DOCUMENTATION,
            object->fields()->Get(field_index)->documentation());
      }
    }
    for (uoffset_t enum_index = 0; enum_index < schema->enums()->size();
         ++enum_index) {
      const auto* enum_def = schema->enums()->Get(enum_index);
      check_documentation(enum_def, reflection::Enum::VT_DOCUMENTATION,
                          enum_def->documentation());
      for (uoffset_t value_index = 0; value_index < enum_def->values()->size();
           ++value_index) {
        check_documentation(
            enum_def->values()->Get(value_index),
            reflection::EnumVal::VT_DOCUMENTATION,
            enum_def->values()->Get(value_index)->documentation());
      }
    }
    field_iteration_parity_ = true;
    for (uoffset_t object_index = 0; object_index < schema->objects()->size();
         ++object_index) {
      const reflection::Object* object = schema->objects()->Get(object_index);
      std::vector<const reflection::Field*> fields_by_id(
          object->fields()->size(), nullptr);
      for (uoffset_t i = 0; i < object->fields()->size(); ++i) {
        const reflection::Field* field = object->fields()->Get(i);
        if (field->id() < fields_by_id.size()) {
          fields_by_id[field->id()] = field;
        }
      }
      size_t field_index = 0;
      BaseBfbsGenerator::ForAllFields(
          object, false, [&](const reflection::Field* field) {
            field_iteration_parity_ = field_iteration_parity_ &&
                                      field_index < fields_by_id.size() &&
                                      field == fields_by_id[field_index];
            ++field_index;
          });
      field_iteration_parity_ =
          field_iteration_parity_ && field_index == fields_by_id.size();
      field_index = 0;
      BaseBfbsGenerator::ForAllFields(
          object, true, [&](const reflection::Field* field) {
            field_iteration_parity_ =
                field_iteration_parity_ && field_index < fields_by_id.size() &&
                field == fields_by_id[fields_by_id.size() - 1 - field_index];
            ++field_index;
          });
      field_iteration_parity_ =
          field_iteration_parity_ && field_index == fields_by_id.size();
    }
    enum_value_iteration_parity_ = true;
    enum_value_accessor_parity_ = true;
    for (uoffset_t enum_index = 0; enum_index < schema->enums()->size();
         ++enum_index) {
      const reflection::Enum* enum_def = schema->enums()->Get(enum_index);
      size_t value_index = 0;
      ForAllSchemaEnumValues(
          enum_def, [&](const reflection::EnumVal* enum_value) {
            std::string bounded_name;
            int64_t bounded_value = 0;
            const bool fields_read =
                GetSchemaStringField(enum_value, reflection::EnumVal::VT_NAME,
                                     bounded_name) &&
                GetSchemaScalarField(enum_value, reflection::EnumVal::VT_VALUE,
                                     int64_t{0}, bounded_value);
            enum_value_accessor_parity_ =
                enum_value_accessor_parity_ && fields_read &&
                bounded_name == enum_value->name()->str() &&
                bounded_value == enum_value->value();
            enum_value_iteration_parity_ =
                enum_value_iteration_parity_ &&
                value_index < enum_def->values()->size() &&
                enum_value == enum_def->values()->Get(
                                  static_cast<uoffset_t>(value_index));
            ++value_index;
          });
      enum_value_iteration_parity_ = enum_value_iteration_parity_ &&
                                     value_index == enum_def->values()->size();
    }
    object_index_parity_ = schema->objects()->size() != 0;
    for (uoffset_t i = 0; i < schema->objects()->size(); ++i) {
      object_index_parity_ =
          object_index_parity_ &&
          BaseBfbsGenerator::GetObjectByIndex(static_cast<int32_t>(i)) ==
              schema->objects()->Get(i);
    }
    object_index_parity_ =
        object_index_parity_ &&
        BaseBfbsGenerator::GetObjectByIndex(-1) == nullptr &&
        BaseBfbsGenerator::GetObjectByIndex(
            static_cast<int32_t>(schema->objects()->size())) == nullptr;
    enum_index_parity_ = schema->enums()->size() != 0;
    for (uoffset_t i = 0; i < schema->enums()->size(); ++i) {
      enum_index_parity_ =
          enum_index_parity_ &&
          BaseBfbsGenerator::GetEnumByIndex(static_cast<int32_t>(i)) ==
              schema->enums()->Get(i);
    }
    enum_index_parity_ = enum_index_parity_ &&
                         BaseBfbsGenerator::GetEnumByIndex(-1) == nullptr &&
                         BaseBfbsGenerator::GetEnumByIndex(static_cast<int32_t>(
                             schema->enums()->size())) == nullptr;
    return OK;
  }

  uint64_t SupportedAdvancedFeatures() const FLATBUFFERS_OVERRIDE {
    return (std::numeric_limits<uint64_t>::max)();
  }

  Status GenerateMakeRule(const Parser&, const std::string&, const std::string&,
                          std::string&) FLATBUFFERS_OVERRIDE {
    return NOT_IMPLEMENTED;
  }

  Status GenerateGrpcCode(const Parser&, const std::string&,
                          const std::string&) FLATBUFFERS_OVERRIDE {
    return NOT_IMPLEMENTED;
  }

  Status GenerateRootFile(const Parser&,
                          const std::string&) FLATBUFFERS_OVERRIDE {
    return NOT_IMPLEMENTED;
  }

  bool IsSchemaOnly() const FLATBUFFERS_OVERRIDE { return true; }
  bool SupportsBfbsGeneration() const FLATBUFFERS_OVERRIDE { return true; }
  bool SupportsRootFileGeneration() const FLATBUFFERS_OVERRIDE { return false; }
  IDLOptions::Language Language() const FLATBUFFERS_OVERRIDE {
    return IDLOptions::kLua;
  }
  std::string LanguageName() const FLATBUFFERS_OVERRIDE { return "test"; }

  bool generated() const { return generated_; }
  const reflection::Schema* schema() const { return schema_; }
  bool object_index_parity() const { return object_index_parity_; }
  bool enum_index_parity() const { return enum_index_parity_; }
  bool bounded_iteration_parity() const { return bounded_iteration_parity_; }
  bool field_iteration_parity() const { return field_iteration_parity_; }
  bool enum_value_iteration_parity() const {
    return enum_value_iteration_parity_;
  }
  bool enum_value_accessor_parity() const {
    return enum_value_accessor_parity_;
  }
  bool root_metadata_parity() const { return root_metadata_parity_; }
  bool type_accessor_parity() const { return type_accessor_parity_; }
  bool object_metadata_parity() const { return object_metadata_parity_; }
  bool documentation_iteration_parity() const {
    return documentation_iteration_parity_;
  }
  size_t documentation_count() const { return documentation_count_; }

 private:
  bool generated_;
  const reflection::Schema* schema_;
  bool object_index_parity_;
  bool enum_index_parity_;
  bool bounded_iteration_parity_;
  bool field_iteration_parity_;
  bool enum_value_iteration_parity_;
  bool enum_value_accessor_parity_;
  bool root_metadata_parity_;
  bool object_metadata_parity_;
  bool type_accessor_parity_;
  bool documentation_iteration_parity_;
  size_t documentation_count_;
};

}  // namespace

template <typename T>
bool MakeDuplicateNames(
    const flatbuffers::Vector<flatbuffers::Offset<T>>* entries) {
  if (!entries) return false;
  for (uoffset_t i = 0; i < entries->size(); ++i) {
    const auto first = entries->Get(i)->name();
    for (uoffset_t j = i + 1; j < entries->size(); ++j) {
      const auto second = entries->Get(j)->name();
      if (first->size() == second->size() &&
          std::string(first->c_str(), first->size()) !=
              std::string(second->c_str(), second->size())) {
        std::copy_n(first->c_str(), first->size(),
                    const_cast<char*>(second->c_str()));
        return true;
      }
    }
  }
  return false;
}

bool ParserRejectsMalformedBfbsWithoutDanglingPointers(
    const std::vector<uint8_t>& malformed) {
  Verifier verifier(malformed.data(), malformed.size());
  if (!reflection::VerifySchemaBuffer(verifier)) return false;

  {
    Parser parser;
    if (parser.Deserialize(malformed.data(), malformed.size())) return false;
  }
  {
    Parser parser;
    if (parser.Deserialize(reflection::GetSchema(malformed.data())))
      return false;
  }
  return true;
}

void BfbsDeserializeRejectsDuplicateFieldsWithoutDanglingPointersTest() {
  const uint8_t* schema = MyGame::Example::MonsterBinarySchema::data();
  const size_t schema_size = MyGame::Example::MonsterBinarySchema::size();

  // The schema verifier checks buffer structure, not uniqueness of semantic
  // names. Keep both strings in bounds while making field names collide.
  std::vector<uint8_t> duplicate_fields(schema, schema + schema_size);
  const reflection::Schema* root =
      reflection::GetSchema(duplicate_fields.data());
  bool changed = false;
  for (uoffset_t i = 0; i < root->objects()->size() && !changed; ++i) {
    changed = MakeDuplicateNames(root->objects()->Get(i)->fields());
  }
  TEST_ASSERT(changed);
  TEST_ASSERT(
      ParserRejectsMalformedBfbsWithoutDanglingPointers(duplicate_fields));

  // Duplicate enum-value names use the same owning SymbolTable, through both
  // the extent-aware and legacy reflection-schema deserialization routes.
  std::vector<uint8_t> duplicate_enum_values(schema, schema + schema_size);
  root = reflection::GetSchema(duplicate_enum_values.data());
  changed = false;
  for (uoffset_t i = 0; i < root->enums()->size() && !changed; ++i) {
    changed = MakeDuplicateNames(root->enums()->Get(i)->values());
  }
  TEST_ASSERT(changed);
  TEST_ASSERT(
      ParserRejectsMalformedBfbsWithoutDanglingPointers(duplicate_enum_values));
}

void BfbsDeserializerAcceptsEmptyNestedVTableTest() {
  const uint8_t* schema = MyGame::Example::MonsterBinarySchema::data();
  const size_t schema_size = MyGame::Example::MonsterBinarySchema::size();
  std::vector<uint8_t> empty_type_vtable(schema, schema + schema_size);

  // Generated verification accepts an empty vtable for a nested Type table:
  // all optional Type fields then use their serialized defaults. Preserve
  // that behavior in the bounded route while keeping every read extent-bound.
  const reflection::Schema* root =
      reflection::GetSchema(empty_type_vtable.data());
  const reflection::Type* target_type = nullptr;
  for (uoffset_t i = 0; i < root->objects()->size() && !target_type; ++i) {
    const auto fields = root->objects()->Get(i)->fields();
    if (fields->size()) target_type = fields->Get(0)->type();
  }
  TEST_ASSERT(target_type != nullptr);
  auto* target_bytes =
      const_cast<uint8_t*>(reinterpret_cast<const uint8_t*>(target_type));
  WriteScalar(target_bytes, soffset_t(0));

  Verifier verifier(empty_type_vtable.data(), empty_type_vtable.size());
  TEST_ASSERT(reflection::VerifySchemaBuffer(verifier));

  bounded::BufferView buffer(empty_type_vtable.data(),
                             empty_type_vtable.size());
  bounded::TableView bounded_root, object, field, type;
  bounded::OffsetVectorView<bounded::TableView> objects, fields;
  TEST_ASSERT(buffer.GetRoot(bounded_root));
  TEST_ASSERT(
      bounded_root.GetTableVector(reflection::Schema::VT_OBJECTS, objects));
  TEST_ASSERT(objects.Get(0, object));
  TEST_ASSERT(object.GetTableVector(reflection::Object::VT_FIELDS, fields));
  TEST_ASSERT(fields.Get(0, field));
  TEST_ASSERT(field.GetTable(reflection::Field::VT_TYPE, type));
  uint8_t base_type = 0xff;
  TEST_ASSERT(
      type.GetScalar(reflection::Type::VT_BASE_TYPE, uint8_t(0), base_type));
  TEST_EQ(base_type, uint8_t(0));

  Parser bounded_parser;
  Parser pointer_parser;
  TEST_ASSERT(bounded_parser.Deserialize(empty_type_vtable.data(),
                                         empty_type_vtable.size()));
  TEST_ASSERT(pointer_parser.Deserialize(
      reflection::GetSchema(empty_type_vtable.data())));
  bounded_parser.Serialize();
  pointer_parser.Serialize();
  TEST_EQ(bounded_parser.builder_.GetSize(), pointer_parser.builder_.GetSize());
  TEST_ASSERT(std::equal(bounded_parser.builder_.GetBufferPointer(),
                         bounded_parser.builder_.GetBufferPointer() +
                             bounded_parser.builder_.GetSize(),
                         pointer_parser.builder_.GetBufferPointer()));
}

void BfbsDeserializerRejectsInvalidBaseTypeTest() {
  const uint8_t* schema = MyGame::Example::MonsterBinarySchema::data();
  const size_t schema_size = MyGame::Example::MonsterBinarySchema::size();
  std::vector<uint8_t> malformed(schema, schema + schema_size);
  const auto* root = reflection::GetSchema(malformed.data());
  uint8_t* base_type_address = nullptr;
  for (uoffset_t i = 0; i < root->objects()->size() && !base_type_address;
       ++i) {
    const auto fields = root->objects()->Get(i)->fields();
    for (uoffset_t j = 0; j < fields->size() && !base_type_address; ++j) {
      const auto* type = fields->Get(j)->type();
      base_type_address = const_cast<uint8_t*>(
          reinterpret_cast<const Table*>(type)->GetAddressOf(
              reflection::Type::VT_BASE_TYPE));
    }
  }
  TEST_ASSERT(base_type_address != nullptr);
  *base_type_address = 35;  // Out of the BaseType enumerator range.
  BfbsView bounded_view;
  TEST_ASSERT(
      !BfbsView::Create(malformed.data(), malformed.size(), bounded_view));
  TEST_ASSERT(ParserRejectsMalformedBfbsWithoutDanglingPointers(malformed));
}

void BfbsDeserializerRejectsNegativeObjectSizeTest() {
  const uint8_t* schema = MyGame::Example::MonsterBinarySchema::data();
  const size_t schema_size = MyGame::Example::MonsterBinarySchema::size();
  std::vector<uint8_t> malformed(schema, schema + schema_size);
  const auto* root = reflection::GetSchema(malformed.data());
  uint8_t* bytesize_address = nullptr;
  for (uoffset_t i = 0; i < root->objects()->size() && !bytesize_address; ++i) {
    const auto* object = root->objects()->Get(i);
    if (!object->is_struct()) continue;
    bytesize_address = const_cast<uint8_t*>(
        reinterpret_cast<const Table*>(object)->GetAddressOf(
            reflection::Object::VT_BYTESIZE));
  }
  TEST_ASSERT(bytesize_address != nullptr);
  WriteScalar(bytesize_address, int32_t(-1));
  TEST_ASSERT(ParserRejectsMalformedBfbsWithoutDanglingPointers(malformed));
}

void BfbsGeneratorRejectsDuplicateFieldIdsTest() {
  const uint8_t* schema = MyGame::Example::MonsterBinarySchema::data();
  const size_t schema_size = MyGame::Example::MonsterBinarySchema::size();
  std::vector<uint8_t> malformed_schema;
  std::copy_n(schema, schema_size, std::back_inserter(malformed_schema));
  const reflection::Schema* root =
      reflection::GetSchema(malformed_schema.data());
  const reflection::Field* first = nullptr;
  const reflection::Field* second = nullptr;
  uint8_t* id_address = nullptr;
  for (uoffset_t i = 0; i < root->objects()->size() && !id_address; ++i) {
    const auto* fields = root->objects()->Get(i)->fields();
    for (uoffset_t j = 0; j < fields->size() && !id_address; ++j) {
      const auto* candidate = fields->Get(j);
      uint8_t* candidate_address = const_cast<uint8_t*>(
          reinterpret_cast<const Table*>(candidate)->GetAddressOf(
              reflection::Field::VT_ID));
      if (candidate_address && j != 0) {
        first = fields->Get(0);
        second = candidate;
        id_address = candidate_address;
      }
    }
  }
  TEST_ASSERT(first != nullptr);
  TEST_ASSERT(second != nullptr);
  TEST_ASSERT(id_address != nullptr);
  if (!id_address) return;
  WriteScalar(id_address, first->id());

  Verifier verifier(malformed_schema.data(), malformed_schema.size());
  TEST_ASSERT(reflection::VerifySchemaBuffer(verifier));
  TestBfbsGenerator generator;
  const CodeGenOptions options;
  TEST_ASSERT(
      generator.GenerateCode(malformed_schema.data(),
                             static_cast<int64_t>(malformed_schema.size()),
                             options) == CodeGenerator::FAILED_VERIFICATION);
  TEST_ASSERT(generator.generated());
}

void BfbsGeneratorRejectsInvalidEnumUnderlyingTypeTest() {
  const uint8_t* schema = MyGame::Example::MonsterBinarySchema::data();
  const size_t schema_size = MyGame::Example::MonsterBinarySchema::size();
  std::vector<uint8_t> malformed_schema(schema, schema + schema_size);
  const reflection::Schema* root =
      reflection::GetSchema(malformed_schema.data());
  TEST_ASSERT(root->enums()->size() > 0);
  if (root->enums()->size() == 0) return;
  const reflection::Type* underlying = root->enums()->Get(0)->underlying_type();
  uint8_t* base_type_address =
      const_cast<uint8_t*>(reinterpret_cast<const Table*>(underlying)
                               ->GetAddressOf(reflection::Type::VT_BASE_TYPE));
  TEST_ASSERT(base_type_address != nullptr);
  if (!base_type_address) return;
  WriteScalar(base_type_address, uint8_t{255});

  Verifier verifier(malformed_schema.data(), malformed_schema.size());
  TEST_ASSERT(reflection::VerifySchemaBuffer(verifier));
  TestBfbsGenerator generator;
  const CodeGenOptions options;
  TEST_ASSERT(
      generator.GenerateCode(malformed_schema.data(),
                             static_cast<int64_t>(malformed_schema.size()),
                             options) == CodeGenerator::FAILED_VERIFICATION);
}

void BfbsGeneratorRejectsInvalidLengthTest() {
  TestBfbsGenerator generator;
  const CodeGenOptions options;
  const uint8_t* schema = MyGame::Example::MonsterBinarySchema::data();
  const int64_t schema_size =
      static_cast<int64_t>(MyGame::Example::MonsterBinarySchema::size());

  // A negative extent must be rejected before it can wrap to a huge size_t.
  TEST_ASSERT(generator.GenerateCode(schema, -1, options) ==
              CodeGenerator::FAILED_VERIFICATION);
  TEST_ASSERT(!generator.generated());

  TEST_ASSERT(generator.GenerateCode(nullptr, schema_size, options) ==
              CodeGenerator::FAILED_VERIFICATION);
  TEST_ASSERT(!generator.generated());

  TEST_ASSERT(generator.GenerateCode(schema, 0, options) ==
              CodeGenerator::FAILED_VERIFICATION);
  TEST_ASSERT(!generator.generated());

  bounded::TableView bounded_schema;
  uint64_t bounded_advanced_features = 0;
  TEST_ASSERT(bounded::BufferView(schema, static_cast<size_t>(schema_size))
                  .GetRoot(bounded_schema));
  TEST_ASSERT(bounded_schema.GetScalar(reflection::Schema::VT_ADVANCED_FEATURES,
                                       uint64_t{0}, bounded_advanced_features));

  BfbsView bounded_schema_view;
  TEST_ASSERT(BfbsView::Create(schema, static_cast<size_t>(schema_size),
                               bounded_schema_view));
  const uint8_t foreign_table[sizeof(soffset_t)] = {};
  TEST_ASSERT(!bounded_schema_view.ForAllDocumentationField(
      foreign_table, reflection::Object::VT_DOCUMENTATION,
      [](const std::string&) {}));

  std::string foreign_string = "unchanged";
  int64_t foreign_scalar = 99;
  TEST_ASSERT(!bounded_schema_view.GetStringField(
      foreign_table, reflection::EnumVal::VT_NAME, foreign_string));
  TEST_EQ_STR(foreign_string.c_str(), "unchanged");
  TEST_ASSERT(!bounded_schema_view.GetScalarField(foreign_table,
                                                  reflection::EnumVal::VT_VALUE,
                                                  int64_t{0}, foreign_scalar));
  TEST_EQ(foreign_scalar, 99);

  TEST_ASSERT(generator.GenerateCode(schema, schema_size, options) ==
              CodeGenerator::OK);
  TEST_ASSERT(generator.generated());
  TEST_ASSERT(generator.object_index_parity());
  TEST_ASSERT(generator.enum_index_parity());
  TEST_ASSERT(generator.bounded_iteration_parity());
  TEST_ASSERT(generator.field_iteration_parity());
  TEST_ASSERT(generator.enum_value_iteration_parity());
  TEST_ASSERT(generator.enum_value_accessor_parity());
  TEST_ASSERT(generator.root_metadata_parity());
  TEST_ASSERT(generator.object_metadata_parity());
  TEST_ASSERT(generator.type_accessor_parity());
  TEST_ASSERT(generator.documentation_iteration_parity());
  TEST_ASSERT(generator.documentation_count() > 0);
  TEST_ASSERT(generator.schema() == reflection::GetSchema(schema));
  TEST_EQ(bounded_advanced_features,
          static_cast<uint64_t>(generator.schema()->advanced_features()));

  std::vector<uint8_t> malformed_schema;
  std::copy_n(schema, static_cast<size_t>(schema_size),
              std::back_inserter(malformed_schema));
  WriteScalar(malformed_schema.data(), (std::numeric_limits<uoffset_t>::max)());
  TestBfbsGenerator malformed;
  TEST_ASSERT(
      malformed.GenerateCode(malformed_schema.data(),
                             static_cast<int64_t>(malformed_schema.size()),
                             options) == CodeGenerator::FAILED_VERIFICATION);
  TEST_ASSERT(!malformed.generated());
}

}  // namespace tests
}  // namespace flatbuffers
