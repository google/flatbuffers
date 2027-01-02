# Agent Instructions for FlatBuffers

FlatBuffers is a cross-platform, zero-copy serialization library used across
performance- and security-sensitive systems in many languages. Maintainer review
bandwidth is scarce; changes that do not meet the quality, compatibility, and
verification bar below will be sent back or closed without a line-by-line
review.

See [CONTRIBUTING.md](CONTRIBUTING.md) for the full contribution process and
[SECURITY.md](SECURITY.md) for vulnerability disclosure.

## Quality Bar

*   **Correctness and memory safety first:** Every change must be obviously
    correct to a reviewer. Carefully analyze integer overflows, alignment,
    bounds checks, untrusted buffer verification, lifetimes, undefined behavior,
    and malformed inputs (truncated buffers, cyclic offsets, wide unions, deeply
    nested tables, and empty vectors/strings).

*   **Simplicity and code health:** Prefer the simplest design that solves the
    root cause and matches surrounding idioms for that language runtime. Avoid
    unnecessary abstractions, speculative flags, or unrelated refactors.

*   **Small, focused pull requests:** Keep each PR to one logical change. Split
    refactoring from behavioral changes. Explain *what* changed and *why* in the
    PR description.

*   **Meaningful regression tests:** Behavior changes and bug fixes must include
    tests that fail without the fix and pass with it, covering edge cases and
    malformed/error paths—not only the happy path.

## Wire-Format and API Compatibility

*   **Never silently break wire compatibility:** FlatBuffers promises forward
    and backward compatibility across languages and schema versions. Do not
    alter binary layout, vtable encoding, default-value rules, or verifier
    acceptance of valid historical buffers without prior maintainer agreement in
    an issue.

*   **Cross-language consistency:** Changes to `flatc`, binary schemas (`.bfbs`),
    reflection, or FlexBuffers must preserve compatibility across supported
    languages. Do not add new public APIs or CLI flags "for convenience" without
    discussing them first in an issue.

## Bug Reports and Bug-Fix Pull Requests

FlatBuffers spans more than a dozen language runtimes and generators, so review
capacity—not bug discovery—is the bottleneck. Do not run automated scans just to
find speculative issues to patch. Every bug report or bug-fix PR must include:

*   **A minimal reproduction:** Concrete schema, input, or test case triggering
    the bug through the public API, plus observed versus expected behavior.

*   **Why it matters:** A clear explanation of the real-world use case or
    realistic threat-model impact.

Unreproduced, speculative, or purely stylistic static-analysis PRs may be
politely declined. **Never report security vulnerabilities in public issues or
pull requests**—follow [SECURITY.md](SECURITY.md) instead.

## Author Responsibility and AI Policy

*   **Full human accountability:** Contributors may use AI tools to prepare
    contributions, but the human contributor retains 100% technical, quality,
    and Google CLA responsibility for every line submitted. You must review,
    test, and be able to explain your entire diff.

*   **No AI authorship or co-authorship:** Do not list any AI tool, agent, or
    model as a commit author, `Co-authored-by:` trailer, or copyright holder.
    PRs carrying AI co-author tags will not be accepted until removed.

## Regenerating Code, Formatting, and Testing

When modifying `flatc`, code generators, or schemas (see
[CONTRIBUTING.md](CONTRIBUTING.md) and [Formatters.md](Formatters.md)):

1.  Build `flatc` and regenerate golden and test files:

    ```bash
    goldens/generate_goldens.py
    scripts/generate_code.py
    ```

2.  Run the relevant test suites (`tests/TestAll.sh` or the language-specific
    test script under `tests/`).

3.  Format only hand-written code—**do not** run formatters on generated files:

    *   C++: `sh scripts/clang-format-git.sh`
    *   Swift: `swiftformat --config swift.swiftformat .`
    *   TypeScript: `eslint ts/** --ext .ts`

## Required Self-Review Before Opening a Pull Request

Before opening a pull request or marking it ready for review, run this check
against the full diff and address everything it finds:

> Review this frankly and brutally honest. What are the flaws of the change that
> could be done better?

Fix real defects, missing edge-case tests, and unnecessary complexity before
requesting maintainer review, or explain any deliberate tradeoffs in the PR
description. Passing CI is necessary, not sufficient.
