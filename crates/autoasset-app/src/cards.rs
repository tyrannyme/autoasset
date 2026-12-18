//! Packs as the home screen and kind pages show them: a few sample thumbnails, a waveform, or a
//! line of text in the pack's own font.

use crate::library::{AssetSummary, Library, PackSummary};
use crate::{fonts, theme, thumbs, ui};
use autoasset_core::query::AssetQuery;
use gpui_kit::assets::IconName;
use gpui_kit::prelude::*;
use gpui_kit::*;
use std::collections::HashSet;
use std::sync::Arc;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum UiKind {
    Model,
    Image,
    Sound,
    Music,
    Font,
}

impl UiKind {
    pub const ALL: [UiKind; 5] = [
        UiKind::Model,
        UiKind::Image,
        UiKind::Sound,
        UiKind::Music,
        UiKind::Font,
    ];

    pub fn label(self) -> &'static str {
        match self {
            UiKind::Model => "3D",
            UiKind::Image => "2D",
            UiKind::Sound => "Sound",
            UiKind::Music => "Music",
            UiKind::Font => "Fonts",
        }
    }

    pub fn icon(self) -> IconName {
        match self {
            UiKind::Model => IconName::Box,
            UiKind::Image => IconName::Image,
            UiKind::Sound => IconName::Volume2,
            UiKind::Music => IconName::Music,
            UiKind::Font => IconName::Type,
        }
    }

    /// The core's kind name.
    pub fn core(self) -> &'static str {
        match self {
            UiKind::Model => "model",
            UiKind::Image => "image",
            UiKind::Sound | UiKind::Music => "audio",
            UiKind::Font => "font",
        }
    }

    pub fn noun(self, n: i64) -> String {
        let (one, many) = match self {
            UiKind::Model => ("model", "models"),
            UiKind::Image => ("image", "images"),
            UiKind::Sound => ("sound", "sounds"),
            UiKind::Music => ("track", "tracks"),
            UiKind::Font => ("font", "fonts"),
        };
        format!("{} {}", ui::count(n), if n == 1 { one } else { many })
    }

    pub fn is_audio(self) -> bool {
        matches!(self, UiKind::Sound | UiKind::Music)
    }

    /// What a pack mostly holds. Fonts win when they're a tenth of the pack: a font pack's
    /// preview pictures shouldn't make it a 2D pack.
    pub fn of(p: &PackSummary, music: &HashSet<String>) -> UiKind {
        let c = &p.counts;
        if c.font > 0 && c.font * 10 >= p.assets.max(1) {
            return UiKind::Font;
        }
        let best = [
            (c.model, UiKind::Model),
            (c.image, UiKind::Image),
            (c.audio, UiKind::Sound),
            (c.font, UiKind::Font),
        ]
        .into_iter()
        .max_by_key(|(n, _)| *n)
        .map(|(_, k)| k)
        .unwrap_or(UiKind::Image);
        if best == UiKind::Sound && music.contains(&p.id) {
            UiKind::Music
        } else {
            best
        }
    }

    /// Whether a pack shows up under this kind: it's what the pack mostly holds, or a quarter of it.
    pub fn holds(self, p: &PackSummary, music: &HashSet<String>) -> bool {
        let n = self.count_in(p);
        if n == 0 {
            return false;
        }
        if self.is_audio() && (self == UiKind::Music) != music.contains(&p.id) {
            return false;
        }
        UiKind::of(p, music) == self
            || n * 4 >= p.assets.max(1)
            || (self == UiKind::Font && n * 10 >= p.assets.max(1))
    }

    pub fn count_in(self, p: &PackSummary) -> i64 {
        match self {
            UiKind::Model => p.counts.model,
            UiKind::Image => p.counts.image,
            UiKind::Sound | UiKind::Music => p.counts.audio,
            UiKind::Font => p.counts.font,
        }
    }
}

#[derive(Clone)]
pub struct PackCard {
    pub pack: PackSummary,
    pub kind: UiKind,
    /// Thumbnail hashes of sample assets.
    pub tiles: Vec<String>,
    /// The first few tracks, for sound and music packs.
    pub tracks: Vec<AssetSummary>,
    /// A font asset from the pack, drawn in its own typeface.
    pub font: Option<String>,
}

