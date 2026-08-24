#!/usr/bin/env bash
#
# Exercises the flatbuffers CMake package's static/shared packaging story:
# a single canonical flatbuffers::flatbuffers target whose type is resolved
# at find_package() time via COMPONENTS, OPTIONAL_COMPONENTS,
# FlatBuffers_SHARED_LIBS, BUILD_SHARED_LIBS, and (failing all of those)
# whichever variant is actually installed. See flatbuffers-config.cmake.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CONSUMER_DIR="${ROOT}/tests/CMakeConsumerTest"
WORK="$(mktemp -d)"
trap 'rm -rf "${WORK}"' EXIT

NPROC="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)"
CONSUMER_SEQ=0

fail() {
  echo "FAIL: $1" >&2
  echo "--- log: ${2:-} ---" >&2
  [ -n "${2:-}" ] && cat "$2" >&2
  exit 1
}

# build_and_install NAME INSTALL_PREFIX TARGET [extra cmake args...]
# Pass an empty TARGET ("") to skip the build step (e.g. header/config-only).
build_and_install() {
  local name="$1" install_prefix="$2" target="$3"
  shift 3
  local build_dir="${WORK}/${name}-build"
  cmake -S "${ROOT}" -B "${build_dir}" \
    -DCMAKE_INSTALL_PREFIX="${install_prefix}" \
    -DFLATBUFFERS_BUILD_TESTS=OFF \
    -DFLATBUFFERS_BUILD_FLATHASH=OFF \
    "$@" \
    > "${build_dir}.configure.log" 2>&1 \
    || fail "configure failed for ${name}" "${build_dir}.configure.log"
  if [ -n "${target}" ]; then
    cmake --build "${build_dir}" --target "${target}" -j"${NPROC}" \
      > "${build_dir}.build.log" 2>&1 \
      || fail "build failed for ${name}" "${build_dir}.build.log"
  fi
  cmake --install "${build_dir}" > "${build_dir}.install.log" 2>&1 \
    || fail "install failed for ${name}" "${build_dir}.install.log"
}

# configure_consumer PREFIX [extra cmake args...]
# Leaves the consumer build directory in $CONSUMER_BUILD_DIR on success.
configure_consumer() {
  local prefix="$1"
  shift
  CONSUMER_SEQ=$((CONSUMER_SEQ + 1))
  CONSUMER_BUILD_DIR="${WORK}/consumer-${CONSUMER_SEQ}"
  cmake -S "${CONSUMER_DIR}" -B "${CONSUMER_BUILD_DIR}" \
    -DCMAKE_PREFIX_PATH="${prefix}" \
    "$@" \
    > "${CONSUMER_BUILD_DIR}.log" 2>&1
}

# package_name_from_args [cmake args...]
# Returns the package name passed via FLATBUFFERS_CONSUMER_TEST_PACKAGE_NAME,
# or FlatBuffers by default.
package_name_from_args() {
  local pkg="FlatBuffers" arg
  for arg in "$@"; do
    case "${arg}" in
      -DFLATBUFFERS_CONSUMER_TEST_PACKAGE_NAME=*)
        pkg="${arg#-DFLATBUFFERS_CONSUMER_TEST_PACKAGE_NAME=}"
        ;;
    esac
  done
  printf '%s\n' "${pkg}"
}

