#!/usr/bin/bash

# Steps to do a release:
#
# 1. Make sure the repo builds and ./flattests passes first, so that any
#    version changes are localized.
# 2. Run this script which should update all the version strings in the
#    appropriate places.
# 3. `make clean`
# 4. `make -j flatc`
# 5. Make sure the version is part of flatc: `./flatc --version`
# 6. `scripts/generate_code.py`
# 7. `goldens/generate_goldens.py`
# 8. `make -j`
# 9. Make sure the tests pass: `./flattests`
# 10. Do a search for the old version string in the code base. It should only
#     appear in the changelog.
# 11. Update the CHANGELOG.md
# 12. Make the git commit with the message: "FlatBuffers Version X.X.X"
# 13. Tag the commit with `git tag -a -m "FlatBuffers Version X.X.X" vX.X.X`
# 14. Push the tag `git push origin vX.X.X`
# 15. Make a release from the tag at https://github.com/google/flatbuffers/tags

# Requires the xmlstarlet command.
#   Install via: apt install xmlstarlet
if ! command -v xmlstarlet 2>&1 >/dev/null
then
    echo "xmlstarlet could not be found"
    exit 1
fi

# Read the date as in the Pacific TZ, with no leading padding
read year month day <<<$(TZ="US/Pacific" date +'%-y %-m %-d')

version="$year.$month.$day"
version_underscore="$year\_$month\_$day"

echo "Setting Flatbuffers Version to: $version"

echo "Updating include/flatbuffers/base.h..."
sed -i \
  -e "s/\(#define FLATBUFFERS_VERSION_MAJOR \).*/\1$year/" \
  -e "s/\(#define FLATBUFFERS_VERSION_MINOR \).*/\1$month/" \
  -e "s/\(#define FLATBUFFERS_VERSION_REVISION \).*/\1$day/" \
  include/flatbuffers/base.h

echo "Updating CMake\Version.cmake..."
sed -i \
  -e "s/\(set(VERSION_MAJOR \).*/\1$year)/" \
  -e "s/\(set(VERSION_MINOR \).*/\1$month)/" \
  -e "s/\(set(VERSION_PATCH \).*/\1$day)/" \
  CMake/Version.cmake

echo "Updating generated C++ version assertions..."
git grep -lz 'FLATBUFFERS_VERSION_MAJOR ==' -- ':!scripts/release.sh' ':!src/idl_gen_cpp.cpp' | xargs -0 \
  sed -i \
    -e "s/\(FLATBUFFERS_VERSION_MAJOR == \)[0-9]*\(.*\)/\1$year\2/" \
    -e "s/\(FLATBUFFERS_VERSION_MINOR == \)[0-9]*\(.*\)/\1$month\2/" \
    -e "s/\(FLATBUFFERS_VERSION_REVISION == \)[0-9]*\(.*\)/\1$day\2/"

echo "Updating java/pom.xml..."
xmlstarlet edit --inplace -N s=http://maven.apache.org/POM/4.0.0 \
  --update '//s:project/s:version' --value $version \
  java/pom.xml

echo "Updating package.json..."
sed -i \
  -e "s/\(\"version\": \).*/\1\"$version\",/" \
  package.json

echo "Updating library.json..."
sed -i \
  -e "s/\(\"version\": \).*/\1\"$version\",/" \
  library.json

echo "Updating net/FlatBuffers/Google.FlatBuffers.csproj..."
sed -i \
  -e "s/\(<PackageVersion>\).*\(<\/PackageVersion>\)/\1$version\2/" \
  net/FlatBuffers/Google.FlatBuffers.csproj

echo "Updating dart/pubspec.yaml..."
sed -i \
  -e "s/\(version: \).*/\1$version/" \
  dart/pubspec.yaml

echo "Updating python/flatbuffers/_version.py..."
sed -i \
  -e "s/\(__version__ = \).*/\1\"$version\"/" \
  python/flatbuffers/_version.py

echo "Updating python/setup.py..."
sed -i \
  -e "s/\(version='\).*/\1$version',/" \
  python/setup.py

echo "Updating rust/flatbuffers/Cargo.toml..."
sed -i \
  "s/^version = \".*\"$/version = \"$version\"/g" \
  rust/flatbuffers/Cargo.toml

echo "Updating rust/flexbuffers/Cargo.toml..."
sed -i \
  "s/^version = \".*\"$/version = \"$version\"/g" \
  rust/flexbuffers/Cargo.toml

echo "Updating FlatBuffers.podspec..."
sed -i \
  -e "s/\(s.version\s*= \).*/\1'$version'/" \
  FlatBuffers.podspec

echo "Updating FlatBuffersVersion_X_X_X() version check...."
git grep -lz 'FlatBuffersVersion_' -- ':!scripts/release.sh' | xargs -0 \
  sed -i \
    -e "s/\(FlatBuffersVersion_\).*()/\1$version_underscore()/g"

echo "Updating FLATBUFFERS_X_X_X() version check...."
git grep -lz 'FLATBUFFERS_[0-9]\{2\}_' -- ':!scripts/release.sh' | xargs -0 \
  sed -i \
    -e "s/\(FLATBUFFERS_\)[0-9]\{2\}.*()/\1$version_underscore()/g"

echo "Updating MODULE.bazel..."
sed -i \
  "3s/version = \".*\"/version = \"$version\"/" \
  MODULE.bazel
