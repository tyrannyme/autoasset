//! A grid of assets with an inspector beside it: the pack page, search results and shortlists
//! all use it. The grid is virtualized by rows, so a pack of 20,000 sprites scrolls like one of 20.

use crate::app::AppView;
use crate::cards::{self, UiKind};
use crate::library::AssetSummary;
use crate::{drag, theme, thumbs, ui};
use gpui_kit::assets::IconName;
use gpui_kit::prelude::*;
use gpui_kit::*;
use std::collections::HashMap;

pub const GAP: f32 = 10.;
const LABEL_H: f32 = 21.;
const TILE: f32 = 112.;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Sort {
    Name,
    Size,
}

pub struct Chip {
    pub label: SharedString,
    pub count: usize,
}

pub struct AssetGrid {
    /// What the catalog's own order is called: by name in a pack, by relevance in search.
    pub natural: &'static str,
    pub assets: Vec<AssetSummary>,
    pub total: Option<usize>,
    pub done: bool,
    /// Chip index per asset; chip 0 is "All".
    groups: Vec<usize>,
    pub chips: Vec<Chip>,
    pub chip: usize,
    pub filter: String,
    pub sort: Sort,
    /// Indexes into `assets`, in display order.
    pub visible: Vec<usize>,
    /// Index into `assets`.
    pub selected: Option<usize>,
    pub scroll: UniformListScrollHandle,
    pub cols: usize,
    pub tile: f32,
}

impl AssetGrid {
    pub fn new() -> Self {
        Self {
            assets: Vec::new(),
            total: None,
            done: false,
            groups: Vec::new(),
            chips: Vec::new(),
            chip: 0,
            filter: String::new(),
            sort: Sort::Name,
            natural: "Name",
            visible: Vec::new(),
            selected: None,
            scroll: UniformListScrollHandle::new(),
            cols: 7,
            tile: TILE,
        }
    }

    pub fn extend(&mut self, items: Vec<AssetSummary>, total: Option<i64>, done: bool) {
        if let Some(t) = total {
            self.total = Some(t as usize);
        }
        self.assets.extend(items);
        self.done = done;
        if done {
            self.make_chips();
        }
        self.refilter();
        if self.selected.is_none() {
            self.selected = self.visible.first().copied();
        }
    }

    pub fn selected(&self) -> Option<&AssetSummary> {
        self.selected.and_then(|i| self.assets.get(i))
    }

    /// Chips split a pack the way its files are organized: by kind when it mixes kinds, else
    /// by folder, else by the first word of the names (`debris-bolt`, `debris-door`).
    fn make_chips(&mut self) {
        let keys: Vec<Vec<String>> = vec![
            self.assets
                .iter()
                .map(|a| kind_label(&a.kind).to_string())
                .collect(),
            self.assets.iter().map(|a| folder_key(&a.path)).collect(),
            self.assets.iter().map(|a| first_word(&a.name)).collect(),
        ];
        self.chips = vec![Chip {
            label: "All".into(),
            count: self.assets.len(),
        }];
        self.groups = vec![0; self.assets.len()];
        for k in keys {
            let mut counts: HashMap<&str, usize> = HashMap::new();
            for s in &k {
                if !s.is_empty() {
                    *counts.entry(s.as_str()).or_default() += 1;
                }
            }
            let mut big: Vec<(&str, usize)> = counts.into_iter().filter(|(_, n)| *n >= 3).collect();
            if big.len() < 2 || big.len() > 30 {
                continue;
            }
            // Most of the pack should fall into some chip, or the split isn't telling much.
            let covered: usize = big.iter().map(|b| b.1).sum();
            if covered * 2 < self.assets.len() {
                continue;
            }
            big.sort_by(|a, b| b.1.cmp(&a.1).then(a.0.cmp(b.0)));
            big.truncate(8);
            let index: HashMap<&str, usize> =
                big.iter().enumerate().map(|(i, b)| (b.0, i + 1)).collect();
            for (i, s) in k.iter().enumerate() {
                self.groups[i] = index.get(s.as_str()).copied().unwrap_or(0);
            }
            self.chips.extend(big.into_iter().map(|(l, n)| Chip {
                label: capitalize(l).into(),
                count: n,
            }));
            break;
        }
        if self.chip >= self.chips.len() {
            self.chip = 0;
        }
    }