# expect_type PREFIX WANT_TYPE [extra cmake args...]
# Configures and builds the consumer; asserts flatbuffers::flatbuffers
# resolved to WANT_TYPE (STATIC_LIBRARY or SHARED_LIBRARY), component _FOUND
# variables and legacy alias presence match, and the resulting binaries run.
expect_type() {
  local prefix="$1" want_type="$2"
  shift 2
  local pkg
  pkg="$(package_name_from_args "$@")"
  echo "-- expect ${want_type}: prefix=${prefix} $* --"
  if ! configure_consumer "${prefix}" "$@"; then
    fail "expected successful configure" "${CONSUMER_BUILD_DIR}.log"
  fi
  if ! grep -q "flatbuffers::flatbuffers TYPE = ${want_type}$" "${CONSUMER_BUILD_DIR}.log"; then
    fail "expected flatbuffers::flatbuffers TYPE = ${want_type}" "${CONSUMER_BUILD_DIR}.log"
  fi
  if ! cmake --build "${CONSUMER_BUILD_DIR}" >> "${CONSUMER_BUILD_DIR}.log" 2>&1; then
    fail "expected successful build" "${CONSUMER_BUILD_DIR}.log"
  fi
  "${CONSUMER_BUILD_DIR}/consumer_canonical" \
    || fail "consumer_canonical did not run" "${CONSUMER_BUILD_DIR}.log"

  if [ "${want_type}" = "SHARED_LIBRARY" ]; then
    grep -q "${pkg}_shared_FOUND = TRUE$" "${CONSUMER_BUILD_DIR}.log" \
      || fail "expected ${pkg}_shared_FOUND = TRUE" "${CONSUMER_BUILD_DIR}.log"
    grep -q "${pkg}_static_FOUND = FALSE$" "${CONSUMER_BUILD_DIR}.log" \
      || fail "expected ${pkg}_static_FOUND = FALSE" "${CONSUMER_BUILD_DIR}.log"
    [ -x "${CONSUMER_BUILD_DIR}/consumer_legacy_shared" ] \
      || fail "expected consumer_legacy_shared to be built for SHARED_LIBRARY" "${CONSUMER_BUILD_DIR}.log"
    "${CONSUMER_BUILD_DIR}/consumer_legacy_shared" \
      || fail "consumer_legacy_shared did not run" "${CONSUMER_BUILD_DIR}.log"
  else
    grep -q "${pkg}_static_FOUND = TRUE$" "${CONSUMER_BUILD_DIR}.log" \
      || fail "expected ${pkg}_static_FOUND = TRUE" "${CONSUMER_BUILD_DIR}.log"
    grep -q "${pkg}_shared_FOUND = FALSE$" "${CONSUMER_BUILD_DIR}.log" \
      || fail "expected ${pkg}_shared_FOUND = FALSE" "${CONSUMER_BUILD_DIR}.log"
    [ ! -e "${CONSUMER_BUILD_DIR}/consumer_legacy_shared" ] \
      || fail "unexpected consumer_legacy_shared for STATIC_LIBRARY" "${CONSUMER_BUILD_DIR}.log"
  fi
}

# expect_flatc_only PREFIX [extra cmake args...]
# Asserts find_package succeeds for a flatc-only install without library targets.
expect_flatc_only() {
  local prefix="$1"
  shift
  local pkg
  pkg="$(package_name_from_args "$@")"
  echo "-- expect flatc-only: prefix=${prefix} $* --"
  if ! configure_consumer "${prefix}" -DFLATBUFFERS_CONSUMER_TEST_FLATC_ONLY=ON "$@"; then
    fail "expected successful configure for flatc-only install" "${CONSUMER_BUILD_DIR}.log"
  fi
  grep -q "flatc-only package verified$" "${CONSUMER_BUILD_DIR}.log" \
    || fail "expected flatc-only verification message" "${CONSUMER_BUILD_DIR}.log"
  grep -q "${pkg}_static_FOUND = FALSE$" "${CONSUMER_BUILD_DIR}.log" \
    || fail "expected ${pkg}_static_FOUND = FALSE" "${CONSUMER_BUILD_DIR}.log"
  grep -q "${pkg}_shared_FOUND = FALSE$" "${CONSUMER_BUILD_DIR}.log" \
    || fail "expected ${pkg}_shared_FOUND = FALSE" "${CONSUMER_BUILD_DIR}.log"
}

# expect_not_found PREFIX [extra cmake args...]
# Asserts find_package(FlatBuffers) fails (not just any configure error).
expect_not_found() {
  local prefix="$1"
  shift
  echo "-- expect NOT_FOUND: prefix=${prefix} $* --"
  if configure_consumer "${prefix}" "$@"; then
    fail "expected configure to fail, but it succeeded" "${CONSUMER_BUILD_DIR}.log"
  fi
  if ! grep -q "considered to be NOT FOUND" "${CONSUMER_BUILD_DIR}.log"; then
    fail "expected a FlatBuffers NOT_FOUND message" "${CONSUMER_BUILD_DIR}.log"
  fi
}

