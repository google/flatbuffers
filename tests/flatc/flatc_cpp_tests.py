# Copyright 2022 Google Inc. All rights reserved.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

from flatc_test import *


class CppTests:

  def Flatten(self):
    # Generate just foo with a "flatten" import of bar.
    flatc(["--cpp", "foo.fbs"])

    # Foo should be generated in place and include bar flatten
    assert_file_and_contents("foo_generated.h", '#include "bar_generated.h"')

  def FlattenAbsolutePath(self):
    # Generate just foo with a "flatten" import of bar.
    flatc(["--cpp", make_absolute("foo.fbs")])

    # Foo should be generated in place and include bar flatten
    assert_file_and_contents("foo_generated.h", '#include "bar_generated.h"')

  def FlattenSubDirectory(self):
    # Generate just foo with a "flatten" import of bar.
    flatc(["--cpp", "bar/bar.fbs"])

    # Bar should be generated in place and include baz
    assert_file_and_contents("bar_generated.h", '#include "baz_generated.h"')

  def FlattenOutPath(self):
    # Generate just foo with a "flatten" import of bar.
    flatc(["--cpp", "-o", ".tmp", "foo.fbs"])

    # Foo should be generated in the out path and include bar flatten to the out path.
    assert_file_and_contents(
        ".tmp/foo_generated.h", '#include "bar_generated.h"'
    )

  def FlattenOutPathSuperDirectory(self):
    # Generate just foo with a "flatten" import of bar.
    flatc(["--cpp", "-o", "../.tmp", "foo.fbs"])

    # Foo should be generated in the out path and include bar flatten to the out path.
    assert_file_and_contents(
        "../.tmp/foo_generated.h", '#include "bar_generated.h"'
    )

  def FlattenOutPathSubDirectory(self):
    # Generate just foo with a "flatten" import of bar.
    flatc(["--cpp", "-o", ".tmp", "bar/bar.fbs"])

    # Bar should be generated in the out path and include baz flatten to the out path.
    assert_file_and_contents(
        ".tmp/bar_generated.h", '#include "baz_generated.h"'
    )

  def KeepPrefix(self):
    # Generate just foo with the import of bar keeping the prefix of where it is located.
    flatc(["--cpp", "--keep-prefix", "foo.fbs"])

    assert_file_and_contents(
        "foo_generated.h", '#include "bar/bar_generated.h"'
    )

  def KeepPrefixAbsolutePath(self):
    # Generate just foo with the import of bar keeping the prefix of where it is located.
    flatc(["--cpp", "--keep-prefix", make_absolute("foo.fbs")])

    assert_file_and_contents(
        "foo_generated.h", '#include "bar/bar_generated.h"'
    )

  def KeepPrefixSubDirectory(self):
    # Generate with the import of bar keeping the prefix of where it is located.
    flatc(["--cpp", "--keep-prefix", "bar/bar.fbs"])

    assert_file_and_contents(
        "bar_generated.h", '#include "baz/baz_generated.h"'
    )

  def KeepPrefixOutPath(self):
    # Generate just foo with the import of bar keeping the prefix of where it is located.
    flatc(["--cpp", "--keep-prefix", "-o", ".tmp", "foo.fbs"])

    assert_file_and_contents(
        ".tmp/foo_generated.h",
        '#include "bar/bar_generated.h"',
    )

  def KeepPrefixOutPathSubDirectory(self):
    # Generate with the import of bar keeping the prefix of where it is located.
    flatc(["--cpp", "--keep-prefix", "-o", ".tmp", "bar/bar.fbs"])

    assert_file_and_contents(
        ".tmp/bar_generated.h", '#include "baz/baz_generated.h"'
    )

  def IncludePrefix(self):
    # Generate just foo with the import of bar keeping the prefix of where it is located.
    flatc(["--cpp", "--include-prefix", "test", "foo.fbs"])

    assert_file_and_contents(
        "foo_generated.h", '#include "test/bar_generated.h"'
    )

  def IncludePrefixAbolutePath(self):
    # Generate just foo with the import of bar keeping the prefix of where it is located.
    flatc(["--cpp", "--include-prefix", "test", make_absolute("foo.fbs")])

    assert_file_and_contents(
        "foo_generated.h", '#include "test/bar_generated.h"'
    )

  def IncludePrefixSubDirectory(self):
    # Generate just foo with the import of bar keeping the prefix of where it is located.
    flatc(["--cpp", "--include-prefix", "test", "bar/bar.fbs"])

    assert_file_and_contents(
        "bar_generated.h", '#include "test/baz_generated.h"'
    )

  def IncludePrefixOutPath(self):
    # Generate just foo with the import of bar keeping the prefix of where it is located.
    flatc(["--cpp", "--include-prefix", "test", "-o", ".tmp", "foo.fbs"])

    assert_file_and_contents(
        ".tmp/foo_generated.h", '#include "test/bar_generated.h"'
    )

  def IncludePrefixOutPathSubDirectory(self):
    # Generate just foo with the import of bar keeping the prefix of where it is located.
    flatc(["--cpp", "--include-prefix", "test", "-o", ".tmp", "bar/bar.fbs"])

    assert_file_and_contents(
        ".tmp/bar_generated.h", '#include "test/baz_generated.h"'
    )

  def KeepPrefixIncludePrefix(self):
    # Generate just foo with the import of bar keeping the prefix of where it is located.
    flatc(["--cpp", "--keep-prefix", "--include-prefix", "test", "foo.fbs"])

    # The include prefix should come first, with the kept prefix next.
    assert_file_and_contents(
        "foo_generated.h", '#include "test/bar/bar_generated.h"'
    )

  def KeepPrefixIncludePrefixAbsolutePath(self):
    # Generate just foo with the import of bar keeping the prefix of where it is located.
    flatc([
        "--cpp",
        "--keep-prefix",
        "--include-prefix",
        "test",
        make_absolute("foo.fbs"),
    ])

    # The include prefix should come first, with the kept prefix next.
    assert_file_and_contents(
        "foo_generated.h", '#include "test/bar/bar_generated.h"'
    )

  def KeepPrefixIncludePrefixSubDirectory(self):
    # Generate just foo with the import of bar keeping the prefix of where it is located.
    flatc(["--cpp", "--keep-prefix", "--include-prefix", "test", "bar/bar.fbs"])

    # The include prefix should come first, with the kept prefix next.
    assert_file_and_contents(
        "bar_generated.h", '#include "test/baz/baz_generated.h"'
    )

  def KeepPrefixIncludePrefixOutPathSubDirectory(self):
    # Generate just foo with the import of bar keeping the prefix of where it is located.
    flatc([
        "--cpp",
        "--keep-prefix",
        "--include-prefix",
        "test",
        "-o",
        ".tmp",
        "bar/bar.fbs",
    ])

    # The include prefix should come first, with the kept prefix next.
    assert_file_and_contents(
        ".tmp/bar_generated.h", '#include "test/baz/baz_generated.h"'
    )

  def KeepPrefixIncludePrefixOutPathSuperDirectory(self):
    # Generate just foo with the import of bar keeping the prefix of where it is located.
    flatc([
        "--cpp",
        "--keep-prefix",
        "--include-prefix",
        "test",
        "-o",
        "../.tmp",
        "bar/bar.fbs",
    ])

    # The include prefix should come first, with the kept prefix next.
    assert_file_and_contents(
        "../.tmp/bar_generated.h", '#include "test/baz/baz_generated.h"'
    )

  def KeepPrefixIncludePrefixoutPathAbsoluePaths_SuperDirectoryReference(self):
    # Generate bar_with_foo that references a type in a super directory.
    flatc([
        "--cpp",
        "--keep-prefix",
        "--include-prefix",
        "generated",
        "-I",
        str(script_path.absolute()),
        "-o",
        str(Path(script_path, ".tmp").absolute()),
        str(Path(script_path, "bar/bar_with_foo.fbs").absolute()),
    ])

    # The include prefix should come first, with the kept prefix next.
    assert_file_and_contents(
        ".tmp/bar_with_foo_generated.h",
        [
            '#include "generated/baz/baz_generated.h"',
            '#include "generated/foo_generated.h"',
        ],
    )

  def KeepPrefixIncludePrefixoutPath_SuperDirectoryReference(self):
    # Generate bar_with_foo that references a type in a super directory.
    flatc([
        "--cpp",
        "--keep-prefix",
        "--include-prefix",
        "generated",
        "-I",
        "./",
        "-o",
        ".tmp",
        "bar/bar_with_foo.fbs",
    ])

    # The include prefix should come first, with the kept prefix next.
    assert_file_and_contents(
        ".tmp/bar_with_foo_generated.h",
        [
            '#include "generated/baz/baz_generated.h"',
            '#include "generated/foo_generated.h"',
        ],
        unlink=False,
    )

  def UnionPositiveUnderlyingTypeControl(self):
    schema = Path(script_path, "union_pos_underlying_control.fbs")
    header = Path(script_path, "union_pos_underlying_control_generated.h")
    schema.write_text(
        "table A { a: int; }\n"
        "union PosABC: int { A = 555 }\n"
        "table R { u: PosABC; }\n"
        "root_type R;\n"
    )
    try:
      flatc(["--cpp", "--scoped-enums", "--gen-object-api", schema.name])
      contents = get_file_contents(header.name)
      primary = (
          "template<typename T> struct PosABCTraits {\n"
          "  static const PosABC enum_value = PosABC::NONE;\n"
          "};"
      )
      spec = (
          "template<> struct PosABCTraits<A> {\n"
          "  static const PosABC enum_value = PosABC::A;\n"
          "};"
      )
      union_primary = (
          "template<typename T> struct PosABCUnionTraits {\n"
          "  static const PosABC enum_value = PosABC::NONE;\n"
          "};"
      )
      union_spec = (
          "template<> struct PosABCUnionTraits<AT> {\n"
          "  static const PosABC enum_value = PosABC::A;\n"
          "};"
      )
      assert primary in contents and spec in contents
      assert contents.index(primary) < contents.index(spec)
      assert union_primary in contents and union_spec in contents
      assert contents.index(union_primary) < contents.index(union_spec)
      assert "PosABCTraits<NONE>" not in contents
      assert "PosABCUnionTraits<NONE>" not in contents
    finally:
      schema.unlink(missing_ok=True)
      header.unlink(missing_ok=True)

  def UnionNegativeUnderlyingTypeTraits(self):
    schema = Path(script_path, "union_neg_underlying.fbs")
    header = Path(script_path, "union_neg_underlying_generated.h")
    schema.write_text(
        "struct S { x: int; }\n"
        "table A { a: int; }\n"
        "table ItemB { b: int; }\n"
        "union ABC: int { MinA: A = -2147483648, NegS: S = -5, "
        "NegStr: string = -1, PosB: ItemB = 6 }\n"
        "union Multi: int { FirstA: A = -5, SecondA: A = 6 }\n"
        "union Empty {}\n"
        "table R { u: ABC; m: Multi; }\n"
        "root_type R;\n"
    )
    try:
      # Default prefixed enums without object API.
      flatc(["--cpp", schema.name])
      contents = get_file_contents(header.name)
      primary = (
          "template<typename T> struct ABCTraits {\n"
          "  static const ABC enum_value = ABC_NONE;\n"
          "};"
      )
      spec_a = (
          "template<> struct ABCTraits<A> {\n"
          "  static const ABC enum_value = ABC_MinA;\n"
          "};"
      )
      spec_s = (
          "template<> struct ABCTraits<S> {\n"
          "  static const ABC enum_value = ABC_NegS;\n"
          "};"
      )
      spec_str = (
          "template<> struct ABCTraits<::flatbuffers::String> {\n"
          "  static const ABC enum_value = ABC_NegStr;\n"
          "};"
      )
      spec_b = (
          "template<> struct ABCTraits<ItemB> {\n"
          "  static const ABC enum_value = ABC_PosB;\n"
          "};"
      )
      assert primary in contents
      for spec in (spec_a, spec_s, spec_str, spec_b):
        assert spec in contents
        assert contents.index(primary) < contents.index(spec)
      assert "ABCTraits<NONE>" not in contents
      assert "MultiTraits" not in contents

      # Scoped enums with object API, compare, mutable, and reflection names.
      flatc([
          "--cpp",
          "--scoped-enums",
          "--gen-object-api",
          "--gen-compare",
          "--gen-mutable",
          "--reflect-names",
          schema.name,
      ])
      contents = get_file_contents(header.name)
      primary = (
          "template<typename T> struct ABCTraits {\n"
          "  static const ABC enum_value = ABC::NONE;\n"
          "};"
      )
      union_primary = (
          "template<typename T> struct ABCUnionTraits {\n"
          "  static const ABC enum_value = ABC::NONE;\n"
          "};"
      )
      union_specs = (
          "template<> struct ABCUnionTraits<AT> {\n"
          "  static const ABC enum_value = ABC::MinA;\n"
          "};",
          "template<> struct ABCUnionTraits<S> {\n"
          "  static const ABC enum_value = ABC::NegS;\n"
          "};",
          "template<> struct ABCUnionTraits<std::string> {\n"
          "  static const ABC enum_value = ABC::NegStr;\n"
          "};",
          "template<> struct ABCUnionTraits<ItemBT> {\n"
          "  static const ABC enum_value = ABC::PosB;\n"
          "};",
      )
      assert primary in contents
      assert union_primary in contents
      for spec in union_specs:
        assert spec in contents
        assert contents.index(union_primary) < contents.index(spec)
      assert "ABCTraits<NONE>" not in contents
      assert "ABCUnionTraits<NONE>" not in contents
      assert "MultiUnionTraits" not in contents

      # Binary schema (.bfbs) -> C++ codegen path (single-instance union).
      bfbs_schema = Path(script_path, "union_neg_bfbs.fbs")
      bfbs_header = Path(script_path, "union_neg_bfbs_generated.h")
      bfbs_schema.write_text(
          "table A { a: int; }\n"
          "union ABC: int { A = -5 }\n"
          "table R { u: ABC; }\n"
          "root_type R;\n"
      )
      bfbs_file = Path(script_path, "union_neg_bfbs.bfbs")
      try:
        flatc(["--binary", "--schema", bfbs_schema.name])
        flatc(["--cpp", "--gen-object-api", bfbs_file.name])
        contents = get_file_contents(bfbs_header.name)
        bfbs_primary = (
            "template<typename T> struct ABCTraits {\n"
            "  static const ABC enum_value = ABC_NONE;\n"
            "};"
        )
        bfbs_union_primary = (
            "template<typename T> struct ABCUnionTraits {\n"
            "  static const ABC enum_value = ABC_NONE;\n"
            "};"
        )
        assert bfbs_primary in contents
        assert bfbs_union_primary in contents
        assert contents.index(bfbs_primary) < contents.index(
            "template<> struct ABCTraits<A>"
        )
        assert contents.index(bfbs_union_primary) < contents.index(
            "template<> struct ABCUnionTraits<AT>"
        )
        assert "ABCTraits<NONE>" not in contents
        assert "ABCUnionTraits<NONE>" not in contents
      finally:
        bfbs_schema.unlink(missing_ok=True)
        bfbs_file.unlink(missing_ok=True)
        bfbs_header.unlink(missing_ok=True)
    finally:
      schema.unlink(missing_ok=True)
      header.unlink(missing_ok=True)