    pub fn refilter(&mut self) {
        let f = self.filter.to_lowercase();
        let mut v: Vec<usize> = (0..self.assets.len())
            .filter(|&i| self.chip == 0 || self.groups.get(i) == Some(&self.chip))
            .filter(|&i| f.is_empty() || self.assets[i].name.to_lowercase().contains(&f))
            .collect();
        if self.sort == Sort::Size {
            v.sort_by_key(|&i| std::cmp::Reverse(self.assets[i].bytes));
        }
        self.visible = v;
    }

    /// Move the selection by `dx` tiles and `dy` rows, scrolling it into view.
    pub fn step(&mut self, dx: isize, dy: isize) -> Option<&AssetSummary> {
        if self.visible.is_empty() {
            return None;
        }
        let pos = self
            .selected
            .and_then(|s| self.visible.iter().position(|&v| v == s))
            .unwrap_or(0) as isize;
        let next =
            (pos + dx + dy * self.cols as isize).clamp(0, self.visible.len() as isize - 1) as usize;
        self.selected = Some(self.visible[next]);
        self.scroll
            .scroll_to_item(next / self.cols.max(1), ScrollStrategy::Nearest);
        self.selected()
    }

    pub fn row_h(&self) -> f32 {
        self.tile + 5. + LABEL_H + GAP
    }
}

fn kind_label(k: &str) -> &'static str {
    match k {
        "model" => "Models",
        "image" => "Images",
        "audio" => "Sounds",
        "font" => "Fonts",
        "video" => "Videos",
        _ => "Other",
    }
}

/// The nearest folder that says something about the asset, skipping format and role folders.
fn folder_key(path: &str) -> String {
    const GENERIC: &[&str] = &[
        "models",
        "model",
        "glb",
        "gltf",
        "fbx",
        "obj",
        "glb format",
        "gltf format",
        "fbx format",
        "obj format",
        "png",
        "png format",
        "jpg",
        "svg",
        "vector",
        "textures",
        "texture",
        "sprites",
        "sprite",
        "files",
        "assets",
        "art",
        "sounds",
        "sound",
        "audio",
        "wav",
        "ogg",
        "mp3",
        "fonts",
        "font",
        "1x",
        "2x",
        "4x",
        "default",
        "source",
        "export",
        "exports",
        "preview",
        "previews",
        "tiles",
        "individual",
        "separate",
        "spritesheet",
        "spritesheets",
        "sheets",
        "png files",
        "ogg files",
        "wav files",
    ];
    let mut parts: Vec<&str> = path.split('/').collect();
    parts.pop();
    parts
        .iter()
        .rev()
        .find(|p| {
            let l = p.to_lowercase();
            !GENERIC.contains(&l.as_str()) && !is_size(&l) && !l.ends_with(".zip!")
        })
        .map(|s| s.to_lowercase())
        .unwrap_or_default()
}

fn is_size(s: &str) -> bool {
    let s = s.trim_end_matches("px");
    let mut it = s.split('x');
    match (it.next(), it.next(), it.next()) {
        (Some(a), b, None) => {
            a.parse::<u32>().is_ok() && b.is_none_or(|b| b.parse::<u32>().is_ok())
        }
        _ => false,
    }
}

fn first_word(name: &str) -> String {
    name.split([' ', '-', '_'])
        .next()
        .unwrap_or("")
        .to_lowercase()
}

fn capitalize(s: &str) -> String {
    let mut c = s.chars();
    match c.next() {
        Some(f) => f.to_uppercase().chain(c).collect(),
        None => String::new(),
    }
}

