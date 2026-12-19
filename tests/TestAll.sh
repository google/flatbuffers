#!/usr/bin/env bash
set -euo pipefail

TESTS_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
cd "$TESTS_DIR"

echo "************************ Java:"
bash JavaTest.sh

echo "************************ Kotlin:"
bash KotlinTest.sh

echo "************************ Go:"
bash GoTest.sh

echo "************************ Python:"
bash PythonTest.sh

echo "************************ TypeScript:"
python3 ts/TypeScriptTest.py

echo "************************ C++:"
cd ..
./flattests
cd "$TESTS_DIR"

echo "************************ C#:"
bash FlatBuffers.Test/NetTest.sh

echo "************************ PHP:"
php phpTest.php
bash phpUnionVectorTest.sh

echo "************************ Dart:"
bash DartTest.sh

echo "************************ Rust:"
bash RustTest.sh

echo "************************ Lobster:"
# TODO: test if available.
# lobster lobstertest.lobster

echo "************************ C:"
echo "(in a different repo)"

echo "************************ Swift:"
bash FlatBuffers.Test.Swift/SwiftTest.sh
