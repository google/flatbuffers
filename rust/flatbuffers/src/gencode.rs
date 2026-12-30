/*
 * Copyright 2026 Google Inc. All rights reserved.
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

//! Runtime support for generated FlatBuffers code.
//!
//! These items remain re-exported at the crate root for compatibility, but
//! generated code should import them from this module. Application code should
//! prefer the safe `root` APIs and `follow_checked`.

pub use crate::follow::{Follow, FollowStart};
pub use crate::push::{Push, PushAlignment};

use crate::verifier::{Verifiable, Verifier, VerifierOptions};

/// Follows a `T` at `loc` after verifying that `buf` contains a valid `T`
/// there.
///
/// Returns `None` if `loc` is out of bounds or verification fails. On success,
/// the returned value is safe to use like any other value obtained from a
/// verified FlatBuffer.
#[inline]
pub fn follow_checked<'buf, T>(buf: &'buf [u8], loc: usize) -> Option<T::Inner>
where
    T: Follow<'buf> + Verifiable,
{
    let opts = VerifierOptions::default();
    let mut verifier = Verifier::new(&opts, buf);
    if T::run_verifier(&mut verifier, loc).is_err() {
        return None;
    }
    // SAFETY: The verifier above checked that `T` (and everything it
    // transitively refers to) is valid at `loc` within `buf`.
    Some(unsafe { T::follow(buf, loc) })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{ForwardsUOffset, Vector};

    #[test]
    fn follow_checked_rejects_out_of_bounds_locations() {
        let buf = [1u8, 0, 2, 0];
        assert_eq!(follow_checked::<u16>(&buf, 0), Some(1));
        assert_eq!(follow_checked::<u16>(&buf, 2), Some(2));
        assert_eq!(follow_checked::<u16>(&[], 0), None);
        assert_eq!(follow_checked::<u16>(&buf, 3), None);
        assert_eq!(follow_checked::<u16>(&buf, 4), None);
        assert_eq!(follow_checked::<u16>(&buf[..3], 2), None);
        assert_eq!(follow_checked::<u16>(&buf, usize::MAX), None);
    }

    #[test]
    fn follow_checked_rejects_invalid_strings() {
        // Length 2, followed by invalid UTF-8 bytes.
        let invalid_utf8 = [2u8, 0, 0, 0, 0xff, 0xfe, 0];
        assert_eq!(follow_checked::<&str>(&invalid_utf8, 0), None);

        // Missing null terminator.
        let missing_null = [1u8, 0, 0, 0, b'a'];
        assert_eq!(follow_checked::<&str>(&missing_null, 0), None);

        let valid = [1u8, 0, 0, 0, b'a', 0];
        assert_eq!(follow_checked::<&str>(&valid, 0), Some("a"));
    }

    #[test]
    fn follow_checked_follows_offsets_and_vectors() {
        // Root offset to a vector at byte 8: length 2, then [1, 2] as u16s.
        let buf = [
            8u8, 0, 0, 0, // uoffset from 0 to 8
            0, 0, 0, 0, // padding
            2, 0, 0, 0, // vector length
            1, 0, // vector[0]
            2, 0, // vector[1]
        ];
        let vec = follow_checked::<ForwardsUOffset<Vector<u16>>>(&buf, 0).unwrap();
        assert_eq!(vec.len(), 2);
        assert_eq!(vec.get(0), 1);
        assert_eq!(vec.get(1), 2);

        // An offset past the end of the buffer is rejected.
        let bad = [8u8, 0, 0, 0, 0, 0, 0, 0];
        assert!(follow_checked::<ForwardsUOffset<Vector<u16>>>(&bad, 0).is_none());
    }
}
