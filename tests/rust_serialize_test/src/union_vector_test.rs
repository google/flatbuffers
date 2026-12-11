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

use crate::union_vector_serialize_generated::*;
use flatbuffers::{FlatBufferBuilder, InvalidFlatbuffer};

const NUM_VALUES: usize = 6;

fn write_values(
    b: &mut FlatBufferBuilder,
) -> Vec<flatbuffers::TaggedUnionWIPOffset<CharacterUnionTableOffset>> {
    let mulan = Attacker::create(
        b,
        &AttackerArgs {
            sword_attack_damage: 7,
        },
    );
    let rapunzel = b.push(Rapunzel::new(42));
    let belle = b.push(BookReader::new(3));
    let other = b.create_string("other");
    let book_fan = b.push(BookReader::new(4));
    let unused = b.create_string("unused");
    vec![
        Character::tag_as_mu_lan(mulan),
        Character::tag_as_rapunzel(rapunzel),
        Character::tag_as_belle(belle),
        Character::tag_as_other(other),
        Character::tag_as_book_fan(book_fan),
        Character::tag_as_unused(unused),
    ]
}

fn finish(
    b: &mut FlatBufferBuilder,
    characters_type: Option<flatbuffers::WIPOffset<flatbuffers::Vector<Character>>>,
    characters: Option<
        flatbuffers::WIPOffset<
            flatbuffers::Vector<flatbuffers::ForwardsUOffset<CharacterUnionTableOffset>>,
        >,
    >,
) -> Vec<u8> {
    let movie = Movie::create(
        b,
        &MovieArgs {
            characters_type,
            characters,
            ..Default::default()
        },
    );
    finish_movie_buffer(b, movie);
    b.finished_data().to_vec()
}

fn check_values(movie: Movie) {
    assert_eq!(movie.characters().unwrap().len(), NUM_VALUES);
    assert_eq!(movie.characters_type().unwrap().len(), NUM_VALUES);
    assert_eq!(
        movie
            .characters_item_as_mu_lan(0)
            .unwrap()
            .sword_attack_damage(),
        7
    );
    assert_eq!(
        movie.characters_item_as_rapunzel(1).unwrap().hair_length(),
        42
    );
    assert_eq!(movie.characters_item_as_belle(2).unwrap().books_read(), 3);
    assert_eq!(movie.characters_item_as_other(3), Some("other"));
    assert_eq!(
        movie.characters_item_as_book_fan(4).unwrap().books_read(),
        4
    );
    assert_eq!(movie.characters_item_as_unused(5), Some("unused"));
    assert!(movie.characters_item_as_mu_lan(1).is_none());
    assert!(movie.characters_item_as_mu_lan(NUM_VALUES).is_none());
}

fn create_vector_of_unions_roundtrip() {
    let mut b = FlatBufferBuilder::new();
    let values = write_values(&mut b);
    let v = b.create_vector_of_unions(&values);
    let buf = finish(&mut b, Some(v.tags()), Some(v.values_offset()));
    check_values(root_as_movie(&buf).unwrap());
}

fn vector_builder_roundtrip_and_builder_is_reusable() {
    let mut b = FlatBufferBuilder::new();
    let first = write_values(&mut b);
    b.create_vector_of_unions(&first);
    let values = write_values(&mut b);
    b.start_union_vector::<CharacterUnionTableOffset>(values.len());
    for value in values.iter().rev() {
        b.push_union_vector_item(*value);
    }
    let v = b.end_union_vector::<CharacterUnionTableOffset>(values.len());
    let buf = finish(&mut b, Some(v.tags()), Some(v.values_offset()));
    check_values(root_as_movie(&buf).unwrap());

    b.reset();
    let t = HandFan::create(&mut b, &HandFanArgs { length: 5 });
    let mut vb = GadgetVectorBuilder::new(&mut b, 1);
    vb.push_as_hand_fan(t);
    let v = vb.finish();
    assert_eq!(v.tags().value() % 4, 0);
}

