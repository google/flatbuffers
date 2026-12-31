import {fromByteWidth, toByteWidth} from './bit-width-util.js';
import {BitWidth} from './bit-width.js';
import {fromUTF8Array, toUTF8Array} from './flexbuffers-util.js';

export function validateByteRange(
  dataView: DataView,
  offset: number,
  length: number,
): void {
  if (
    !Number.isSafeInteger(offset) ||
    !Number.isSafeInteger(length) ||
    offset < 0 ||
    length < 0 ||
    offset + length > dataView.byteLength
  ) {
    throw new Error(
      `Out of bounds access: offset ${offset}, length ${length}, byteLength ${dataView.byteLength}`,
    );
  }
}

function toSafeNumber(value: number | bigint, label: string): number {
  if (typeof value === 'bigint') {
    if (value < 0n || value > BigInt(Number.MAX_SAFE_INTEGER)) {
      throw new Error(`Unsafe ${label}: ${value}`);
    }
    return Number(value);
  }
  if (!Number.isSafeInteger(value)) {
    throw new Error(`Unsafe ${label}: ${value}`);
  }
  return value;
}

function checkedFromByteWidth(byteWidth: number): BitWidth {
  if (byteWidth !== 1 && byteWidth !== 2 && byteWidth !== 4 && byteWidth !== 8) {
    throw new Error(`Invalid byte width: ${byteWidth}`);
  }
  return fromByteWidth(byteWidth);
}

export function validateOffset(
  dataView: DataView,
  offset: number,
  width: number,
): void {
  const byteWidth = toByteWidth(width);
  if (
    !Number.isSafeInteger(offset) ||
    offset < 0 ||
    offset + byteWidth > dataView.byteLength ||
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
  validateByteRange(dataView, offset, toByteWidth(width));
  if (width < 2) {
    if (width < 1) {
      return dataView.getInt8(offset);
    } else {
      return dataView.getInt16(offset, true);
    }
  } else {
    if (width < 3) {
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
  validateByteRange(dataView, offset, toByteWidth(width));
  if (width < 2) {
    if (width < 1) {
      return dataView.getUint8(offset);
    } else {
      return dataView.getUint16(offset, true);
    }
  } else {
    if (width < 3) {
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

export function readFloat(
  dataView: DataView,
  offset: number,
  width: number,
): number {
  if (width < BitWidth.WIDTH32) {
    throw new Error('Bad width: ' + width);
  }
  validateByteRange(dataView, offset, toByteWidth(width));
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
  const step = toSafeNumber(readUInt(dataView, offset, width), 'indirect step');
  if (step <= 0 || step > offset) {
    throw new Error(`Invalid indirect offset: offset ${offset}, step ${step}`);
  }
  return offset - step;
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
  const bitWidth = checkedFromByteWidth(byteWidth);
  const keysVectorOffset =
    indirect(dataView, offset, parentWidth) - byteWidth * 3;
  validateByteRange(dataView, keysVectorOffset, byteWidth * 2);
  const keysStep = toSafeNumber(
    readUInt(dataView, keysVectorOffset, bitWidth),
    'keys offset',
  );
  if (keysStep <= 0 || keysStep > keysVectorOffset) {
    throw new Error(
      `Invalid keys vector offset: offset ${keysVectorOffset}, step ${keysStep}`,
    );
  }
  const indirectOffset = keysVectorOffset - keysStep;
  const _byteWidth = toSafeNumber(
    readUInt(dataView, keysVectorOffset + byteWidth, bitWidth),
    'keys byteWidth',
  );
  checkedFromByteWidth(_byteWidth);
  validateByteRange(dataView, indirectOffset, length * _byteWidth);
  let low = 0;
  let high = length - 1;
  while (low <= high) {
    const mid = (high + low) >> 1;
    const dif = diffKeys(input, mid, dataView, indirectOffset, _byteWidth);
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
  const keyBitWidth = checkedFromByteWidth(width);
  const keyOffset = offset + index * width;
  const keyStep = toSafeNumber(
    readUInt(dataView, keyOffset, keyBitWidth),
    'key offset',
  );
  if (keyStep <= 0 || keyStep > keyOffset) {
    throw new Error(
      `Invalid key indirect offset: offset ${keyOffset}, step ${keyStep}`,
    );
  }
  const keyIndirectOffset = keyOffset - keyStep;
  validateByteRange(dataView, keyIndirectOffset, input.length + 1);
  for (let i = 0; i < input.length; i++) {
    const dif = input[i] - dataView.getUint8(keyIndirectOffset + i);
    if (dif !== 0) {
      return dif;
    }
  }
  return dataView.getUint8(keyIndirectOffset + input.length) === 0 ? 0 : -1;
}

export function keyForIndex(
  index: number,
  dataView: DataView,
  offset: number,
  parentWidth: number,
  byteWidth: number,
): string {
  const bitWidth = checkedFromByteWidth(byteWidth);
  const keysVectorOffset =
    indirect(dataView, offset, parentWidth) - byteWidth * 3;
  validateByteRange(dataView, keysVectorOffset, byteWidth * 2);
  const keysStep = toSafeNumber(
    readUInt(dataView, keysVectorOffset, bitWidth),
    'keys offset',
  );
  if (keysStep <= 0 || keysStep > keysVectorOffset) {
    throw new Error(
      `Invalid keys vector offset: offset ${keysVectorOffset}, step ${keysStep}`,
    );
  }
  const indirectOffset = keysVectorOffset - keysStep;
  const _byteWidth = toSafeNumber(
    readUInt(dataView, keysVectorOffset + byteWidth, bitWidth),
    'keys byteWidth',
  );
  const keyBitWidth = checkedFromByteWidth(_byteWidth);
  const keyOffset = indirectOffset + index * _byteWidth;
  const keyStep = toSafeNumber(
    readUInt(dataView, keyOffset, keyBitWidth),
    'key offset',
  );
  if (keyStep <= 0 || keyStep > keyOffset) {
    throw new Error(
      `Invalid key indirect offset: offset ${keyOffset}, step ${keyStep}`,
    );
  }
  const keyIndirectOffset = keyOffset - keyStep;
  let length = 0;
  while (
    keyIndirectOffset + length < dataView.byteLength &&
    dataView.getUint8(keyIndirectOffset + length) !== 0
  ) {
    length++;
  }
  if (keyIndirectOffset + length >= dataView.byteLength) {
    throw new Error(
      `Unterminated FlexBuffers key at offset ${keyIndirectOffset}`,
    );
  }
  return fromUTF8Array(
    new Uint8Array(dataView.buffer, dataView.byteOffset + keyIndirectOffset, length),
  );
}
