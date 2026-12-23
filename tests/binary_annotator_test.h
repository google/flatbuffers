#ifndef FLATBUFFERS_TESTS_BINARY_ANNOTATOR_TEST_H_
#define FLATBUFFERS_TESTS_BINARY_ANNOTATOR_TEST_H_

namespace flatbuffers {
namespace tests {

void BinaryAnnotatorHandlesMissingUnionTypeTest();
void BinaryAnnotatorRejectsInvalidTypeIndexTest();
void BinaryAnnotatorRejectsMismatchedUnionEnumIndexTest();

}  // namespace tests
}  // namespace flatbuffers

#endif  // FLATBUFFERS_TESTS_BINARY_ANNOTATOR_TEST_H_
