import {fromByteWidth, toByteWidth} from './bit-width-util.js';
import {BitWidth} from './bit-width.js';
import {fromUTF8Array, toUTF8Array} from './flexbuffers-util.js';

export function validateBitWidth(width: number): BitWidth {
  if (
    width !== BitWidth.WIDTH8 &&
    width !== BitWidth.WIDTH16 &&
    width !== BitWidth.WIDTH32 &&
    width !== BitWidth.WIDTH64
  ) {
    throw new Error(`Bad bit width: ${width}`);
  }
  return width;
}

export function validateByteWidth(byteWidth: number): BitWidth {
  if (
    byteWidth !== 1 &&
    byteWidth !== 2 &&
    byteWidth !== 4 &&
    byteWidth !== 8
  ) {
    throw new Error(`Bad byte width: ${byteWidth}`);
  }
  return fromByteWidth(byteWidth);
}

export function validateRange(
  dataView: DataView,
  offset: number,
  size: number,
): void {
  if (
    !Number.isSafeInteger(offset) ||
    !Number.isSafeInteger(size) ||
    offset < 0 ||
    size < 0 ||
    offset > dataView.byteLength ||
    size > dataView.byteLength - offset
  ) {
    throw new Error(
      `Out of bounds access: offset=${offset}, size=${size}, byteLength=${dataView.byteLength}`,
    );
  }
}

export function validateOffset(
  dataView: DataView,
  offset: number,
  width: number,
): void {
  const bitWidth = validateBitWidth(width);
  const byteWidth = toByteWidth(bitWidth);
  if (
    !Number.isSafeInteger(offset) ||
    offset < 0 ||
    offset > dataView.byteLength ||
    byteWidth > dataView.byteLength - offset ||
    (offset & (byteWidth - 1)) !== 0
  ) {
    throw new Error('Bad offset: ' + offset + ', width: ' + width);
  }
}

export function readInt(
  dataView: DataView,
  offset: number,
  width: number,
): number | bigint {
  const bitWidth = validateBitWidth(width);
  validateRange(dataView, offset, toByteWidth(bitWidth));
  if (bitWidth < 2) {
    if (bitWidth < 1) {
      return dataView.getInt8(offset);
    } else {
      return dataView.getInt16(offset, true);
    }
  } else {
    if (bitWidth < 3) {
      return dataView.getInt32(offset, true);
    } else {
      if (dataView.setBigInt64 === undefined) {
        return (
          BigInt(dataView.getUint32(offset, true)) +
          (BigInt(dataView.getUint32(offset + 4, true)) << BigInt(32))
        );
      }
      return dataView.getBigInt64(offset, true);
    }
  }
}

export function readUInt(
  dataView: DataView,
  offset: number,
  width: number,
): number | bigint {
  const bitWidth = validateBitWidth(width);
  validateRange(dataView, offset, toByteWidth(bitWidth));
  if (bitWidth < 2) {
    if (bitWidth < 1) {
      return dataView.getUint8(offset);
    } else {
      return dataView.getUint16(offset, true);
    }
  } else {
    if (bitWidth < 3) {
      return dataView.getUint32(offset, true);
    } else {
      if (dataView.getBigUint64 === undefined) {
        return (
          BigInt(dataView.getUint32(offset, true)) +
          (BigInt(dataView.getUint32(offset + 4, true)) << BigInt(32))
        );
      }
      return dataView.getBigUint64(offset, true);
    }
  }
}

export function readSafeUInt(
  dataView: DataView,
  offset: number,
  width: number,
): number {
  const raw = readUInt(dataView, offset, width);
  if (typeof raw === 'bigint') {
    if (raw > BigInt(Number.MAX_SAFE_INTEGER)) {
      throw new Error(`Offset or length exceeds safe integer range: ${raw}`);
    }
    return Number(raw);
  }
  return raw;
}

export function readFloat(
  dataView: DataView,
  offset: number,
  width: number,
): number {
  if (width !== BitWidth.WIDTH32 && width !== BitWidth.WIDTH64) {
    throw new Error('Bad width: ' + width);
  }
  validateRange(dataView, offset, toByteWidth(width));
  if (width === BitWidth.WIDTH32) {
    return dataView.getFloat32(offset, true);
  }
  return dataView.getFloat64(offset, true);
}

export function indirect(
  dataView: DataView,
  offset: number,
  width: number,
): number {
  const step = readSafeUInt(dataView, offset, width);
  if (step > offset) {
    throw new Error(`Bad indirect offset: ${step} at position ${offset}`);
  }
  return offset - step;
}

export interface MapKeysInfo {
  offset: number;
  byteWidth: number;
  bitWidth: BitWidth;
  length: number;
}

