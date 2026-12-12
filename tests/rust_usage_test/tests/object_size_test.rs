// Test object-size checks against normal generated data and an unchanged
// cross-language fixture, plus verifier-only rejection of inconsistent metadata.
#[allow(dead_code, unused_imports, clippy::all)]
#[path = "../../monster_test/mod.rs"]
mod generated;

use flatbuffers::{
    root_with_object_size_check, root_with_opts, size_prefixed_root_with_object_size_check,
    size_prefixed_root_with_opts, FlatBufferBuilder, InvalidFlatbuffer, Verifiable, Verifier,
    VerifierOptions,
};
use generated::my_game::example::{finish_size_prefixed_monster_buffer, Monster, MonsterArgs};

const GOLD: &[u8] = include_bytes!("../../monsterdata_test.mon");

#[test]
fn canonical_monster_in_both_modes() {
    let opts = VerifierOptions::default();
    let relaxed = root_with_opts::<Monster>(&opts, GOLD).unwrap();
    let strict = root_with_object_size_check::<Monster>(&opts, GOLD).unwrap();
    assert_eq!(strict.name(), "MyMonster");
    assert_eq!(strict.hp(), relaxed.hp());
    assert_eq!(strict.pos().unwrap().x(), 1.0);
    assert_eq!(strict.inventory().unwrap().len(), 5);
    assert_eq!(strict.test_as_monster().unwrap().name(), "Fred");
}

#[test]
fn size_prefixed_monster_in_both_modes() {
    let mut b = FlatBufferBuilder::new();
    let name = b.create_string("Review");
    let m = Monster::create(
        &mut b,
        &MonsterArgs {
            name: Some(name),
            ..Default::default()
        },
    );
    finish_size_prefixed_monster_buffer(&mut b, m);
    let opts = VerifierOptions::default();
    let wire = b.finished_data();
    assert_eq!(
        size_prefixed_root_with_opts::<Monster>(&opts, wire)
            .unwrap()
            .name(),
        "Review"
    );
    assert_eq!(
        size_prefixed_root_with_object_size_check::<Monster>(&opts, wire)
            .unwrap()
            .name(),
        "Review"
    );
}

#[test]
fn exact_end_and_oversized_requests() {
    let opts = VerifierOptions::default();
    let monster = root_with_object_size_check::<Monster>(&opts, GOLD).unwrap();
    let vt = monster._tab.vtable();
    let remaining = vt.object_inline_num_bytes() - usize::from(vt.get(Monster::VT_HP));
    let mut v = Verifier::new(&opts, GOLD).with_object_size_check();
    let mut table = v.visit_table(monster._tab.loc()).unwrap();
    assert!(table
        .deref_with_size(Monster::VT_HP, remaining)
        .unwrap()
        .is_some());
    assert!(table
        .deref_with_size(Monster::VT_HP, remaining + 1)
        .is_err());
    assert!(table.deref_with_size(Monster::VT_HP, usize::MAX).is_err());
    // Unknown optional field, outside this schema's vtable.
    assert_eq!(table.deref_with_size(0xfffe, 8).unwrap(), None);
}

#[test]
fn typed_visit_uses_wire_width_before_running_field_verifier() {
    struct WideRequest;
    impl Verifiable for WideRequest {
        fn inline_size() -> usize {
            usize::MAX
        }
        fn run_verifier(_: &mut Verifier, _: usize) -> Result<(), InvalidFlatbuffer> {
            panic!("must reject the requested width before inspecting a value")
        }
    }
    let opts = VerifierOptions::default();
    let monster = root_with_object_size_check::<Monster>(&opts, GOLD).unwrap();
    let mut v = Verifier::new(&opts, GOLD).with_object_size_check();
    let t = v.visit_table(monster._tab.loc()).unwrap();
    assert!(matches!(
        t.visit_field::<WideRequest>("hp", Monster::VT_HP, true),
        Err(InvalidFlatbuffer::RangeOutOfBounds { .. })
    ));
}

