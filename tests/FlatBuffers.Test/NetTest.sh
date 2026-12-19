#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TESTS_DIR="$(cd -- "$SCRIPT_DIR/.." && pwd)"
PROJECT_FILE="$TESTS_DIR/FlatBuffers.Test/FlatBuffers.Test.csproj"
DOTNET_BIN="${DOTNET:-dotnet}"

if ! command -v "$DOTNET_BIN" >/dev/null 2>&1; then
  TEMP_DOTNET_DIR="$SCRIPT_DIR/.dotnet_tmp"
  if [[ ! -x "$TEMP_DOTNET_DIR/dotnet" ]]; then
    INSTALL_SCRIPT="$SCRIPT_DIR/dotnet-install.sh"
    curl -fsSL https://dot.net/v1/dotnet-install.sh -o "$INSTALL_SCRIPT"
    bash "$INSTALL_SCRIPT" --channel 10.0 --install-dir "$TEMP_DOTNET_DIR"
  fi
  DOTNET_BIN="$TEMP_DOTNET_DIR/dotnet"
fi

# Allow the installed runtime to execute the older target frameworks when
# their matching runtime is unavailable, as in minimal Linux test containers.
export DOTNET_ROLL_FORWARD="${DOTNET_ROLL_FORWARD:-Major}"
cd "$TESTS_DIR"

for framework in net6.0 net8.0; do
  echo "Running C# tests for $framework (default buffer)."
  "$DOTNET_BIN" run --project "$PROJECT_FILE" --configuration Release --framework "$framework"

  echo "Running C# tests for $framework (unsafe byte buffer)."
  "$DOTNET_BIN" run --project "$PROJECT_FILE" --configuration Release \
    --framework "$framework" -p:UNSAFE_BYTEBUFFER=true

  echo "Running C# tests for $framework (Span)."
  "$DOTNET_BIN" run --project "$PROJECT_FILE" --configuration Release \
    --framework "$framework" -p:UNSAFE_BYTEBUFFER=true -p:ENABLE_SPAN_T=true
done
