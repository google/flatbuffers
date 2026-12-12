#ifndef FLATBUFFERS_TESTS_BFBS_GENERATOR_TEST_H_
#define FLATBUFFERS_TESTS_BFBS_GENERATOR_TEST_H_

namespace flatbuffers {
namespace tests {

void BfbsGeneratorRejectsInvalidLengthTest();
void BfbsGeneratorRejectsInvalidEnumUnderlyingTypeTest();
void BfbsGeneratorRejectsDuplicateFieldIdsTest();
void BfbsDeserializerAcceptsEmptyNestedVTableTest();
void BfbsDeserializerRejectsInvalidBaseTypeTest();
void BfbsDeserializerRejectsNegativeObjectSizeTest();
void BfbsDeserializeRejectsDuplicateFieldsWithoutDanglingPointersTest();

}  // namespace tests
}  // namespace flatbuffers

#endif  // FLATBUFFERS_TESTS_BFBS_GENERATOR_TEST_H_
