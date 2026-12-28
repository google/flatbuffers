/*
 * Copyright 2024 Google Inc. All rights reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

import Testing

@testable import Common
@testable import FlatBuffers

struct FlatBuffersTests {

  let country = "Norway"

  @Test
  func testEndian() { #expect(isLitteEndian == true) }

  @Test
  func testOffset() {
    let o = Offset()
    let b = Offset(offset: 1)
    #expect(o.isEmpty == true)
    #expect(b.isEmpty == false)
  }

  @Test
  func testCreateString() {
    let helloWorld = "Hello, world!"
    var b = FlatBufferBuilder(initialSize: 16)
    #expect(b.create(string: country).o == 12)
    #expect(b.create(string: helloWorld).o == 32)
    b.clear()
    #expect(b.create(string: helloWorld).o == 20)
    #expect(b.create(string: country).o == 32)
    b.clear()
    #expect(b.create(string: String(repeating: "a", count: 257)).o == 264)
  }

  @Test
  func testStartTable() {
    var b = FlatBufferBuilder(initialSize: 16)
    _ = b.startTable(with: 0)
    b.clear()
    #expect(b.create(string: country).o == 12)
    #expect(b.startTable(with: 0) == 12)
  }

  @Test
  func testVTableFieldsAcrossTableSizes() {
    var builder = FlatBufferBuilder(initialSize: 16)
    let first = builder.startTable(with: 3)
    builder.add(element: Int32(10), def: 0, at: 8)
    builder.add(element: Int32(11), def: 0, at: 4)
    _ = builder.endTable(at: first)

    let second = builder.startTable(with: 1)
    builder.add(element: Int32(20), def: 0, at: 4)
    _ = builder.endTable(at: second)

    let third = builder.startTable(with: 4)
    builder.add(element: Int32(30), def: 0, at: 6)
    builder.add(element: Int32(31), def: 0, at: 10)
    builder.add(element: Int32(32), def: 0, at: 4)
    let root = Offset(offset: builder.endTable(at: third))
    builder.finish(offset: root)

    // The C++ builder's encoding, including the omitted slots.
    #expect(builder.sizedByteArray == [
      16, 0, 0, 0, 12, 0, 18, 0, 4, 0, 12, 0, 0, 0, 8, 0,
      12, 0, 0, 0, 32, 0, 0, 0, 31, 0, 0, 0, 30, 0, 0, 0,
      0, 0, 6, 0, 10, 0, 4, 0, 6, 0, 0, 0, 20, 0, 0, 0,
      0, 0, 10, 0, 12, 0, 4, 0, 0, 0, 8, 0, 10, 0, 0, 0,
      11, 0, 0, 0, 10, 0, 0, 0,
    ])
  }

  @Test
  func testCreateFinish() {
    var b = FlatBufferBuilder(initialSize: 16)
    let countryOff = Country.createCountry(
      builder: &b,
      name: country,
      log: 200,
      lan: 100)
    b.finish(offset: countryOff)
    // swiftformat:disable all
    let v: [UInt8] = [
      16, 0, 0, 0, 0, 0, 10, 0, 16, 0, 4, 0, 8, 0, 12, 0, 10, 0, 0, 0, 12, 0, 0, 0, 100, 0, 0, 0,
      200, 0, 0, 0, 6, 0, 0, 0, 78, 111, 114, 119, 97, 121, 0, 0,
    ]
    // swiftformat:enable all
    #expect(b.sizedByteArray == v)
  }

  @Test
  func testCreateFinishWithPrefix() {
    var b = FlatBufferBuilder(initialSize: 16)
    let countryOff = Country.createCountry(
      builder: &b,
      name: country,
      log: 200,
      lan: 100)
    b.finish(offset: countryOff, addPrefix: true)
    // swiftformat:disable all
    let v: [UInt8] = [
      44, 0, 0, 0, 16, 0, 0, 0, 0, 0, 10, 0, 16, 0, 4, 0, 8, 0, 12, 0, 10, 0, 0, 0, 12, 0, 0, 0,
      100, 0, 0, 0, 200, 0, 0, 0, 6, 0, 0, 0, 78, 111, 114, 119, 97, 121, 0, 0,
    ]
    // swiftformat:enable all
    #expect(b.sizedByteArray == v)
  }

  @Test
  func testReadCountry() {
    // swiftformat:disable all
    let v: [UInt8] = [
      16, 0, 0, 0, 0, 0, 10, 0, 16, 0, 4, 0, 8, 0, 12, 0, 10, 0, 0, 0, 12, 0, 0, 0, 100, 0, 0, 0,
      200, 0, 0, 0, 6, 0, 0, 0, 78, 111, 114, 119, 97, 121, 0, 0,
    ]
    // swiftformat:enable all
    let buffer = ByteBuffer(bytes: v)
    let c = Country.getRootAsCountry(buffer)
    #expect(c.lan == 100)
    #expect(c.log == 200)
    #expect(c.nameVector == [78, 111, 114, 119, 97, 121])
    #expect(c.name == country)
  }

  @Test
  func testWriteNullableStrings() {
    var b = FlatBufferBuilder()
    #expect(b.create(string: nil).isEmpty)
    #expect(b.createShared(string: nil).isEmpty)
  }

  @Test
  func testWriteOptionalValues() {
    var b = FlatBufferBuilder()
    let root = optional_scalars_ScalarStuff.createScalarStuff(
      &b,
      justI8: 80,
      maybeI8: nil,
      justU8: 100,
      maybeU8: 10,
      maybeBool: true,
      justEnum: .one,
      maybeEnum: nil)
    b.finish(offset: root)
    var buffer = b.sizedBuffer
    let scalarTable: optional_scalars_ScalarStuff = getRoot(byteBuffer: &buffer)
    #expect(scalarTable.justI8 == 80)
    #expect(scalarTable.maybeI8 == nil)
    #expect(scalarTable.maybeBool == true)
    #expect(scalarTable.defaultI8 == 42)
    #expect(scalarTable.justU8 == 100)
    #expect(scalarTable.maybeU8 == 10)
    #expect(scalarTable.justEnum == .one)
    #expect(scalarTable.maybeEnum == nil)
  }

  @Test
  func testAlignmentCrash() {
    var builder = FlatBufferBuilder(initialSize: 256)

    // Create two identical tables to trigger vtable deduplication
    let str1 = builder.create(string: "test")
    let start1 = builder.startTable(with: 1)
    builder.add(offset: str1, at: 0)
    _ = builder.endTable(at: start1)

    // Second table triggers vtable comparison where crash occurs
    let str2 = builder.create(string: "crash")
    let start2 = builder.startTable(with: 1)
    builder.add(offset: str2, at: 0)
    _ = builder.endTable(at: start2)  // ← Crashes here on ARM64
  }
}

class Country {

  static let offsets: (name: VOffset, lan: VOffset, lng: VOffset) = (4, 6, 8)
  private var __t: Table

  private init(_ t: Table) {
    __t = t
  }

  var lan: Int32 {
    let o = __t.offset(6)
    return o == 0
      ? 0
      : __t.readBuffer(
        of: Int32.self,
        at: o)
  }
  var log: Int32 {
    let o = __t.offset(8)
    return o == 0
      ? 0
      : __t.readBuffer(
        of: Int32.self,
        at: o)
  }
  var nameVector: [UInt8]? { __t.getVector(at: 4) }
  var name: String? {
    let o = __t.offset(4)
    return o == 0 ? nil : __t.string(at: o)
  }

  @inlinable
  static func getRootAsCountry(_ bb: ByteBuffer) -> Country {
    Country(
      Table(
        bb: bb,
        position: Int32(bb.read(def: UOffset.self, position: 0))))
  }

  @inlinable
  static func createCountry(
    builder: inout FlatBufferBuilder,
    name: String,
    log: Int32,
    lan: Int32) -> Offset
  {
    createCountry(
      builder: &builder,
      offset: builder.create(string: name),
      log: log,
      lan: lan)
  }

  @inlinable
  static func createCountry(
    builder: inout FlatBufferBuilder,
    offset: Offset,
    log: Int32,
    lan: Int32) -> Offset
  {
    let _start = builder.startTable(with: 3)
    Country.add(builder: &builder, lng: log)
    Country.add(builder: &builder, lan: lan)
    Country.add(builder: &builder, name: offset)
    return Country.end(builder: &builder, startOffset: _start)
  }

  @inlinable
  static func end(
    builder: inout FlatBufferBuilder,
    startOffset: UOffset) -> Offset
  {
    Offset(offset: builder.endTable(at: startOffset))
  }

  @inlinable
  static func add(builder: inout FlatBufferBuilder, name: String) {
    add(builder: &builder, name: builder.create(string: name))
  }

  @inlinable
  static func add(builder: inout FlatBufferBuilder, name: Offset) {
    builder.add(offset: name, at: Country.offsets.name)
  }

  @inlinable
  static func add(builder: inout FlatBufferBuilder, lan: Int32) {
    builder.add(element: lan, def: 0, at: Country.offsets.lan)
  }

  @inlinable
  static func add(builder: inout FlatBufferBuilder, lng: Int32) {
    builder.add(element: lng, def: 0, at: Country.offsets.lng)
  }
}
