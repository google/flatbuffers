import 'package:flat_buffers/flat_buffers.dart' as fb;
import 'package:test/test.dart';

import 'imported_enum_generated.dart';
import 'monster_test_my_game.example_generated.dart' show Color;
import 'optional_scalars_optional_scalars_generated.dart';

ScalarStuff roundTrip(ScalarStuffT object) {
  final builder = fb.Builder();
  builder.finish(object.pack(builder));
  return ScalarStuff(builder.buffer);
}

void main() {
  test('imported bit flags distinguish absent, implicit and named defaults',
      () {
    final paint = PaintT();
    expect(paint.optionalColor, isNull);
    expect(paint.color.value, 0);
    expect(paint.accent, Color.Red);

    final builder = fb.Builder();
    final object = PaintT(color: Color.Blue, optionalColor: paint.color);
    builder.finish(object.pack(builder));
    final result = Paint(builder.buffer).unpack();
    expect(result.color, Color.Blue);
    expect(result.optionalColor?.value, 0);
    expect(result.accent, Color.Red);
  });

  test('absent optional scalars are null without changing other defaults', () {
    final value = ScalarStuff(ScalarStuffObjectBuilder().toBytes());
    expect(value.maybeI8, isNull);
    expect(value.maybeU8, isNull);
    expect(value.maybeI16, isNull);
    expect(value.maybeU16, isNull);
    expect(value.maybeI32, isNull);
    expect(value.maybeU32, isNull);
    expect(value.maybeI64, isNull);
    expect(value.maybeU64, isNull);
    expect(value.maybeF32, isNull);
    expect(value.maybeF64, isNull);
    expect(value.maybeBool, isNull);
    expect(value.maybeEnum, isNull);

    expect(value.justI32, 0);
    expect(value.defaultI32, 42);
    expect(value.justBool, isFalse);
    expect(value.defaultBool, isTrue);
    expect(value.justEnum, OptionalByte.None);
    expect(value.defaultEnum, OptionalByte.One);
  });

  test('zero and false are distinct from absent fields', () {
    final builder = fb.Builder();
    final table = ScalarStuffBuilder(builder)
      ..begin()
      ..addMaybeI32(0)
      ..addMaybeF64(0)
      ..addMaybeBool(false)
      ..addMaybeEnum(OptionalByte.None);
    builder.finish(table.finish());

    final value = ScalarStuff(builder.buffer);
    for (final result in [value, roundTrip(value.unpack())]) {
      expect(result.maybeI32, 0);
      expect(result.maybeF64, 0.0);
      expect(result.maybeBool, isFalse);
      expect(result.maybeEnum, OptionalByte.None);
      expect(result.maybeU32, isNull);
    }
  });

  test('the object API can read and clear optional values', () {
    final bytes = ScalarStuffObjectBuilder(
      maybeI8: -7,
      maybeU64: 123,
      maybeF32: 1.5,
      maybeBool: true,
      maybeEnum: OptionalByte.Two,
    ).toBytes();
    final object = ScalarStuff(bytes).unpack();
    expect(object.maybeI8, -7);
    expect(object.maybeU64, 123);
    expect(object.maybeF32, 1.5);
    expect(object.maybeBool, isTrue);
    expect(object.maybeEnum, OptionalByte.Two);

    object
      ..maybeI8 = null
      ..maybeBool = null
      ..maybeEnum = null;
    final value = roundTrip(object);
    expect(value.maybeI8, isNull);
    expect(value.maybeBool, isNull);
    expect(value.maybeEnum, isNull);
    expect(value.maybeU64, 123);
    expect(value.maybeF32, 1.5);
  });
}