#[test]
fn same_apparent_size_budget_for_valid_data() {
    // Determine the minimum budget for the old public entry point and verify
    // strict mode neither charges for these checks nor skips existing charges.
    let mut lo = 0;
    let mut hi = VerifierOptions::default().max_apparent_size;
    while lo < hi {
        let mid = lo + (hi - lo) / 2;
        let opts = VerifierOptions {
            max_apparent_size: mid,
            ..Default::default()
        };
        if root_with_opts::<Monster>(&opts, GOLD).is_ok() {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    let mut opts = VerifierOptions {
        max_apparent_size: lo,
        ..Default::default()
    };
    assert!(root_with_object_size_check::<Monster>(&opts, GOLD).is_ok());
    opts.max_apparent_size -= 1;
    assert!(matches!(
        root_with_object_size_check::<Monster>(&opts, GOLD),
        Err(InvalidFlatbuffer::ApparentSizeTooLarge)
    ));
}

fn assert_evolved_field_present(monster: Monster<'_>) {
    let vtable = monster._tab.vtable();
    let field_offset = usize::from(vtable.get(128));
    assert!(field_offset > 0);
    assert!(field_offset + 8 <= vtable.object_inline_num_bytes());
}

fn evolved_monster(size_prefixed: bool) -> Vec<u8> {
    let mut b = FlatBufferBuilder::new();
    let name = b.create_string("Evolved");
    let start = b.start_table();
    // Model a schema evolution: the older generated schema ends at vtable
    // offset 126, while a newer table appends an unknown inline u64.
    b.push_slot_always(128, 7u64);
    b.push_slot_always(Monster::VT_NAME, name);
    let root = b.end_table(start);
    if size_prefixed {
        b.finish_size_prefixed(root, None);
    } else {
        b.finish(root, None);
    }
    b.finished_data().to_vec()
}

#[test]
fn old_reader_accepts_valid_evolved_unprefixed_table() {
    let wire = evolved_monster(false);
    let opts = VerifierOptions::default();
    assert_eq!(
        root_with_opts::<Monster>(&opts, &wire).unwrap().name(),
        "Evolved"
    );
    let strict = root_with_object_size_check::<Monster>(&opts, &wire).unwrap();
    assert_eq!(strict.name(), "Evolved");
    assert_evolved_field_present(strict);
}

#[test]
fn old_reader_accepts_valid_evolved_size_prefixed_table() {
    let wire = evolved_monster(true);
    let opts = VerifierOptions::default();
    assert_eq!(
        size_prefixed_root_with_opts::<Monster>(&opts, &wire)
            .unwrap()
            .name(),
        "Evolved"
    );
    let strict = size_prefixed_root_with_object_size_check::<Monster>(&opts, &wire).unwrap();
    assert_eq!(strict.name(), "Evolved");
    assert_evolved_field_present(strict);
}

#[test]
fn strict_roots_reject_underdeclared_inline_extent() {
    let opts = VerifierOptions::default();
    for size_prefixed in [false, true] {
        // Start from builder-produced data and change only the declared table
        // extent. This test invokes verified roots only, never unchecked reads.
        let mut wire = evolved_monster(size_prefixed);
        let vtable_start = {
            let monster = if size_prefixed {
                size_prefixed_root_with_opts::<Monster>(&opts, &wire).unwrap()
            } else {
                root_with_opts::<Monster>(&opts, &wire).unwrap()
            };
            let vtable = monster._tab.vtable();
            assert!(usize::from(vtable.get(Monster::VT_NAME)) >= 4);
            assert!(vtable.object_inline_num_bytes() > 4);
            vtable.as_bytes().as_ptr() as usize - wire.as_ptr() as usize
        };
        wire[vtable_start + 2..vtable_start + 4].copy_from_slice(&4u16.to_le_bytes());

        // The ordinary verifier checks physical buffer bounds but not this
        // metadata invariant. The opt-in verifier rejects it.
        if size_prefixed {
            assert!(size_prefixed_root_with_opts::<Monster>(&opts, &wire).is_ok());
            assert!(matches!(
                size_prefixed_root_with_object_size_check::<Monster>(&opts, &wire),
                Err(InvalidFlatbuffer::RangeOutOfBounds { .. })
            ));
        } else {
            assert!(root_with_opts::<Monster>(&opts, &wire).is_ok());
            assert!(matches!(
                root_with_object_size_check::<Monster>(&opts, &wire),
                Err(InvalidFlatbuffer::RangeOutOfBounds { .. })
            ));
        }
    }
}