/// The chip row, with the sort toggle at its end.
pub fn toolbar(app: &mut AppView, cx: &mut Context<AppView>) -> Div {
    let Some(g) = app.grid.as_ref() else {
        return div();
    };
    let mut chips = div().flex().gap(px(6.)).flex_wrap();
    if g.chips.len() > 1 {
        for (i, c) in g.chips.iter().enumerate() {
            let on = i == g.chip;
            chips = chips.child(
                div()
                    .id(("chip", i))
                    .flex()
                    .gap(px(6.))
                    .items_center()
                    .h(px(26.))
                    .px(px(10.))
                    .rounded(px(13.))
                    .border_1()
                    .text_size(px(12.5))
                    .cursor_pointer()
                    .map(|d| {
                        if on {
                            d.bg(theme::sel())
                                .border_color(theme::sel())
                                .text_color(theme::btn_text())
                        } else {
                            d.border_color(theme::line())
                                .text_color(theme::mute())
                                .hover(|s| s.bg(theme::hover()))
                        }
                    })
                    .child(c.label.clone())
                    .child(
                        div()
                            .text_size(px(11.5))
                            .opacity(if on { 0.65 } else { 1. })
                            .child(ui::count(c.count as i64)),
                    )
                    .on_click(cx.listener(move |this, _, _, cx| {
                        if let Some(g) = this.grid.as_mut() {
                            g.chip = i;
                            g.refilter();
                            g.selected = g.visible.first().copied();
                        }
                        cx.notify();
                    })),
            );
        }
    }
    let sort = match g.sort {
        Sort::Name => g.natural,
        Sort::Size => "Size",
    };
    div()
        .flex()
        .items_center()
        .justify_between()
        .px(px(24.))
        .pb(px(10.))
        .border_b_1()
        .border_color(theme::line2())
        .child(chips)
        .child(
            div()
                .id("sort")
                .flex()
                .items_center()
                .gap(px(6.))
                .h(px(26.))
                .px(px(8.))
                .rounded(px(6.))
                .text_size(px(12.5))
                .text_color(theme::mute())
                .cursor_pointer()
                .hover(|s| s.bg(theme::hover()))
                .child(ui::icon(IconName::ArrowDownUp, 14., theme::mute()))
                .child(sort)
                .on_click(cx.listener(|this, _, _, cx| {
                    if let Some(g) = this.grid.as_mut() {
                        g.sort = if g.sort == Sort::Name {
                            Sort::Size
                        } else {
                            Sort::Name
                        };
                        g.refilter();
                    }
                    cx.notify();
                })),
        )
}

/// The tiles. `width` is the space the grid gets.
pub fn grid(app: &mut AppView, width: f32, cx: &mut Context<AppView>) -> AnyElement {
    let Some(g) = app.grid.as_mut() else {
        return div().into_any_element();
    };
    let inner = width - 24. - 16.;
    g.cols = (((inner + GAP) / (TILE + GAP)).floor() as usize).max(2);
    g.tile = ((inner - GAP * (g.cols - 1) as f32) / g.cols as f32).floor();
    if g.visible.is_empty() {
        let msg = if g.done {
            "Nothing here."
        } else {
            "Loading…"
        };
        return div()
            .flex_1()
            .p(px(24.))
            .child(ui::note(msg))
            .into_any_element();
    }
    let rows = g.visible.len().div_ceil(g.cols);
    let row_h = g.row_h();
    uniform_list(
        "assets",
        rows,
        cx.processor(
            move |this: &mut AppView, range: std::ops::Range<usize>, _window, cx| {
                let mut out = Vec::with_capacity(range.len());
                for r in range {
                    let Some(g) = this.grid.as_ref() else { break };
                    let (cols, tile) = (g.cols, g.tile);
                    let ids: Vec<usize> = g
                        .visible
                        .iter()
                        .skip(r * cols)
                        .take(cols)
                        .copied()
                        .collect();
                    let mut row = div()
                        .flex()
                        .gap(px(GAP))
                        .h(px(row_h))
                        .pl(px(24.))
                        .pr(px(16.));
                    for i in ids {
                        row = row.child(tile_el(this, i, tile, cx));
                    }
                    out.push(row);
                }
                out
            },
        ),
    )
    .track_scroll(&g.scroll)
    .pt(px(14.))
    .flex_1()
    .h_full()
    .into_any_element()
}