fn empty_vector_of_unions() {
    let mut b = FlatBufferBuilder::new();
    let v = b.create_vector_of_unions::<CharacterUnionTableOffset>(&[]);
    let buf = finish(&mut b, Some(v.tags()), Some(v.values_offset()));
    assert_eq!(root_as_movie(&buf).unwrap().characters().unwrap().len(), 0);
}

fn verifier_rejects_count_mismatch() {
    let mut b = FlatBufferBuilder::new();
    let values = write_values(&mut b);
    let v = b.create_vector_of_unions(&values);
    let tags = b.create_vector(&[Character::MuLan]);
    let buf = finish(&mut b, Some(tags), Some(v.values_offset()));
    assert!(matches!(
        root_as_movie(&buf),
        Err(InvalidFlatbuffer::UnionVectorCountMismatch {
            keys_count: 1,
            vals_count: NUM_VALUES,
            ..
        })
    ));
}

fn verifier_rejects_only_one_of_the_vectors() {
    let mut b = FlatBufferBuilder::new();
    let tags = b.create_vector(&[Character::MuLan]);
    let buf = finish(&mut b, Some(tags), None);
    assert!(matches!(
        root_as_movie(&buf),
        Err(InvalidFlatbuffer::InconsistentUnionVector { .. })
    ));
}

fn verifier_checks_each_value_against_its_tag() {
    let mut b = FlatBufferBuilder::new();
    // A string of this length cannot be mistaken for a table.
    let text = b.create_string("not a table");
    let wrong = Character::tag_as_mu_lan(flatbuffers::WIPOffset::new(text.value()));
    let fine = Character::tag_as_other(text);
    // The bad value is not the first one, so every element has to be visited.
    let v = b.create_vector_of_unions(&[fine, wrong]);
    let buf = finish(&mut b, Some(v.tags()), Some(v.values_offset()));
    assert!(root_as_movie(&buf).is_err());
}

fn object_api_roundtrip_including_none() {
    let movie = MovieT {
        main_character: CharacterT::NONE,
        characters: Some(vec![
            CharacterT::MuLan(Box::new(AttackerT {
                sword_attack_damage: 7,
            })),
            CharacterT::NONE,
            CharacterT::Rapunzel(Box::new(RapunzelT { hair_length: 42 })),
            CharacterT::Other(Box::new("other".to_string())),
        ]),
    };
    let mut b = FlatBufferBuilder::new();
    let root = movie.pack(&mut b);
    finish_movie_buffer(&mut b, root);
    let read = root_as_movie(b.finished_data()).unwrap();
    assert_eq!(read.unpack(), movie);
}

fn serialization() {
    let mut builder = flatbuffers::FlatBufferBuilder::new();
    let fan = Attacker::create(
        &mut builder,
        &AttackerArgs {
            sword_attack_damage: 7,
        },
    );
    let other = builder.create_string("other");
    let characters = builder.create_vector_of_unions(&[
        Character::tag_as_mu_lan(fan),
        Character::tag_as_other(other),
    ]);
    let movie = Movie::create(
        &mut builder,
        &MovieArgs {
            characters_type: Some(characters.tags()),
            characters: Some(characters.values_offset()),
            ..Default::default()
        },
    );
    finish_movie_buffer(&mut builder, movie);
    let movie = root_as_movie(builder.finished_data()).unwrap();
    assert_eq!(
        serde_json::to_value(movie).unwrap(),
        serde_json::json!({
            "main_character_type": "NONE",
            "characters_type": ["MuLan", "Other"],
            "characters": [{"sword_attack_damage": 7}, "other"],
        })
    );
}

// CI runs this crate with `cargo run`, so `#[test]` functions would never execute.
pub fn run() {
    create_vector_of_unions_roundtrip();
    vector_builder_roundtrip_and_builder_is_reusable();
    empty_vector_of_unions();
    verifier_rejects_count_mismatch();
    verifier_rejects_only_one_of_the_vectors();
    verifier_checks_each_value_against_its_tag();
    object_api_roundtrip_including_none();
    serialization();
}