impl PackCard {
    /// Fetch what the card shows. Blocking: run it on a background thread.
    pub fn load(lib: &dyn Library, pack: PackSummary, kind: UiKind) -> PackCard {
        let mut card = PackCard {
            kind,
            tiles: Vec::new(),
            tracks: Vec::new(),
            font: None,
            pack,
        };
        match kind {
            UiKind::Model | UiKind::Image => {
                if let Ok(Some(full)) = lib.pack(&card.pack.id) {
                    card.tiles = full
                        .sample_assets
                        .iter()
                        .filter(|s| s.kind == kind.core())
                        .filter_map(|s| s.thumb.clone())
                        .collect();
                }
                if card.tiles.len() < 6 {
                    let q = AssetQuery {
                        pack: Some(card.pack.id.clone()),
                        kind: Some(kind.core().into()),
                        limit: Some(12),
                        ..Default::default()
                    };
                    if let Ok(page) = lib.assets(&q) {
                        for a in page.items {
                            if let Some(t) = a.thumb
                                && !card.tiles.contains(&t)
                            {
                                card.tiles.push(t);
                            }
                        }
                    }
                }
                if card.tiles.is_empty()
                    && let Some(p) = &card.pack.preview
                {
                    card.tiles.push(p.clone());
                }
                card.tiles.truncate(6);
            }
            UiKind::Sound | UiKind::Music => {
                let q = AssetQuery {
                    pack: Some(card.pack.id.clone()),
                    kind: Some("audio".into()),
                    limit: Some(3),
                    ..Default::default()
                };
                card.tracks = lib.assets(&q).map(|p| p.items).unwrap_or_default();
            }
            UiKind::Font => {
                let q = AssetQuery {
                    pack: Some(card.pack.id.clone()),
                    kind: Some("font".into()),
                    limit: Some(1),
                    ..Default::default()
                };
                card.font = lib
                    .assets(&q)
                    .ok()
                    .and_then(|p| p.items.into_iter().next())
                    .map(|a| a.id);
            }
        }
        card
    }

    pub fn count_line(&self) -> String {
        self.kind.noun(self.kind.count_in(&self.pack))
    }
}

/// A thumbnail, or an empty tile while it loads.
pub fn thumb(hex: Option<&str>, size: f32, cx: &mut App) -> AnyElement {
    match hex.and_then(|h| thumbs::get(h, cx)) {
        Some(img) => img_el(img)
            .size(px(size))
            .object_fit(ObjectFit::Contain)
            .into_any_element(),
        None => div().size(px(size)).into_any_element(),
    }
}

pub fn img_el(img: Arc<RenderImage>) -> Img {
    gpui_kit::img(ImageSource::Render(img))
}

/// The tile grid for a visual pack: `cols` × `rows` cells of `px_size` images.
pub fn tiles(card: &PackCard, cols: usize, rows: usize, px_size: f32, cx: &mut App) -> Div {
    let mut grid = div().size_full().flex().flex_col().gap(px(1.));
    for r in 0..rows {
        let mut row = div().flex().flex_1().gap(px(1.));
        for c in 0..cols {
            let t = card.tiles.get(r * cols + c).map(|s| s.as_str());
            row = row.child(
                div()
                    .flex_1()
                    .h_full()
                    .flex()
                    .items_center()
                    .justify_center()
                    .overflow_hidden()
                    .child(thumb(t, px_size, cx)),
            );
        }
        grid = grid.child(row);
    }
    grid
}

/// A waveform thumbnail stretched to fill its box.
pub fn wave(hex: Option<&str>, h: f32, cx: &mut App) -> AnyElement {
    let el = match hex.and_then(|x| thumbs::wave(x, cx)) {
        Some(img) => img_el(img)
            .w_full()
            .h(px(h))
            .object_fit(ObjectFit::Fill)
            .opacity(0.9)
            .into_any_element(),
        None => div()
            .w_full()
            .h(px(1.))
            .bg(theme::line())
            .into_any_element(),
    };
    div()
        .w_full()
        .h(px(h))
        .flex()
        .items_center()
        .overflow_hidden()
        .child(el)
        .into_any_element()
}

pub fn play_dot(size: f32, playing: bool) -> Div {
    div()
        .flex_none()
        .size(px(size))
        .rounded_full()
        .bg(theme::bg())
        .border_1()
        .border_color(theme::line())
        .flex()
        .items_center()
        .justify_center()
        .child(ui::icon(
            if playing {
                IconName::Pause
            } else {
                IconName::Play
            },
            size * 0.45,
            theme::text(),
        ))
}

/// A line of sample text in the pack's font, or the pack name in the UI font while it loads.
pub fn font_sample(font_asset: Option<&str>, size: f32, text: &str, cx: &mut App) -> Div {
    let d = div()
        .whitespace_nowrap()
        .overflow_hidden()
        .text_size(px(size))
        .line_height(px(size * 1.15))
        .child(text.to_string());
    match font_asset.and_then(|a| fonts::family(a, cx)) {
        Some(f) => d.font_family(f),
        None => d.text_color(theme::faint()),
    }
}
