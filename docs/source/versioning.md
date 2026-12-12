# FlatBuffers Versioning

This specifies how we version things in FlatBuffers, as there are some unique
challenges present.

The overall philosophy of the project is to "live at head" and not worry about
version numbers. Due to our Continuous Integration process, any of our commits
are valid versions to work off and have been tested as a whole together.

But we also realize that others rely on package managers for their languages for
integration into their projects. So we occasionally cut releases and upload a
snapshot to various package managers.

## Releases

Releases occur when the maintainers decide a formal release is warranted. Either
some new feature is available or a critical bug is fixed. There is no rigid road
map or schedule that is followed.

## Versioning Scheme

FlatBuffers uses a date-based version format: `YY.M.D`

* `YY` is the current year minus 2000 (e.g., `2026` is `26`).
* `M` is the month from Jan (`1`) to Dec (`12`), without leading zeros.
* `D` is the day of the month from `1` to `31`, without leading zeros.

An example version is:

`26.12.11`

In case of two or more releases on a given day, the format may be appended with
a further `.{release #}` (e.g. `26.12.11.2` would be the second release). _This
isn't intended to occur often._

This format has the following nice properties:

1. It has clear chronological ordering, making it easy to tell what is newer.
2. It's a date, so it is easy to know when in time it was released.
3. It is compatible with package managers that expect 3-part Semantic Versioning.
4. It is simple to generate.

### Not Semantic Versioning

This is a very similar format to [Semantic Versioning](https://semver.org/), but
we do not prescribe holding to semantic versioning. Why not?

Since FlatBuffers involves multiple pieces working in tandem:

1. The `flatc` compiler that parses schemas and writes generated code
2. The individual language runtime libraries
3. The schema version

It's hard to assign one version to unite all those things together and follow
Semantic Versioning strictly.

#### Single Version

As an example, consider using a single version at `1.2.3`. Suppose Jane spotted
a bug in the Java runtime library which needs to be fixed and is a breaking
change. She could fix the bug and bump the "major" version to `2.0.0` and
release. This would cause all the other languages to be updated to `2.0.0`.
Peter the Python developer notices that the major version of FlatBuffers
changed, and may A) hesitate to update because he thinks there are breaking
changes, or B) update and see nothing different in the Python libraries and
wonder why he spent time updating. Either choice causes unneeded friction, since
there is zero change for Python code in this release.

#### Multiple Versions

The alternative is to assign each language its own version and have them evolve
independently. That avoids churn for unrelated version bumps, but because of
tight coupling with `flatc`, a compatibility matrix of versions is now required.

Taking the previous example, say that `flatbuffers-java-2.0.0` is released —
what version should `flatc` be at? If the change was just in the Java runtime
libraries, no change to `flatc` is warranted, and it might stay at
`flatbuffers-flatc-1.2.3`. This causes confusion over which runtime libraries
are supported by which `flatc`, and the complexity expands with each additional
language.

This is a headache to maintain, and leads to greater confusion just to fit the
mold of semantic versioning.
