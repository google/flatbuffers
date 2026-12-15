# FlatBuffers Code Review Guide

FlatBuffers is a cross-platform, zero-copy serialization library used across
security- and performance-sensitive systems. Focus reviews on memory safety,
wire-format compatibility, and meaningful tests; ignore formatting nits already
handled by repository formatters.

## Priorities

*   **Memory safety and untrusted input verification:** Treat serialized
    FlatBuffers, FlexBuffers, and binary schemas (`.bfbs`) as untrusted input.
    Flag integer overflows/underflows in offset or size arithmetic, missing
    bounds or alignment checks, unchecked type discriminators (including wide
    unions), unvalidated nested buffers, cyclic/aliasing DoS paths, and
    undefined behavior in C++, Rust (`unsafe`), Swift, Go, Java, TypeScript, and
    Python runtimes.

*   **Wire-format and API compatibility:** FlatBuffers guarantees forward and
    backward compatibility across schema versions and languages. Flag any change
    that alters binary layout, vtable offsets, default scalar handling,
    alignment, or rejects valid historical buffers without an explicit design
    discussion.

*   **Code generator and cross-language consistency:** Changes in `src/`
    (`flatc`, parser, reflection, text/JSON generators) should stay consistent
    across affected languages and include regenerated test/golden outputs via
    `scripts/generate_code.py` and `goldens/generate_goldens.py` when generated
    code changes.

*   **Regression tests:** Bug fixes and behavioral changes must include focused
    tests covering edge cases and malformed inputs—not only happy-path cases.
    Flag fixes that lack a test proving the defect would fail before the change.

*   **Zero-copy performance:** Avoid unnecessary heap allocations, extra buffer
    copies, or quadratic loops on hot serialization/deserialization and verifier
    paths.

## What Not to Flag

*   Do not comment on pure formatting, whitespace, or generated files
    (`*_generated.*`, `goldens/**`).

*   Flag any `Co-authored-by:` trailer attributing authorship to an AI tool or
    model, per `AGENTS.md` and project CLA requirements.