echo "=== Building static-only package ==="
STATIC_INSTALL="${WORK}/static-install"
build_and_install static "${STATIC_INSTALL}" flatbuffers \
  -DFLATBUFFERS_BUILD_FLATC=OFF

echo "=== Building shared-only package (-DBUILD_SHARED_LIBS=ON) ==="
SHARED_INSTALL="${WORK}/shared-install"
build_and_install shared "${SHARED_INSTALL}" flatbuffers \
  -DFLATBUFFERS_BUILD_FLATC=OFF -DBUILD_SHARED_LIBS=ON

echo "=== Installing dual static+shared package into one prefix ==="
DUAL_INSTALL="${WORK}/dual-install"
cmake --install "${WORK}/static-build" --prefix "${DUAL_INSTALL}" \
  > "${WORK}/dual-static.install.log" 2>&1 \
  || fail "dual static install failed" "${WORK}/dual-static.install.log"
cmake --install "${WORK}/shared-build" --prefix "${DUAL_INSTALL}" \
  > "${WORK}/dual-shared.install.log" 2>&1 \
  || fail "dual shared install failed" "${WORK}/dual-shared.install.log"

echo "=== Building packages via FlatBuffers_SHARED_LIBS override ==="
OVERRIDE_SHARED_INSTALL="${WORK}/override-shared-install"
build_and_install override-shared "${OVERRIDE_SHARED_INSTALL}" flatbuffers \
  -DFLATBUFFERS_BUILD_FLATC=OFF -DBUILD_SHARED_LIBS=OFF -DFlatBuffers_SHARED_LIBS=ON

OVERRIDE_STATIC_INSTALL="${WORK}/override-static-install"
build_and_install override-static "${OVERRIDE_STATIC_INSTALL}" flatbuffers \
  -DFLATBUFFERS_BUILD_FLATC=OFF -DBUILD_SHARED_LIBS=ON -DFlatBuffers_SHARED_LIBS=OFF

echo "=== Building shared-only package via deprecated Fedora-style flags ==="
# Matches Fedora's flatbuffers.spec exactly: -DFLATBUFFERS_BUILD_SHAREDLIB=ON
# -DFLATBUFFERS_BUILD_FLATLIB=OFF. The deprecation shim must still produce a
# working flatbuffers::flatbuffers (shared) with no spec changes required.
LEGACY_SHARED_INSTALL="${WORK}/legacy-shared-install"
build_and_install legacy-shared "${LEGACY_SHARED_INSTALL}" flatbuffers \
  -DFLATBUFFERS_BUILD_FLATC=OFF \
  -DFLATBUFFERS_BUILD_SHAREDLIB=ON -DFLATBUFFERS_BUILD_FLATLIB=OFF
grep -q "FLATBUFFERS_BUILD_SHAREDLIB=ON with FLATBUFFERS_BUILD_FLATLIB=OFF" \
  "${WORK}/legacy-shared-build.configure.log" \
  || fail "expected Fedora-style deprecation message" "${WORK}/legacy-shared-build.configure.log"

echo "=== Building shared-only package via deprecated dual-flag default ==="
LEGACY_DUAL_INSTALL="${WORK}/legacy-dual-install"
build_and_install legacy-dual "${LEGACY_DUAL_INSTALL}" flatbuffers \
  -DFLATBUFFERS_BUILD_FLATC=OFF \
  -DFLATBUFFERS_BUILD_SHAREDLIB=ON
grep -q "FLATBUFFERS_BUILD_SHAREDLIB=ON with FLATBUFFERS_BUILD_FLATLIB=ON" \
  "${WORK}/legacy-dual-build.configure.log" \
  || fail "expected dual-flag deprecation message" "${WORK}/legacy-dual-build.configure.log"