fn tile_el(app: &mut AppView, i: usize, size: f32, cx: &mut Context<AppView>) -> Stateful<Div> {
    let g = app.grid.as_ref().unwrap();
    let a = &g.assets[i];
    let on = g.selected == Some(i);
    let playing = app.is_playing(&a.id);
    let body = div()
        .size(px(size))
        .flex_none()
        .bg(theme::tile())
        .rounded(px(7.))
        .border_2()
        .border_color(if on { theme::sel() } else { theme::tile() })
        .overflow_hidden()
        .flex()
        .items_center()
        .justify_center();
    let body = match a.kind.as_str() {
        "audio" => body
            .flex_col()
            .gap(px(8.))
            .px(px(8.))
            .child(cards::wave(a.thumb.as_deref(), size * 0.32, cx))
            .child(cards::play_dot(22., playing)),
        "font" => body.child(cards::font_sample(Some(&a.id), size * 0.3, "Aa", cx)),
        _ => body.child(cards::thumb(a.thumb.as_deref(), size * 0.82, cx)),
    };
    let label = match (a.kind.as_str(), a.duration) {
        ("audio", Some(d)) => format!("{} · {}", a.name, ui::duration(d)),
        _ => a.name.clone(),
    };
    let id = a.id.clone();
    let audio = a.kind == "audio";
    let item = drag::Item::of(a);
    div()
        .id(("tile", i))
        .w(px(size))
        .flex()
        .flex_col()
        .gap(px(5.))
        .cursor_pointer()
        .child(body)
        .child(
            div()
                .h(px(LABEL_H - 5.))
                .px(px(2.))
                .truncate()
                .text_size(px(11.5))
                .map(|d| {
                    if on {
                        d.text_color(theme::text())
                            .font_weight(FontWeight::SEMIBOLD)
                    } else {
                        d.text_color(theme::mute())
                    }
                })
                .child(label),
        )
        .on_hover(cx.listener(move |this, hovered: &bool, _, cx| {
            if audio {
                this.audition(&id, *hovered, cx);
            }
        }))
        .on_click(cx.listener(move |this, _, window, cx| this.select(i, window, cx)))
        .on_drag(item.clone(), |item, _, _, cx| {
            cx.new(|_| drag::Ghost(item.name.clone()))
        })
        .external_drag_payload(|item: &drag::Item, _, cx| drag::payload(item, cx))
}

