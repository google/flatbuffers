import {fromByteWidth, toByteWidth} from './bit-width-util.js';
import {BitWidth} from './bit-width.js';
import {fromUTF8Array} from './flexbuffers-util.js';
import {
  indirect,
  keyForIndexFromKeys,
  keyIndex,
  readFloat,
  readInt,
  readSafeUInt,
  readUInt,
  resolveMapKeys,
  validateBitWidth,
  validateByteWidth,
  validateRange,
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

const MAX_DEPTH = 64;

interface ToObjectState {
  depth: number;
  nodesVisited: number;
  maxNodes: number;
  activeOffsets: Set<number>;
}

function isValidValueType(valueType: number): boolean {
  return (
    (valueType >= ValueType.NULL && valueType <= ValueType.BOOL) ||
    valueType === ValueType.VECTOR_BOOL
  );
}

export function toReference(buffer: ArrayBuffer): Reference {
  const len = buffer.byteLength;

  if (len < 3) {
    throw new Error('Buffer needs to be bigger than 3 bytes');
  }

  const dataView = new DataView(buffer);
  const rootByteWidth = dataView.getUint8(len - 1);
  const packedType = dataView.getUint8(len - 2);

  const parentWidth = validateByteWidth(rootByteWidth);
  const offset = len - rootByteWidth - 2;
  if (offset < 0) {
    throw new Error(
      `Buffer of length ${len} is too small for root byte width ${rootByteWidth}`,
    );
  }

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
  if (!Number.isSafeInteger(index) || index < 0 || index >= length) {
    throw new Error(`Map value index ${index} out of bounds for length ${length}`);
  }
  const bitWidth = validateByteWidth(byteWidth);
  const _indirect = indirect(dataView, offset, parentWidth);
  const elementOffset = _indirect + index * byteWidth;
  const typeOffset = _indirect + length * byteWidth + index;
  validateRange(dataView, elementOffset, byteWidth);
  validateRange(dataView, typeOffset, 1);
  const packedType = dataView.getUint8(typeOffset);
  return new Reference(
    dataView,
    elementOffset,
    bitWidth,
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
    private fromDeprecatedStringVector = false,
  ) {
    const validatedParentWidth = validateBitWidth(parentWidth);
    validateRange(dataView, offset, toByteWidth(validatedParentWidth));
    if (!Number.isInteger(packedType) || packedType < 0 || packedType > 0xff) {
      throw new Error(`Invalid packed type: ${packedType}`);
    }
    this.byteWidth = 1 << (packedType & 3);
    this.valueType = packedType >> 2;
    if (!isValidValueType(this.valueType)) {
      throw new Error(`Invalid FlexBuffers value type: ${this.valueType}`);
    }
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
      const length = this.length();
      validateRange(this.dataView, begin, length);
      return fromUTF8Array(
        new Uint8Array(
          this.dataView.buffer,
          this.dataView.byteOffset + begin,
          length,
        ),
      );
    }
    return null;
  }

  blobValue(): Uint8Array | null {
    if (this.isBlob()) {
      const begin = indirect(this.dataView, this.offset, this.parentWidth);
      const length = this.length();
      validateRange(this.dataView, begin, length);
      return new Uint8Array(
        this.dataView.buffer,
        this.dataView.byteOffset + begin,
        length,
      );
    }
    return null;
  }

  get(key: number): Reference {
    const length = this.length();
    if (Number.isInteger(key) && isAVector(this.valueType)) {
      if (key >= length || key < 0) {
        throw new Error(
          `Key: [${key}] is not applicable on ${this.path} of ${this.valueType} length: ${length}`,
        );
      }
      const _indirect = indirect(this.dataView, this.offset, this.parentWidth);
      const elementOffset = _indirect + key * this.byteWidth;
      validateRange(this.dataView, elementOffset, this.byteWidth);

      let _packedType: ValueType;

      if (isTypedVector(this.valueType)) {
        // Typed vector elements omit the trailing type table.
        const _valueType = typedVectorElementType(this.valueType);
        _packedType = packedType(_valueType, BitWidth.WIDTH8);
      } else if (isFixedTypedVector(this.valueType)) {
        const _valueType = fixedTypedVectorElementType(this.valueType);
        _packedType = packedType(_valueType, BitWidth.WIDTH8);
      } else {
        const typeOffset = _indirect + length * this.byteWidth + key;
        validateRange(this.dataView, typeOffset, 1);
        _packedType = this.dataView.getUint8(typeOffset);
      }

      return new Reference(
        this.dataView,
        elementOffset,
        fromByteWidth(this.byteWidth),
        _packedType,
        `${this.path}[${key}]`,
        this.valueType === ValueType.VECTOR_STRING_DEPRECATED,
      );
    }

    if (typeof key === 'string' && this.isMap()) {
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

    throw new Error(
      `Key [${key}] is not applicable on ${this.path} of ${this.valueType}`,
    );
  }

  length(): number {
    if (this._length > -1) {
      return this._length;
    }
    if (isFixedTypedVector(this.valueType)) {
      const _indirect = indirect(this.dataView, this.offset, this.parentWidth);
      const size = fixedTypedVectorElementSize(this.valueType);
      validateRange(this.dataView, _indirect, size * this.byteWidth);
      this._length = size;
    } else if (this.valueType === ValueType.BLOB) {
      const _indirect = indirect(this.dataView, this.offset, this.parentWidth);
      if (_indirect < this.byteWidth) {
        throw new Error(`Invalid blob length prefix at offset ${_indirect}`);
      }
      const len = readSafeUInt(
        this.dataView,
        _indirect - this.byteWidth,
        validateByteWidth(this.byteWidth),
      );
      validateRange(this.dataView, _indirect, len);
      this._length = len;
    } else if (
      this.valueType === ValueType.MAP ||
      isAVector(this.valueType)
    ) {
      const _indirect = indirect(this.dataView, this.offset, this.parentWidth);
      if (_indirect < this.byteWidth) {
        throw new Error(`Invalid vector length prefix at offset ${_indirect}`);
      }
      const len = readSafeUInt(
        this.dataView,
        _indirect - this.byteWidth,
        validateByteWidth(this.byteWidth),
      );
      const elemStride =
        this.valueType === ValueType.VECTOR || this.valueType === ValueType.MAP
          ? this.byteWidth + 1
          : this.byteWidth;
      const maxElems = Math.floor(
        (this.dataView.byteLength - _indirect) / elemStride,
      );
      if (len > maxElems) {
        throw new Error(
          `Vector length (${len}) exceeds buffer bounds at offset ${_indirect}`,
        );
      }
      this._length = len;
    } else if (this.valueType === ValueType.NULL) {
      this._length = 0;
    } else if (this.valueType === ValueType.STRING) {
      const _indirect = indirect(this.dataView, this.offset, this.parentWidth);
      let sizeByteWidth = this.byteWidth;
      const maxSizeByteWidth = this.fromDeprecatedStringVector
        ? 8
        : this.byteWidth;
      let resolvedSize = -1;
      while (sizeByteWidth <= maxSizeByteWidth) {
        if (_indirect < sizeByteWidth) {
          break;
        }
        const candidateSize = readSafeUInt(
          this.dataView,
          _indirect - sizeByteWidth,
          validateByteWidth(sizeByteWidth),
        );
        if (
          candidateSize < this.dataView.byteLength - _indirect &&
          this.dataView.getUint8(_indirect + candidateSize) === 0
        ) {
          resolvedSize = candidateSize;
          break;
        }
        sizeByteWidth *= 2;
      }
      if (resolvedSize < 0) {
        throw new Error(
          `Invalid or unterminated string at offset ${_indirect}`,
        );
      }
      this._length = resolvedSize;
    } else if (this.valueType === ValueType.KEY) {
      const _indirect = indirect(this.dataView, this.offset, this.parentWidth);
      let size = 0;
      while (
        _indirect + size < this.dataView.byteLength &&
        this.dataView.getUint8(_indirect + size) !== 0
      ) {
        size++;
      }
      if (_indirect + size >= this.dataView.byteLength) {
        throw new Error(`Unterminated key at offset ${_indirect}`);
      }
      this._length = size;
    } else {
      this._length = 1;
    }
    return Number(this._length);
  }

  toObject(): unknown {
    return this.toObjectInternal({
      depth: 0,
      nodesVisited: 0,
      maxNodes: Math.max(4096, this.dataView.byteLength * 4),
      activeOffsets: new Set<number>(),
    });
  }

  private enterContainer(state: ToObjectState, containerOffset: number): void {
    if (state.activeOffsets.has(containerOffset)) {
      throw new Error(
        `Cyclic FlexBuffers reference detected at offset ${containerOffset}`,
      );
    }
    if (state.depth >= MAX_DEPTH) {
      throw new Error(
        `Maximum FlexBuffers nesting depth (${MAX_DEPTH}) exceeded`,
      );
    }
    state.activeOffsets.add(containerOffset);
    state.depth++;
  }

  private toObjectInternal(state: ToObjectState): unknown {
    state.nodesVisited++;
    if (state.nodesVisited > state.maxNodes) {
      throw new Error(
        `Maximum FlexBuffers expansion limit (${state.maxNodes}) exceeded`,
      );
    }
    const length = this.length();
    if (this.isVector()) {
      const containerOffset = indirect(
        this.dataView,
        this.offset,
        this.parentWidth,
      );
      this.enterContainer(state, containerOffset);
      try {
        const result = [];
        for (let i = 0; i < length; i++) {
          result.push(this.get(i).toObjectInternal(state));
        }
        return result;
      } finally {
        state.depth--;
        state.activeOffsets.delete(containerOffset);
      }
    }
    if (this.isMap()) {
      const containerOffset = indirect(
        this.dataView,
        this.offset,
        this.parentWidth,
      );
      const keys = resolveMapKeys(
        this.dataView,
        this.offset,
        this.parentWidth,
        this.byteWidth,
        length,
      );
      this.enterContainer(state, containerOffset);
      try {
        const result: Record<string, unknown> = {};
        for (let i = 0; i < length; i++) {
          const key = keyForIndexFromKeys(i, this.dataView, keys);
          result[key] = valueForIndexWithKey(
            i,
            key,
            this.dataView,
            this.offset,
            this.parentWidth,
            this.byteWidth,
            length,
            this.path,
          ).toObjectInternal(state);
        }
        return result;
      } finally {
        state.depth--;
        state.activeOffsets.delete(containerOffset);
      }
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
