import {fromByteWidth, toByteWidth} from './bit-width-util.js';
import {BitWidth} from './bit-width.js';
import {fromUTF8Array} from './flexbuffers-util.js';
import {
  indirect,
  keyForIndex,
  keyIndex,
  readFloat,
  readInt,
  readUInt,
  validateByteRange,
} from './reference-util.js';
import {
  fixedTypedVectorElementSize,
  fixedTypedVectorElementType,
  isAVector,
  isFixedTypedVector,
  isIndirectNumber,
  isNumber,
  isTypedVector,
  packedType,
  typedVectorElementType,
} from './value-type-util.js';
import {ValueType} from './value-type.js';

const MAX_RECURSION_DEPTH = 64;

export function toReference(buffer: ArrayBuffer): Reference {
  const len = buffer.byteLength;

  if (len < 3) {
    throw new Error('Buffer needs to be bigger than 3 bytes');
  }

  const dataView = new DataView(buffer);
  const rootByteWidth = dataView.getUint8(len - 1);
  if (
    rootByteWidth !== 1 &&
    rootByteWidth !== 2 &&
    rootByteWidth !== 4 &&
    rootByteWidth !== 8
  ) {
    throw new Error(`Invalid root byte width: ${rootByteWidth}`);
  }
  const packedType = dataView.getUint8(len - 2);

  let parentWidth = fromByteWidth(rootByteWidth);
  let offset = len - rootByteWidth - 2;

  const rootValueType = packedType >> 2;
  if (
    rootValueType === ValueType.VECTOR ||
    rootValueType === ValueType.MAP ||
    rootValueType === ValueType.BLOB ||
    rootValueType === ValueType.STRING
  ) {
    // Ensure parent width is wide enough to address the buffer
    let w = 1;
    while ((1 << (w * 8)) <= len && w < 8) w <<= 1;
    parentWidth = fromByteWidth(w);
    offset = len - w - 2; // no extra hacks
  }

  validateByteRange(dataView, offset, toByteWidth(parentWidth));
  return new Reference(dataView, offset, parentWidth, packedType, '/');
}

function valueForIndexWithKey(
  index: number,
  key: string,
  dataView: DataView,
  offset: number,
  parentWidth: number,
  byteWidth: number,
  length: number,
  path: string,
): Reference {
  const _indirect = indirect(dataView, offset, parentWidth);
  const elementOffset = _indirect + index * byteWidth;
  validateByteRange(dataView, elementOffset, byteWidth);
  const typeOffset = _indirect + length * byteWidth + index;
  validateByteRange(dataView, typeOffset, 1);
  const packedType = dataView.getUint8(typeOffset);
  return new Reference(
    dataView,
    elementOffset,
    fromByteWidth(byteWidth),
    packedType,
    `${path}/${key}`,
  );
}

export class Reference {
  private readonly byteWidth: number;
  private readonly valueType: ValueType;
  private _length = -1;
  constructor(
    private dataView: DataView,
    private offset: number,
    private parentWidth: number,
    private packedType: ValueType,
    private path: string,
  ) {
    this.byteWidth = 1 << (packedType & 3);
    this.valueType = packedType >> 2;
  }

  isNull(): boolean {
    return this.valueType === ValueType.NULL;
  }
  isNumber(): boolean {
    return isNumber(this.valueType) || isIndirectNumber(this.valueType);
  }
  isFloat(): boolean {
    return (
      ValueType.FLOAT === this.valueType ||
      ValueType.INDIRECT_FLOAT === this.valueType
    );
  }
  isInt(): boolean {
    return this.isNumber() && !this.isFloat();
  }
  isString(): boolean {
    return (
      ValueType.STRING === this.valueType || ValueType.KEY === this.valueType
    );
  }
  isBool(): boolean {
    return ValueType.BOOL === this.valueType;
  }
  isBlob(): boolean {
    return ValueType.BLOB === this.valueType;
  }
  isVector(): boolean {
    return isAVector(this.valueType);
  }
  isMap(): boolean {
    return ValueType.MAP === this.valueType;
  }

  boolValue(): boolean | null {
    if (this.isBool()) {
      return readInt(this.dataView, this.offset, this.parentWidth) > 0;
    }
    return null;
  }

