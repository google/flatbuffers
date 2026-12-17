/*
 * Copyright 2018 Google Inc. All rights reserved.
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
#![allow(clippy::wrong_self_convention)]

use core::mem::size_of;

mod private {
    // Only integer wire representations implement this trait. EndianScalar
    // handles endian conversion, so these byte copies use native order.
    pub trait ScalarBytes: Sized {
        fn read_native(src: &[u8]) -> Self;
        fn write_native(self, dst: &mut [u8]);
    }
}

use private::ScalarBytes;
/// Trait for values that must be stored in little-endian byte order, but
/// might be represented in memory as big-endian. Every type that implements
/// EndianScalar is a valid FlatBuffers scalar value.
///
/// The Rust stdlib does not provide a trait to represent scalars, so this trait
/// serves that purpose, too.
///
/// Note that we do not use the num-traits crate for this, because it provides
/// "too much". For example, num-traits provides i128 support, but that is an
/// invalid FlatBuffers type.
pub trait EndianScalar: Sized + PartialEq + Copy + Clone {
    type Scalar: ScalarBytes;

    fn to_little_endian(self) -> Self::Scalar;

    fn from_little_endian(v: Self::Scalar) -> Self;
}

/// Macro for implementing an endian conversion using the stdlib `to_le` and
/// `from_le` functions. This is used for integer types. It is not used for
/// floats, because the `to_le` and `from_le` are not implemented for them in
/// the stdlib.
macro_rules! impl_endian_scalar {
    ($ty:ident) => {
        impl ScalarBytes for $ty {
            #[inline]
            fn read_native(src: &[u8]) -> Self {
                let mut bytes = [0; size_of::<Self>()];
                bytes.copy_from_slice(&src[..size_of::<Self>()]);
                Self::from_ne_bytes(bytes)
            }

            #[inline]
            fn write_native(self, dst: &mut [u8]) {
                dst[..size_of::<Self>()].copy_from_slice(&self.to_ne_bytes());
            }
        }

        impl EndianScalar for $ty {
            type Scalar = Self;

            #[inline]
            fn to_little_endian(self) -> Self::Scalar {
                Self::to_le(self)
            }
            #[inline]
            fn from_little_endian(v: Self::Scalar) -> Self {
                Self::from_le(v)
            }
        }
    };
}

impl_endian_scalar!(u8);
impl_endian_scalar!(i8);
impl_endian_scalar!(u16);
impl_endian_scalar!(u32);
impl_endian_scalar!(u64);
impl_endian_scalar!(i16);
impl_endian_scalar!(i32);
impl_endian_scalar!(i64);

impl EndianScalar for bool {
    type Scalar = u8;

    fn to_little_endian(self) -> Self::Scalar {
        self as u8
    }

    fn from_little_endian(v: Self::Scalar) -> Self {
        v != 0
    }
}

impl EndianScalar for f32 {
    type Scalar = u32;
    /// Convert f32 from host endian-ness to little-endian.
    #[inline]
    fn to_little_endian(self) -> u32 {
        // Floats and Ints have the same endianness on all supported platforms.
        // <https://doc.rust-lang.org/std/primitive.f32.html#method.from_bits>
        self.to_bits().to_le()
    }
    /// Convert f32 from little-endian to host endian-ness.
    #[inline]
    fn from_little_endian(v: u32) -> Self {
        // Floats and Ints have the same endianness on all supported platforms.
        // <https://doc.rust-lang.org/std/primitive.f32.html#method.from_bits>
        f32::from_bits(u32::from_le(v))
    }
}

impl EndianScalar for f64 {
    type Scalar = u64;

    /// Convert f64 from host endian-ness to little-endian.
    #[inline]
    fn to_little_endian(self) -> u64 {
        // Floats and Ints have the same endianness on all supported platforms.
        // <https://doc.rust-lang.org/std/primitive.f64.html#method.from_bits>
        self.to_bits().to_le()
    }
    /// Convert f64 from little-endian to host endian-ness.
    #[inline]
    fn from_little_endian(v: u64) -> Self {
        // Floats and Ints have the same endianness on all supported platforms.
        // <https://doc.rust-lang.org/std/primitive.f64.html#method.from_bits>
        f64::from_bits(u64::from_le(v))
    }
}

/// Place an EndianScalar into the provided mutable byte slice. Performs
/// endian conversion, if necessary.
/// # Safety
/// Caller must ensure `s.len() >= size_of::<T::Scalar>()`
#[inline]
pub unsafe fn emplace_scalar<T: EndianScalar>(s: &mut [u8], x: T) {
    x.to_little_endian().write_native(s);
}

/// Read an EndianScalar from the provided byte slice at the specified location.
/// Performs endian conversion, if necessary.
/// # Safety
/// Caller must ensure `s.len() >= loc + size_of::<T::Scalar>()`.
#[inline]
pub unsafe fn read_scalar_at<T: EndianScalar>(s: &[u8], loc: usize) -> T {
    T::from_little_endian(T::Scalar::read_native(&s[loc..]))
}

/// Read an EndianScalar from the provided byte slice. Performs endian
/// conversion, if necessary.
/// # Safety
/// Caller must ensure `s.len() >= size_of::<T::Scalar>()`.
#[inline]
pub unsafe fn read_scalar<T: EndianScalar>(s: &[u8]) -> T {
    T::from_little_endian(T::Scalar::read_native(s))
}

#[inline]
pub(crate) fn write_array<T: EndianScalar>(dst: &mut [u8], src: &[T]) {
    let width = size_of::<T::Scalar>();
    let len = src
        .len()
        .checked_mul(width)
        .expect("scalar array length overflow");
    for (item, chunk) in src.iter().zip(dst[..len].chunks_exact_mut(width)) {
        item.to_little_endian().write_native(chunk);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn unaligned_wire_bytes() {
        fn check<T: EndianScalar + core::fmt::Debug>(value: T, bytes: &[u8]) {
            let mut buf = [0xa5; 10];
            let end = 1 + bytes.len();
            // SAFETY: The slices cover the wire representation of each test value.
            unsafe {
                emplace_scalar(&mut buf[1..end], value);
                assert_eq!(&buf[1..end], bytes);
                assert_eq!(read_scalar_at::<T>(&buf[..end], 1), value);
                assert_eq!(read_scalar::<T>(&buf[1..end]), value);
            }
            assert_eq!(buf[0], 0xa5);
            assert_eq!(buf[end], 0xa5);
        }
        check(true, &[1]);
        check(false, &[0]);
        macro_rules! check {
            ($value:expr) => {
                check($value, &$value.to_le_bytes())
            };
        }
        check!(i8::MIN);
        check!(0xabu8);
        check!(i16::MIN);
        check!(0x1234u16);
        check!(i32::MIN);
        check!(0x12345678u32);
        check!(i64::MIN);
        check!(0x0123456789abcdefu64);
        check!(-1.25f32);
        check!(f64::INFINITY);
    }

    #[test]
    fn array_preserves_offset_and_float_bits() {
        let mut buf = [0xa5; 10];
        let values = [f32::from_bits(0x7fc01234), -0.0];
        // SAFETY: Eight bytes are available at offset 1, and zero at the end.
        unsafe {
            crate::emplace_scalar_array(&mut buf, 1, &values);
            crate::emplace_scalar_array::<u64, 0>(&mut buf, 10, &[]);
        }
        assert_eq!(buf, [0xa5, 0x34, 0x12, 0xc0, 0x7f, 0, 0, 0, 0x80, 0xa5]);
    }

    #[test]
    #[should_panic]
    fn short_array_destination_is_rejected() {
        write_array(&mut [0; 3], &[1u16, 2]);
    }

    #[test]
    #[should_panic]
    fn short_scalar_source_is_rejected() {
        u64::read_native(&[0; 7]);
    }

    #[test]
    #[should_panic]
    fn short_scalar_destination_is_rejected() {
        1u32.write_native(&mut [0; 3]);
    }
}