export function resolveMapKeys(
  dataView: DataView,
  offset: number,
  parentWidth: number,
  byteWidth: number,
  expectedLength?: number,
): MapKeysInfo {
  const bitWidth = validateByteWidth(byteWidth);
  const mapOffset = indirect(dataView, offset, parentWidth);
  const prefixSize = byteWidth * 3;
  if (mapOffset < prefixSize) {
    throw new Error(`Invalid map prefix at offset ${mapOffset}`);
  }
  const keysVectorOffset = mapOffset - prefixSize;
  const keysOffset = indirect(dataView, keysVectorOffset, bitWidth);
  const keysByteWidth = readSafeUInt(
    dataView,
    keysVectorOffset + byteWidth,
    bitWidth,
  );
  const keysBitWidth = validateByteWidth(keysByteWidth);
  if (keysOffset < keysByteWidth) {
    throw new Error(`Invalid map keys length prefix at offset ${keysOffset}`);
  }
  const keysLength = readSafeUInt(
    dataView,
    keysOffset - keysByteWidth,
    keysBitWidth,
  );
  if (expectedLength !== undefined && keysLength !== expectedLength) {
    throw new Error(
      `Map keys length (${keysLength}) does not match values length (${expectedLength})`,
    );
  }
  const maxKeys = Math.floor(
    (dataView.byteLength - keysOffset) / keysByteWidth,
  );
  if (keysLength > maxKeys) {
    throw new Error(
      `Map keys vector length (${keysLength}) exceeds buffer bounds`,
    );
  }
  return {
    offset: keysOffset,
    byteWidth: keysByteWidth,
    bitWidth: keysBitWidth,
    length: keysLength,
  };
}

export function keyIndex(
  key: string,
  dataView: DataView,
  offset: number,
  parentWidth: number,
  byteWidth: number,
  length: number,
): number | null {
  const input = toUTF8Array(key);
  const keys = resolveMapKeys(
    dataView,
    offset,
    parentWidth,
    byteWidth,
    length,
  );
  let low = 0;
  let high = keys.length - 1;
  while (low <= high) {
    const mid = low + Math.floor((high - low) / 2);
    const dif = diffKeys(input, mid, dataView, keys.offset, keys.byteWidth);
    if (dif === 0) return mid;
    if (dif < 0) {
      high = mid - 1;
    } else {
      low = mid + 1;
    }
  }
  return null;
}

export function diffKeys(
  input: Uint8Array,
  index: number,
  dataView: DataView,
  offset: number,
  width: number,
): number {
  const bitWidth = validateByteWidth(width);
  if (
    !Number.isSafeInteger(offset) ||
    offset < 0 ||
    offset > dataView.byteLength ||
    !Number.isSafeInteger(index) ||
    index < 0 ||
    index >= Math.floor((dataView.byteLength - offset) / width)
  ) {
    throw new Error(`Invalid key index: ${index}`);
  }
  const keyOffset = offset + index * width;
  const keyIndirectOffset = indirect(dataView, keyOffset, bitWidth);
  for (let i = 0; i < input.length; i++) {
    if (keyIndirectOffset + i >= dataView.byteLength) {
      throw new Error(`Unterminated map key at offset ${keyIndirectOffset}`);
    }
    const byte = dataView.getUint8(keyIndirectOffset + i);
    if (byte === 0) {
      return 1;
    }
    const dif = input[i] - byte;
    if (dif !== 0) {
      return dif;
    }
  }
  if (keyIndirectOffset + input.length >= dataView.byteLength) {
    throw new Error(`Unterminated map key at offset ${keyIndirectOffset}`);
  }
  return dataView.getUint8(keyIndirectOffset + input.length) === 0 ? 0 : -1;
}

export function keyForIndexFromKeys(
  index: number,
  dataView: DataView,
  keys: MapKeysInfo,
): string {
  if (!Number.isSafeInteger(index) || index < 0 || index >= keys.length) {
    throw new Error(
      `Map key index ${index} out of bounds for length ${keys.length}`,
    );
  }
  const keyOffset = keys.offset + index * keys.byteWidth;
  const keyIndirectOffset = indirect(dataView, keyOffset, keys.bitWidth);
  let length = 0;
  while (
    keyIndirectOffset + length < dataView.byteLength &&
    dataView.getUint8(keyIndirectOffset + length) !== 0
  ) {
    length++;
  }
  if (keyIndirectOffset + length >= dataView.byteLength) {
    throw new Error(`Unterminated map key at offset ${keyIndirectOffset}`);
  }
  return fromUTF8Array(
    new Uint8Array(
      dataView.buffer,
      dataView.byteOffset + keyIndirectOffset,
      length,
    ),
  );
}

export function keyForIndex(
  index: number,
  dataView: DataView,
  offset: number,
  parentWidth: number,
  byteWidth: number,
): string {
  const keys = resolveMapKeys(dataView, offset, parentWidth, byteWidth);
  return keyForIndexFromKeys(index, dataView, keys);
}