echo "=== Building flatc-only package ==="
FLATC_INSTALL="${WORK}/flatc-install"
build_and_install flatc-only "${FLATC_INSTALL}" flatc \
  -DFLATBUFFERS_BUILD_FLATLIB=OFF -DFLATBUFFERS_BUILD_FLATC=ON

echo "=== Installing empty (no targets) package ==="
EMPTY_INSTALL="${WORK}/empty-install"
build_and_install empty "${EMPTY_INSTALL}" "" \
  -DFLATBUFFERS_BUILD_FLATLIB=OFF -DFLATBUFFERS_BUILD_FLATC=OFF

# --- Precedence chain: static-only install ---
expect_type "${STATIC_INSTALL}" STATIC_LIBRARY
expect_type "${STATIC_INSTALL}" STATIC_LIBRARY -DFLATBUFFERS_CONSUMER_TEST_PACKAGE_NAME=flatbuffers
expect_type "${STATIC_INSTALL}" STATIC_LIBRARY -DFlatBuffers_SHARED_LIBS=OFF
expect_type "${STATIC_INSTALL}" STATIC_LIBRARY -DFLATBUFFERS_CONSUMER_TEST_COMPONENTS=static
expect_type "${STATIC_INSTALL}" STATIC_LIBRARY -DFLATBUFFERS_CONSUMER_TEST_OPTIONAL_COMPONENTS=shared
expect_type "${STATIC_INSTALL}" STATIC_LIBRARY -DFLATBUFFERS_CONSUMER_TEST_OPTIONAL_COMPONENTS=bogus
grep -q "FlatBuffers_bogus_FOUND = FALSE$" "${CONSUMER_BUILD_DIR}.log" \
  || fail "expected FlatBuffers_bogus_FOUND = FALSE" "${CONSUMER_BUILD_DIR}.log"
expect_type "${STATIC_INSTALL}" STATIC_LIBRARY -DBUILD_SHARED_LIBS=ON  # falls back: no shared installed
expect_not_found "${STATIC_INSTALL}" -DFlatBuffers_SHARED_LIBS=ON
expect_not_found "${STATIC_INSTALL}" -DFLATBUFFERS_CONSUMER_TEST_COMPONENTS=shared
expect_not_found "${STATIC_INSTALL}" -DFLATBUFFERS_CONSUMER_TEST_COMPONENTS="static;shared"
expect_not_found "${STATIC_INSTALL}" -DFLATBUFFERS_CONSUMER_TEST_COMPONENTS=bogus

# --- Precedence chain: shared-only install ---
expect_type "${SHARED_INSTALL}" SHARED_LIBRARY
expect_type "${SHARED_INSTALL}" SHARED_LIBRARY -DFLATBUFFERS_CONSUMER_TEST_PACKAGE_NAME=flatbuffers
expect_type "${SHARED_INSTALL}" SHARED_LIBRARY -DFlatBuffers_SHARED_LIBS=ON
expect_type "${SHARED_INSTALL}" SHARED_LIBRARY -DFLATBUFFERS_CONSUMER_TEST_COMPONENTS=shared
expect_type "${SHARED_INSTALL}" SHARED_LIBRARY -DFLATBUFFERS_CONSUMER_TEST_OPTIONAL_COMPONENTS=static
expect_type "${SHARED_INSTALL}" SHARED_LIBRARY -DBUILD_SHARED_LIBS=OFF  # falls back: no static installed
expect_not_found "${SHARED_INSTALL}" -DFlatBuffers_SHARED_LIBS=OFF
expect_not_found "${SHARED_INSTALL}" -DFLATBUFFERS_CONSUMER_TEST_COMPONENTS=static

