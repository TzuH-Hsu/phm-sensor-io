#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
#
# tests/check_shared_library.sh <project version> <work directory>
#
# Builds and installs the library as a shared library and checks:
#   - the SONAME, read from the installed file: <major>.<minor> for a 0.x
#     version, <major> from 1.0 on; both cases are built whatever the project
#     version is;
#   - a program linked with one 0.x release does not start when only another
#     0.x minor version is installed, and starts with another patch release of
#     its own minor version, also with a second minor version side by side.
# One build tree is configured again for each version, so only the link step is
# repeated. The work directory must not exist yet. Run by `make test-install`.
set -euo pipefail

[ $# -eq 2 ] || { echo "usage: $0 <project version> <work directory>" >&2; exit 2; }
version="$1"
work="$2"
cd "$(dirname "$0")/.."
mkdir "$work"
work="$(cd "$work" && pwd)"
prefix="$work/prefix"
prefixes_used=0

fail() { echo "check_shared_library: $*" >&2; exit 1; }

# `make test-install` has just built build/dev. When that build downloaded
# nlohmann/json, its copy is used here, so this check needs no download.
dependencies=()
json_source="$PWD/build/dev/_deps/nlohmann_json-src"
if [ -d "$json_source" ]; then
  dependencies=("-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON=$json_source")
fi

# Leaves $prefix empty; what was installed there is set aside.
new_prefix() {
  if [ -e "$prefix" ]; then
    prefixes_used=$((prefixes_used + 1))
    mv "$prefix" "$work/used-prefix-$prefixes_used"
  fi
}

# install_version <x.y.z>: builds that version and adds it to $prefix.
install_version() {
  cmake -S . -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Debug \
    -DBUILD_SHARED_LIBS=ON -DPHM_SENSOR_IO_BUILD_TESTS=OFF -DCMAKE_INSTALL_LIBDIR=lib \
    -DCMAKE_PROJECT_phm_sensor_io_INCLUDE="$PWD/tests/override_version.cmake" \
    -DPHM_SENSOR_IO_TEST_VERSION="$1" ${dependencies[@]+"${dependencies[@]}"} \
    > "$work/build.log" 2>&1 \
    && cmake --build "$work/build" >> "$work/build.log" 2>&1 \
    && cmake --install "$work/build" --prefix "$prefix" >> "$work/build.log" 2>&1 \
    || { cat "$work/build.log" >&2; fail "building version $1 failed"; }
}

# check_soname <x.y.z> <expected version in the SONAME>
check_soname() {
  local file expected actual
  new_prefix
  install_version "$1"
  if [ "$(uname -s)" = Darwin ]; then
    file="$prefix/lib/libphm_sensor_io.$1.dylib"
    expected="libphm_sensor_io.$2.dylib"
    actual="$(otool -D "$file" | tail -n 1)"
    actual="${actual##*/}"
  else
    file="$prefix/lib/libphm_sensor_io.so.$1"
    expected="libphm_sensor_io.so.$2"
    actual="$(readelf -d "$file" | sed -n 's/.*(SONAME).*\[\(.*\)\].*/\1/p')"
  fi
  [ "$actual" = "$expected" ] || fail "version $1 has the SONAME '$actual', expected '$expected'"
  echo "check_shared_library: version $1 has the SONAME $actual"
}

IFS=. read -r major minor _ <<< "$version"
if [ "$major" -eq 0 ]; then
  check_soname "$version" "$major.$minor"
  check_soname 1.2.3 1
else
  check_soname "$version" "$major"
  check_soname 0.4.1 0.4
fi

# The program finds the library through the run path its build recorded, which
# is $prefix/lib. The loader would then also search the system's directories, so
# the versions are ones no release has: a copy installed on this machine cannot
# take part. They stay below 256, the most a Mach-O file can hold for the minor
# version.
consumer="$work/consumer/consumer"
new_prefix
install_version 0.201.0
cmake -S tests/consumer -B "$work/consumer" -G Ninja -DCMAKE_PREFIX_PATH="$prefix" \
  -DPHM_SENSOR_IO_CONSUMER_PREFIX_PATH_ONLY=ON -DPHM_SENSOR_IO_CONSUMER_VERSION=0.201
cmake --build "$work/consumer"
"$consumer" || fail "the program does not start with the version it was linked with"

new_prefix
install_version 0.202.0
if "$consumer" > "$work/other-minor.log" 2>&1; then
  fail "a program linked with 0.201.0 starts with only 0.202.0 installed"
fi
# The loader names the library it did not find.
grep -E 'libphm_sensor_io\.(so\.0\.201|0\.201\.dylib)' "$work/other-minor.log" \
  || { cat "$work/other-minor.log" >&2; fail "the program failed for another reason"; }

install_version 0.201.1
"$consumer" || fail "a program linked with 0.201.0 does not start with 0.201.1 and 0.202.0 installed"
echo "check_shared_library: the loader accepts only the minor version the program was linked with"