  intValue(): number | bigint | null {
    if (this.valueType === ValueType.INT) {
      return readInt(this.dataView, this.offset, this.parentWidth);
    }
    if (this.valueType === ValueType.UINT) {
      return readUInt(this.dataView, this.offset, this.parentWidth);
    }
    if (this.valueType === ValueType.INDIRECT_INT) {
      return readInt(
        this.dataView,
        indirect(this.dataView, this.offset, this.parentWidth),
        fromByteWidth(this.byteWidth),
      );
    }
    if (this.valueType === ValueType.INDIRECT_UINT) {
      return readUInt(
        this.dataView,
        indirect(this.dataView, this.offset, this.parentWidth),
        fromByteWidth(this.byteWidth),
      );
    }
    return null;
  }

  floatValue(): number | null {
    if (this.valueType === ValueType.FLOAT) {
      return readFloat(this.dataView, this.offset, this.parentWidth);
    }
    if (this.valueType === ValueType.INDIRECT_FLOAT) {
      return readFloat(
        this.dataView,
        indirect(this.dataView, this.offset, this.parentWidth),
        fromByteWidth(this.byteWidth),
      );
    }
    return null;
  }

  numericValue(): number | bigint | null {
    return this.floatValue() || this.intValue();
  }

  stringValue(): string | null {
    if (
      this.valueType === ValueType.STRING ||
      this.valueType === ValueType.KEY
    ) {
      const begin = indirect(this.dataView, this.offset, this.parentWidth);
      const len = this.length();
      validateByteRange(this.dataView, begin, len);
      return fromUTF8Array(
        new Uint8Array(this.dataView.buffer, this.dataView.byteOffset + begin, len),
      );
    }
    return null;
  }

  blobValue(): Uint8Array | null {
    if (this.isBlob()) {
      const begin = indirect(this.dataView, this.offset, this.parentWidth);
      const len = this.length();
      validateByteRange(this.dataView, begin, len);
      return new Uint8Array(
        this.dataView.buffer,
        this.dataView.byteOffset + begin,
        len,
      );
    }
    return null;
  }

  get(key: number): Reference {
    const length = this.length();
    if (Number.isInteger(key) && isAVector(this.valueType)) {
      if (key >= length || key < 0) {
        throw new Error(`Key: [${key}] is not applicable on ${this.path} of ${this.valueType} length: ${length}`);
      }
      const _indirect = indirect(this.dataView, this.offset, this.parentWidth);
      const elementOffset = _indirect + key * this.byteWidth;

      let _packedType: ValueType;

      if (isTypedVector(this.valueType)) {
      // Root typed vector: derive type instead of reading from buffer
      const _valueType = typedVectorElementType(this.valueType);
      _packedType = packedType(_valueType, BitWidth.WIDTH8);
    } else if (isFixedTypedVector(this.valueType)) {
      const _valueType = fixedTypedVectorElementType(this.valueType);
      _packedType = packedType(_valueType, BitWidth.WIDTH8);
    } else {
      // Only read packed type from buffer if it exists
      const typeOffset = _indirect + length * this.byteWidth + key;
      if (typeOffset < this.dataView.byteLength) {
        _packedType = this.dataView.getUint8(typeOffset);
      } else {
        // fallback for edge cases (e.g., root vectors)
        _packedType = this.packedType;
      }
      }

      return new Reference(
        this.dataView,
        elementOffset,
        fromByteWidth(this.byteWidth),
        _packedType,
        `${this.path}[${key}]`,
      );
    }

    if (typeof key === 'string') {
      const index = keyIndex(
        key,
        this.dataView,
        this.offset,
        this.parentWidth,
        this.byteWidth,
        length,
      );
      if (index !== null) {
        return valueForIndexWithKey(
          index,
          key,
          this.dataView,
          this.offset,
          this.parentWidth,
          this.byteWidth,
          length,
          this.path,
        );
      }
    }

    throw new Error(`Key [${key}] is not applicable on ${this.path} of ${this.valueType}`);
  }