/// The panel on the right: a big preview, the facts, and what you can do with the asset.
pub fn inspector(app: &mut AppView, cx: &mut Context<AppView>) -> Div {
    let panel = div()
        .w(px(340.))
        .flex_none()
        .h_full()
        .border_l_1()
        .border_color(theme::line())
        .bg(theme::side())
        .p(px(16.))
        .flex()
        .flex_col()
        .gap(px(14.));
    let Some(a) = app.grid.as_ref().and_then(|g| g.selected()).cloned() else {
        return panel.child(ui::note("Pick an asset to see it here."));
    };
    let kind = UiKind::ALL
        .into_iter()
        .find(|k| k.core() == a.kind)
        .unwrap_or(UiKind::Image);
    let playing = app.is_playing(&a.id);
    let preview = div()
        .id("preview")
        .h(px(250.))
        .flex_none()
        .bg(theme::tile())
        .rounded(px(9.))
        .border_1()
        .border_color(theme::line2())
        .relative()
        .flex()
        .items_center()
        .justify_center()
        .overflow_hidden();
    let preview = match kind {
        UiKind::Model => app.preview_3d(&a, preview, cx),
        UiKind::Image => {
            preview.child(match a.thumb.as_deref().and_then(|h| thumbs::full(h, cx)) {
                Some(img) => cards::img_el(img)
                    .size(px(236.))
                    .object_fit(ObjectFit::Contain)
                    .into_any_element(),
                None => div().into_any_element(),
            })
        }
        UiKind::Sound | UiKind::Music => {
            let id = a.id.clone();
            preview
                .flex_col()
                .gap(px(16.))
                .px(px(16.))
                .child(cards::wave(a.thumb.as_deref(), 90., cx))
                .child(cards::play_dot(36., playing))
                .cursor_pointer()
                .on_click(cx.listener(move |this, _, _, cx| this.toggle_play(&id, cx)))
        }
        UiKind::Font => preview
            .flex_col()
            .items_start()
            .px(px(16.))
            .gap(px(10.))
            .child(cards::font_sample(Some(&a.id), 34., "Aa Bb Cc", cx))
            .child(cards::font_sample(
                Some(&a.id),
                18.,
                "The quick brown fox",
                cx,
            ))
            .child(
                cards::font_sample(Some(&a.id), 18., "0123456789 !?&", cx)
                    .text_color(theme::mute()),
            ),
    };
    let mut facts: Vec<(&str, String)> = vec![(
        "Formats",
        a.formats
            .iter()
            .map(|f| f.to_uppercase())
            .collect::<Vec<_>>()
            .join(" · "),
    )];
    if let Some(t) = a.triangles {
        facts.push(("Triangles", ui::count(t)));
    }
    if let Some(m) = a.materials {
        facts.push(("Materials", m.to_string()));
    }
    if let (Some(w), Some(h)) = (a.width, a.height) {
        facts.push(("Size", format!("{w} × {h} px")));
    }
    if let Some(d) = a.duration {
        facts.push(("Length", ui::duration(d)));
    }
    facts.push(("File", ui::bytes(a.bytes)));
    facts.push((
        "License",
        ui::license_label(a.license.as_deref()).0.to_string(),
    ));
    let dl = div()
        .flex()
        .flex_col()
        .gap(px(7.))
        .text_size(px(12.5))
        .children(facts.into_iter().map(|(k, v)| {
            div()
                .flex()
                .child(
                    div()
                        .w(px(84.))
                        .flex_none()
                        .text_color(theme::faint())
                        .child(k),
                )
                .child(div().min_w_0().truncate().child(v))
        }));
    let item = drag::Item::of(&a);
    panel
        .child(preview)
        .child(
            div()
                .child(
                    div()
                        .text_size(px(15.))
                        .font_weight(FontWeight::SEMIBOLD)
                        .truncate()
                        .child(a.name.clone()),
                )
                .child(
                    div()
                        .mt(px(2.))
                        .text_size(px(11.5))
                        .text_color(theme::faint())
                        .font_family("Adwaita Mono")
                        .truncate()
                        .child(a.path.clone()),
                ),
        )
        .child(dl)
        .child(app.shortlist_button(&a, cx))
        .child(
            button("copy", IconName::Copy, "Copy into project…", false).on_click(
                cx.listener(move |this, _, window, cx| this.copy_selected_into_project(window, cx)),
            ),
        )
        .child(
            div()
                .id("drag-hint")
                .flex()
                .items_center()
                .gap(px(7.))
                .text_size(px(12.))
                .text_color(theme::faint())
                .border_1()
                .border_dashed()
                .border_color(theme::line())
                .rounded(px(7.))
                .px(px(10.))
                .py(px(8.))
                .cursor_grab()
                .child(ui::icon(IconName::GripVertical, 14., theme::faint()))
                .child("Drag into Godot, Blender or a folder")
                .on_drag(item, |item, _, _, cx| {
                    cx.new(|_| drag::Ghost(item.name.clone()))
                })
                .external_drag_payload(|item: &drag::Item, _, cx| drag::payload(item, cx)),
        )
}

/// A full-width button. `primary` is the light one.
pub fn button(
    id: &'static str,
    icon: IconName,
    label: impl Into<SharedString>,
    primary: bool,
) -> Stateful<Div> {
    let (bg, fg, border) = if primary {
        (theme::sel(), theme::btn_text(), theme::sel())
    } else {
        (theme::raise(), theme::text(), theme::line())
    };
    div()
        .id(id)
        .flex()
        .items_center()
        .justify_center()
        .gap(px(6.))
        .h(px(34.))
        .px(px(11.))
        .rounded(px(7.))
        .border_1()
        .border_color(border)
        .bg(bg)
        .text_color(fg)
        .text_size(px(12.5))
        .font_weight(FontWeight::MEDIUM)
        .cursor_pointer()
        .hover(move |s| {
            if primary {
                s.bg(rgb(0xffffff))
            } else {
                s.bg(theme::hover())
            }
        })
        .child(ui::icon(icon, 14., fg))
        .child(label.into())
}

#[cfg(test)]
mod tests {
    use super::{first_word, folder_key, is_size};

    #[test]
    fn folders() {
        assert_eq!(folder_key("Models/GLB format/ambulance.glb"), "");
        assert_eq!(folder_key("PNG/Characters/16x16/hero.png"), "characters");
        assert_eq!(folder_key("a.zip!/Tiles/grass.png"), "");
        assert!(is_size("16x16") && is_size("64px") && is_size("32") && !is_size("x2y"));
        assert_eq!(first_word("Debris bolt"), "debris");
    }
}