# --- Precedence chain: dual static+shared install ---
expect_type "${DUAL_INSTALL}" STATIC_LIBRARY
expect_type "${DUAL_INSTALL}" SHARED_LIBRARY -DBUILD_SHARED_LIBS=ON
expect_type "${DUAL_INSTALL}" STATIC_LIBRARY -DBUILD_SHARED_LIBS=OFF
expect_type "${DUAL_INSTALL}" SHARED_LIBRARY -DFlatBuffers_SHARED_LIBS=ON -DBUILD_SHARED_LIBS=OFF
expect_type "${DUAL_INSTALL}" STATIC_LIBRARY -DFlatBuffers_SHARED_LIBS=OFF -DBUILD_SHARED_LIBS=ON
expect_type "${DUAL_INSTALL}" STATIC_LIBRARY \
  -DFLATBUFFERS_CONSUMER_TEST_COMPONENTS=static -DFlatBuffers_SHARED_LIBS=ON -DBUILD_SHARED_LIBS=ON
expect_type "${DUAL_INSTALL}" SHARED_LIBRARY \
  -DFLATBUFFERS_CONSUMER_TEST_COMPONENTS=shared -DFlatBuffers_SHARED_LIBS=OFF -DBUILD_SHARED_LIBS=OFF
expect_type "${DUAL_INSTALL}" SHARED_LIBRARY \
  -DFLATBUFFERS_CONSUMER_TEST_OPTIONAL_COMPONENTS=shared -DBUILD_SHARED_LIBS=OFF
expect_type "${DUAL_INSTALL}" STATIC_LIBRARY \
  -DFLATBUFFERS_CONSUMER_TEST_OPTIONAL_COMPONENTS=static -DBUILD_SHARED_LIBS=ON

# --- Repeated find_package calls in the same scope ---
expect_not_found "${DUAL_INSTALL}" \
  -DFLATBUFFERS_CONSUMER_TEST_COMPONENTS=static \
  -DFLATBUFFERS_CONSUMER_TEST_SECOND_FIND=ON \
  -DFLATBUFFERS_CONSUMER_TEST_SECOND_COMPONENTS=shared
expect_not_found "${DUAL_INSTALL}" \
  -DFLATBUFFERS_CONSUMER_TEST_COMPONENTS=shared \
  -DFLATBUFFERS_CONSUMER_TEST_SECOND_FIND=ON \
  -DFLATBUFFERS_CONSUMER_TEST_SECOND_COMPONENTS=static
expect_type "${DUAL_INSTALL}" SHARED_LIBRARY \
  -DFLATBUFFERS_CONSUMER_TEST_COMPONENTS=shared \
  -DFLATBUFFERS_CONSUMER_TEST_SECOND_FIND=ON \
  -DBUILD_SHARED_LIBS=OFF
expect_type "${DUAL_INSTALL}" STATIC_LIBRARY \
  -DFLATBUFFERS_CONSUMER_TEST_COMPONENTS=static \
  -DFLATBUFFERS_CONSUMER_TEST_SECOND_FIND=ON \
  -DFLATBUFFERS_CONSUMER_TEST_SECOND_OPTIONAL_COMPONENTS=shared

# --- Build-time FlatBuffers_SHARED_LIBS override ---
expect_type "${OVERRIDE_SHARED_INSTALL}" SHARED_LIBRARY
expect_type "${OVERRIDE_STATIC_INSTALL}" STATIC_LIBRARY

# --- Deprecation shims produce working shared installs ---
expect_type "${LEGACY_SHARED_INSTALL}" SHARED_LIBRARY
expect_type "${LEGACY_DUAL_INSTALL}" SHARED_LIBRARY

# --- flatc-only install ---
expect_flatc_only "${FLATC_INSTALL}"
expect_flatc_only "${FLATC_INSTALL}" -DFLATBUFFERS_CONSUMER_TEST_OPTIONAL_COMPONENTS=shared
expect_not_found "${FLATC_INSTALL}" -DFLATBUFFERS_CONSUMER_TEST_COMPONENTS=static
expect_not_found "${FLATC_INSTALL}" -DFLATBUFFERS_CONSUMER_TEST_COMPONENTS=shared
expect_not_found "${FLATC_INSTALL}" -DFlatBuffers_SHARED_LIBS=ON
expect_not_found "${FLATC_INSTALL}" -DFlatBuffers_SHARED_LIBS=OFF

# --- Empty install (no library or compiler targets) ---
expect_not_found "${EMPTY_INSTALL}"

echo "=== All CMake packaging scenarios passed ==="
