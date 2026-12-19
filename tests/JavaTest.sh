#!/bin/sh
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec mvn -B -f "$script_dir/../java/pom.xml" test
