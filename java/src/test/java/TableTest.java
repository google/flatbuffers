import static org.junit.Assert.assertEquals;

import com.google.flatbuffers.Table;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import org.junit.Test;

public class TableTest {
  private static class TestTable extends Table {
    int offset(int vtableOffset) {
      return __offset(vtableOffset);
    }
  }

  @Test
  public void vtableOffsetAboveSignedShortMaxIsReadAsUnsigned() {
    // Vtable at 0: size=6, object size=4, first field offset=0x8000.
    // Table at 6: signed offset back to the vtable is 6.
    ByteBuffer buffer =
        ByteBuffer.wrap(new byte[] {6, 0, 4, 0, 0, (byte) 0x80, 6, 0, 0, 0})
            .order(ByteOrder.LITTLE_ENDIAN);
    TestTable table = new TestTable();
    table.__reset(6, buffer);
    assertEquals(0x8000, table.offset(4));
  }
}
