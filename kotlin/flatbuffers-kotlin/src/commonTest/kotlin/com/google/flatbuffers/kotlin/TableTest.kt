package com.google.flatbuffers.kotlin

import kotlin.test.Test
import kotlin.test.assertEquals

class TableTest {
  // Vtable at 0: size=6, object size=4, first field offset=0x8000.
  // Table at 6: signed offset back to the vtable is 6.
  private fun bufferWithLargeVtableOffset(): ReadWriteBuffer =
    ArrayReadWriteBuffer(
      byteArrayOf(6, 0, 4, 0, 0, 0x80.toByte(), 6, 0, 0, 0),
    )

  @Test
  fun vtableOffsetAboveSignedShortMaxIsReadAsUnsigned() {
    val table = Table().reset<Table>(6, bufferWithLargeVtableOffset())
    assertEquals(0x8000, table.offset(4))
  }

  @Test
  fun companionVtableOffsetAboveSignedShortMaxIsReadAsUnsigned() {
    val buffer = bufferWithLargeVtableOffset()
    // capacity - offset.value == 6, the table position.
    assertEquals(0x8000 + 6, Table.offset(4, Offset<Any>(4), buffer))
  }
}