  length(): number {
    let size;
    if (this._length > -1) {
      return this._length;
    }
    if (isFixedTypedVector(this.valueType)) {
      const len = fixedTypedVectorElementSize(this.valueType);
      const _indirect = indirect(this.dataView, this.offset, this.parentWidth);
      validateByteRange(this.dataView, _indirect, len * this.byteWidth);
      this._length = len;
    } else if (
      this.valueType === ValueType.BLOB ||
      this.valueType === ValueType.MAP ||
      isAVector(this.valueType)
    ) {
      const _indirect = indirect(this.dataView, this.offset, this.parentWidth);
      if (_indirect < this.byteWidth) {
        throw new Error(
          `Invalid size offset: indirect ${_indirect}, byteWidth ${this.byteWidth}`,
        );
      }
      const rawSize = readUInt(
        this.dataView,
        _indirect - this.byteWidth,
        fromByteWidth(this.byteWidth),
      );
      if (
        typeof rawSize === 'bigint' &&
        (rawSize < 0n || rawSize > BigInt(Number.MAX_SAFE_INTEGER))
      ) {
        throw new Error(`Invalid FlexBuffers length: ${rawSize}`);
      }
      const len = Number(rawSize);
      const elementStride =
        this.valueType === ValueType.BLOB ? 1 : this.byteWidth;
      const extraStride =
        this.valueType === ValueType.MAP || this.valueType === ValueType.VECTOR
          ? 1
          : 0;
      if (
        !Number.isSafeInteger(len) ||
        len < 0 ||
        len >
          Math.floor(
            (this.dataView.byteLength - _indirect) /
              (elementStride + extraStride),
          )
      ) {
        throw new Error(
          `FlexBuffers length out of bounds: length ${len}, offset ${_indirect}, byteLength ${this.dataView.byteLength}`,
        );
      }
      this._length = len;
    } else if (this.valueType === ValueType.NULL) {
      this._length = 0;
    } else if (this.valueType === ValueType.STRING) {
      const _indirect = indirect(this.dataView, this.offset, this.parentWidth);
      let sizeByteWidth = this.byteWidth;
      let resolvedSize = -1;
      while (sizeByteWidth <= 8) {
        if (_indirect < sizeByteWidth) {
          throw new Error(
            `Invalid string size offset: indirect ${_indirect}, sizeByteWidth ${sizeByteWidth}`,
          );
        }
        size = readUInt(
          this.dataView,
          _indirect - sizeByteWidth,
          fromByteWidth(sizeByteWidth),
        );
        if (
          typeof size === 'bigint' &&
          (size < 0n || size > BigInt(Number.MAX_SAFE_INTEGER))
        ) {
          throw new Error(`Invalid string length: ${size}`);
        }
        const candidate = Number(size);
        if (
          Number.isSafeInteger(candidate) &&
          candidate >= 0 &&
          _indirect + candidate < this.dataView.byteLength &&
          this.dataView.getInt8(_indirect + candidate) === 0
        ) {
          resolvedSize = candidate;
          break;
        }
        sizeByteWidth <<= 1;
      }
      if (resolvedSize < 0) {
        throw new Error(
          `Unterminated or out-of-bounds FlexBuffers string at offset ${_indirect}`,
        );
      }
      this._length = resolvedSize;
    } else if (this.valueType === ValueType.KEY) {
      const _indirect = indirect(this.dataView, this.offset, this.parentWidth);
      size = 0;
      while (
        _indirect + size < this.dataView.byteLength &&
        this.dataView.getInt8(_indirect + size) !== 0
      ) {
        size++;
      }
      if (_indirect + size >= this.dataView.byteLength) {
        throw new Error(`Unterminated FlexBuffers key at offset ${_indirect}`);
      }
      this._length = size;
    } else {
      this._length = 1;
    }
    return Number(this._length);
  }

  toObject(): unknown {
    return this.toObjectWithDepth(0, MAX_RECURSION_DEPTH);
  }

  private toObjectWithDepth(depth: number, maxDepth: number): unknown {
    if (depth > maxDepth) {
      throw new Error(
        `Maximum FlexBuffers recursion depth (${maxDepth}) exceeded at ${this.path}`,
      );
    }
    const length = this.length();
    if (this.isVector()) {
      const result = [];
      for (let i = 0; i < length; i++) {
        result.push(this.get(i).toObjectWithDepth(depth + 1, maxDepth));
      }
      return result;
    }
    if (this.isMap()) {
      const result: Record<string, unknown> = {};
      for (let i = 0; i < length; i++) {
        const key = keyForIndex(
          i,
          this.dataView,
          this.offset,
          this.parentWidth,
          this.byteWidth,
        );
        result[key] = valueForIndexWithKey(
          i,
          key,
          this.dataView,
          this.offset,
          this.parentWidth,
          this.byteWidth,
          length,
          this.path,
        ).toObjectWithDepth(depth + 1, maxDepth);
      }
      return result;
    }
    if (this.isNull()) {
      return null;
    }
    if (this.isBool()) {
      return this.boolValue();
    }
    if (this.isNumber()) {
      return this.numericValue();
    }
    return this.blobValue() || this.stringValue();
  }
}
