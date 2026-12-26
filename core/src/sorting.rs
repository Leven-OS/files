// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Czech and natural sorting (ch after h, 2 before 10) and accent-insensitive search
use crate::most::{BasedOn, Entry};
use std::cmp::Ordering;
use unicode_normalization::{char::is_combining_mark, UnicodeNormalization};

/// Key computed once per name, then compared numerically
#[derive(PartialEq, Eq, PartialOrd, Ord)]
pub struct Key {
    main: Vec<u32>,
    diacritics: Vec<u32>,
    is_large: Vec<bool>,
}

const DIGIT: u32 = 0x200_0000;
const LETTERS: u32 = 0x300_0000;

pub fn key(text: &str) -> Key {
    let z: Vec<char> = text.nfd().collect();
    let (mut main, mut diacritics, mut is_large) = (Vec::with_capacity(z.len()), Vec::new(), Vec::with_capacity(z.len()));
    let mut i = 0;
    while i < z.len() {
        let c = z[i];
        i += 1;
        if is_combining_mark(c) {
            diacritics.extend([main.len() as u32, c as u32]);
        } else if c.is_ascii_digit() {
            let beginning = i - 1;
            while i < z.len() && z[i].is_ascii_digit() {
                i += 1;
            }
            let digit = &z[beginning..i];
            let nul = digit.iter().take_while(|c| **c == '0').count().min(digit.len() - 1);
            main.push(DIGIT + (digit.len() - nul) as u32);
            main.extend(digit[nul..].iter().map(|c| DIGIT + *c as u32));
            diacritics.extend([main.len() as u32, nul as u32]);
        } else if c.is_alphabetic() {
            is_large.push(c.is_uppercase());
            let m = c.to_lowercase().next().unwrap_or(c);
            if !m.is_ascii_lowercase() {
                main.push(LETTERS + 0x1000 + m as u32);
                continue;
            }
            let mut font_weight = (m as u32 - 'a' as u32) * 4;
            match z.get(i) {
                Some('\u{30c}') if matches!(m, 'c' | 'r' | 's' | 'z') => { font_weight += 1; i += 1 }
                Some('h' | 'H') if m == 'c' => { font_weight = ('h' as u32 - 'a' as u32) * 4 + 2; is_large.push(z[i] == 'H'); i += 1 }
                _ => {}
            }
            main.push(LETTERS + font_weight);
        } else {
            main.push(c as u32);
        }
    }
    Key { main, diacritics, is_large }
}

pub fn search_key(text: &str) -> String {
    text.nfd().filter(|z| !is_combining_mark(*z)).flat_map(char::to_lowercase).collect()
}

fn suffix(p: &Entry) -> String {
    p.view_display.rsplit_once('.').filter(|(z, _)| !z.is_empty()).map(|(_, k)| k.to_lowercase()).unwrap_or_default()
}

pub fn sort(entries: Vec<Entry>, based_on: BasedOn, descending: bool) -> Vec<Entry> {
    let mut v: Vec<(Key, String, Entry)> = entries.into_iter().map(|p| (key(&p.view_display), if based_on == BasedOn::Kind { suffix(&p) } else { String::new() }, p)).collect();
    v.sort_by(|(ka, da, a), (kb, db, b)| {
        let label = || ka.cmp(kb).then_with(|| a.name.cmp(&b.name));
        let direction = |o: Ordering| if descending { o.reverse() } else { o };
        b.folder.cmp(&a.folder).then_with(|| match based_on {
            BasedOn::Changed => direction(a.changed.cmp(&b.changed)).then_with(label),
            // Folder sizes are unknown, folders stay sorted by name
            BasedOn::Extent if !a.folder => direction(a.extent.cmp(&b.extent)).then_with(label),
            BasedOn::Kind if !a.folder => direction(da.cmp(db)).then_with(label),
            BasedOn::Extent | BasedOn::Kind => label(),
            _ => direction(label()),
        })
    });
    v.into_iter().map(|t| t.2).collect()
}
