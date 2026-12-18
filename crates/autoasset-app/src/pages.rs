//! The other pages: every pack of one kind, search results, a shortlist, and two packs side by side.

use crate::app::{AppView, Route};
use crate::cards::{PackCard, UiKind};
use crate::grid::{self, AssetGrid};
use crate::home::{self, Packs};
use crate::library::{AssetSummary, Pack, PackSummary};
use crate::{pack, theme, ui};
use autoasset_core::query::{AssetQuery, PackQuery};
use gpui_kit::assets::IconName;
use gpui_kit::component::WindowExt;
use gpui_kit::component::input::{Input, InputState};
use gpui_kit::prelude::*;
use gpui_kit::*;
use std::collections::{HashMap, HashSet};

const CARD_W: f32 = 214.;
const CARD_H: f32 = 128. + 60.;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum KindSort {
    Biggest,
    Newest,
    Name,
}

pub struct KindPage {
    pub kind: UiKind,
    pub packs: Vec<PackSummary>,
    pub sort: KindSort,
    pub cards: HashMap<String, PackCard>,
    requested: HashSet<String>,
    pub scroll: UniformListScrollHandle,
}

impl KindPage {
    pub fn new(kind: UiKind, packs: &Packs) -> Self {
        Self {
            kind,
            packs: packs.of_kind(kind).into_iter().cloned().collect(),
            sort: KindSort::Biggest,
            cards: HashMap::new(),
            requested: HashSet::new(),
            scroll: UniformListScrollHandle::new(),
        }
    }

    fn resort(&mut self) {
        let k = self.kind;
        match self.sort {
            KindSort::Biggest => self.packs.sort_by_key(|p| std::cmp::Reverse(k.count_in(p))),
            KindSort::Newest => self.packs.sort_by_key(|p| std::cmp::Reverse(p.added_at)),
            KindSort::Name => self.packs.sort_by_key(|p| p.name.to_lowercase()),
        }
    }
}

/// Every pack of one kind, as cards.
pub fn kind(app: &mut AppView, width: f32, cx: &mut Context<AppView>) -> Div {
    let Some(page) = app.kind_page.as_ref() else {
        return div();
    };
    let k = page.kind;
    let n = page.packs.len();
    let sort = match page.sort {
        KindSort::Biggest => "Biggest",
        KindSort::Newest => "Newest",
        KindSort::Name => "Name",
    };
    let inner = width - 48.;
    let cols = (((inner + 14.) / (CARD_W + 14.)).floor() as usize).max(1);
    let card_w = (inner - 14. * (cols as f32 - 1.)) / cols as f32;
    let rows = n.div_ceil(cols);
    let list = uniform_list(
        "kind-cards",
        rows,
        cx.processor(
            move |this: &mut AppView, range: std::ops::Range<usize>, _, cx| {
                let mut want = Vec::new();
                let mut out = Vec::new();
                for r in range {
                    let mut row = div().flex().gap(px(14.)).h(px(CARD_H + 18.)).px(px(24.));
                    let Some(page) = this.kind_page.as_ref() else {
                        break;
                    };
                    let ids: Vec<PackSummary> = page
                        .packs
                        .iter()
                        .skip(r * cols)
                        .take(cols)
                        .cloned()
                        .collect();
                    for p in ids {
                        let card = this
                            .kind_page
                            .as_ref()
                            .and_then(|pg| pg.cards.get(&p.id).cloned());
                        let el = match card {
                            Some(c) => home::big_card(this, &c, false, cx)
                                .flex_none()
                                .w(px(card_w))
                                .into_any_element(),
                            None => {
                                want.push(p.clone());
                                placeholder(&p).w(px(card_w)).into_any_element()
                            }
                        };
                        row = row.child(el);
                    }
                    out.push(row);
                }
                this.request_cards(want, cx);
                out
            },
        ),
    )
    .track_scroll(&page.scroll)
    .flex_1()
    .h_full();
    div()
        .flex_1()
        .min_w_0()
        .flex()
        .flex_col()
        .child(ui::bar(
            div()
                .flex()
                .items_center()
                .gap(px(10.))
                .px(px(24.))
                .child(ui::icon(k.icon(), 16., theme::mute()))
                .child(
                    div()
                        .text_size(px(14.))
                        .font_weight(FontWeight::SEMIBOLD)
                        .child(k.label()),
                )
                .child(ui::note(format!("{} packs", ui::count(n as i64))))
                .child(
                    div()
                        .id("kind-sort")
                        .ml_auto()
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
                            if let Some(p) = this.kind_page.as_mut() {
                                p.sort = match p.sort {
                                    KindSort::Biggest => KindSort::Newest,
                                    KindSort::Newest => KindSort::Name,
                                    KindSort::Name => KindSort::Biggest,
                                };
                                p.resort();
                            }
                            cx.notify();
                        })),
                )
                .child(div().w(px(250.)).child(app.search_input())),
        ))
        .child(div().pt(px(16.)).flex_1().min_h_0().flex().child(list))
}

fn placeholder(p: &PackSummary) -> Div {
    div()
        .flex_none()
        .child(div().h(px(128.)).rounded(px(8.)).bg(theme::tile()))
        .child(
            div()
                .pt(px(7.))
                .px(px(2.))
                .truncate()
                .text_size(px(13.))
                .font_weight(FontWeight::SEMIBOLD)
                .child(p.name.clone()),
        )
}

impl AppView {
    /// Load cards for packs scrolled into view, a batch at a time.
    fn request_cards(&mut self, want: Vec<PackSummary>, cx: &mut Context<Self>) {
        let Some(page) = self.kind_page.as_mut() else {
            return;
        };
        let want: Vec<PackSummary> = want
            .into_iter()
            .filter(|p| page.requested.insert(p.id.clone()))
            .collect();
        if want.is_empty() {
            return;
        }
        let kind = page.kind;
        let lib = self.lib.clone();
        cx.spawn(async move |this, cx| {
            let cards = cx
                .background_executor()
                .spawn(async move {
                    want.into_iter()
                        .map(|p| PackCard::load(&*lib, p, kind))
                        .collect::<Vec<_>>()
                })
                .await;
            this.update(cx, |this, cx| {
                if let Some(page) = this.kind_page.as_mut().filter(|p| p.kind == kind) {
                    for c in cards {
                        page.cards.insert(c.pack.id.clone(), c);
                    }
                    cx.notify();
                }
            })
        })
        .detach();
    }

    /// Search results: matching packs on top, then every matching asset.
    pub fn load_strip(&mut self, packs: Vec<PackSummary>, cx: &mut Context<Self>) {
        let lib = self.lib.clone();
        let music = self.packs.music.clone();
        let route = self.route.clone();
        cx.spawn(async move |this, cx| {
            let cards = cx
                .background_executor()
                .spawn(async move {
                    packs
                        .into_iter()
                        .map(|p| {
                            let k = UiKind::of(&p, &music);
                            PackCard::load(&*lib, p, k)
                        })
                        .collect::<Vec<_>>()
                })
                .await;
            this.update(cx, |this, cx| {
                if this.route == route {
                    this.strip = cards;
                    cx.notify();
                }
            })
        })
        .detach();
    }

    pub fn load_search(&mut self, q: String, cx: &mut Context<Self>) {
        let lib = self.lib.clone();
        let query = q.clone();
        let route = self.route.clone();
        cx.spawn(async move |this, cx| {
            let packs = cx
                .background_executor()
                .spawn(async move {
                    lib.packs(&PackQuery {
                        q: Some(query),
                        limit: Some(12),
                        ..Default::default()
                    })
                    .map(|p| p.items)
                    .unwrap_or_default()
                })
                .await;
            this.update(cx, |this, cx| {
                if this.route == route {
                    let packs: Vec<PackSummary> = home::dedupe(packs.iter().collect())
                        .into_iter()
                        .take(4)
                        .cloned()
                        .collect();
                    this.load_strip(packs, cx);
                }
            })
        })
        .detach();
        self.load_grid(
            AssetQuery {
                q: Some(q),
                ..Default::default()
            },
            2000,
            cx,
        );
        if let Some(g) = self.grid.as_mut() {
            g.natural = "Best match";
        }
    }

    pub fn load_shortlist(&mut self, i: usize, cx: &mut Context<Self>) {
        let Some(list) = self.state.shortlists.get(i) else {
            return;
        };
        let assets: Vec<String> = list
            .items
            .iter()
            .filter(|x| x.kind != "pack")
            .map(|x| x.asset.clone())
            .collect();
        let pack_ids: Vec<String> = list
            .items
            .iter()
            .filter(|x| x.kind == "pack")
            .map(|x| x.asset.clone())
            .collect();
        let packs: Vec<PackSummary> = self
            .packs
            .all
            .iter()
            .filter(|p| pack_ids.contains(&p.id))
            .cloned()
            .collect();
        self.load_strip(packs, cx);
        let mut grid = AssetGrid::new();
        grid.natural = "Added";
        self.grid = Some(grid);
        let lib = self.lib.clone();
        let route = self.route.clone();
        cx.spawn(async move |this, cx| {
            let items = cx
                .background_executor()
                .spawn(async move {
                    assets
                        .iter()
                        .filter_map(|id| lib.asset(id).ok().flatten())
                        .map(|a| a.summary)
                        .collect::<Vec<_>>()
                })
                .await;
            this.update(cx, |this, cx| {
                if this.route == route
                    && let Some(g) = this.grid.as_mut()
                {
                    let n = items.len() as i64;
                    g.extend(items, Some(n), true);
                    cx.notify();
                }
            })
        })
        .detach();
    }

    pub fn load_compare(&mut self, a: String, b: String, cx: &mut Context<Self>) {
        let lib = self.lib.clone();
        let route = self.route.clone();
        cx.spawn(async move |this, cx| {
            let loaded = cx
                .background_executor()
                .spawn(async move {
                    let side = |id: &str| -> Option<(Pack, Vec<AssetSummary>)> {
                        let pack = lib.pack(id).ok()??;
                        let page = lib
                            .assets(&AssetQuery {
                                pack: Some(id.into()),
                                limit: Some(5000),
                                ..Default::default()
                            })
                            .ok()?;
                        Some((pack, page.items))
                    };
                    Some((side(&a)?, side(&b)?))
                })
                .await;
            this.update(cx, |this, cx| {
                if this.route == route {
                    let side = |(pack, items): (Pack, Vec<AssetSummary>)| {
                        let mut grid = AssetGrid::new();
                        let n = items.len() as i64;
                        grid.extend(items, Some(n), true);
                        Side { pack, grid }
                    };
                    this.compare = loaded.map(|(l, r)| Compare {
                        left: side(l),
                        right: side(r),
                    });
                    cx.notify();
                }
            })
        })
        .detach();
    }
}

/// A row of pack lines above a grid (search results, shortlists).
fn strip(app: &mut AppView, cx: &mut Context<AppView>) -> Option<Div> {
    if app.strip.is_empty() {
        return None;
    }
    let cards = app.strip.clone();
    let mut row = div().flex().gap(px(18.)).px(px(24.)).pb(px(12.));
    for c in &cards {
        row = row.child(home::mini_row(app, c, true, cx).w(px(250.)).flex_none());
    }
    Some(row)
}

pub fn search(app: &mut AppView, q: &str, width: f32, cx: &mut Context<AppView>) -> Div {
    let total = app.grid.as_ref().and_then(|g| g.total).unwrap_or(0);
    let shown = app.grid.as_ref().map(|g| g.assets.len()).unwrap_or(0);
    let note = if total > shown && app.grid.as_ref().is_some_and(|g| g.done) {
        format!(
            "{} assets, showing the best {}",
            ui::count(total as i64),
            ui::count(shown as i64)
        )
    } else {
        format!("{} assets", ui::count(total as i64))
    };
    let head = div()
        .flex()
        .items_center()
        .gap(px(10.))
        .px(px(24.))
        .child(ui::icon(IconName::Search, 16., theme::mute()))
        .child(
            div()
                .text_size(px(14.))
                .font_weight(FontWeight::SEMIBOLD)
                .child(format!("“{q}”")),
        )
        .child(ui::note(note))
        .child(div().ml_auto().w(px(280.)).child(app.search_input()));
    let packs = strip(app, cx);
    page_with_grid(app, ui::bar(head).into_any_element(), packs, width, cx)
}

pub fn shortlist(app: &mut AppView, i: usize, width: f32, cx: &mut Context<AppView>) -> Div {
    let Some(list) = app.state.shortlists.get(i).cloned() else {
        return div()
            .flex_1()
            .p(px(24.))
            .child(ui::note("This shortlist is gone."));
    };
    let ids: Vec<String> = list
        .items
        .iter()
        .filter(|x| x.kind != "pack")
        .map(|x| x.asset.clone())
        .collect();
    let n = list.items.len();
    let head = div()
        .flex_none()
        .flex()
        .items_start()
        .justify_between()
        .px(px(24.))
        .pt(px(18.))
        .pb(px(14.))
        .border_b_1()
        .border_color(theme::line2())
        .child(
            div()
                .child(
                    div()
                        .text_size(px(22.))
                        .font_weight(FontWeight::SEMIBOLD)
                        .child(list.name.clone()),
                )
                .child(
                    div()
                        .mt(px(3.))
                        .text_size(px(13.5))
                        .text_color(theme::mute())
                        .child(format!(
                            "{n} {} · {}",
                            if n == 1 { "item" } else { "items" },
                            list.dest
                                .as_ref()
                                .map(|d| format!("copies to {}", d.display()))
                                .unwrap_or_else(|| "pick a folder to copy into".into())
                        )),
                ),
        )
        .child(div().flex().gap(px(8.)).child(
            pack::small_button("copy-all", IconName::Copy, "Copy all into…", true).on_click(
                cx.listener(move |this, _, window, cx| {
                    let what = format!("{} assets", ids.len());
                    this.copy_into_project(ids.clone(), what, window, cx)
                }),
            ),
        ));
    let packs = strip(app, cx);
    let head = div()
        .flex()
        .flex_col()
        .child(crumbs("Shortlists", &list.name, app, cx))
        .child(head);
    page_with_grid(app, head.into_any_element(), packs, width, cx)
}

/// The title bar for pages without a search box: back, then where you are.
fn crumbs(
    section: &'static str,
    name: &str,
    app: &mut AppView,
    cx: &mut Context<AppView>,
) -> gpui_kit::component::TitleBar {
    let _ = app;
    ui::bar(
        div()
            .flex()
            .items_center()
            .gap(px(6.))
            .px(px(24.))
            .text_size(px(13.5))
            .text_color(theme::mute())
            .child(
                div()
                    .id("back")
                    .cursor_pointer()
                    .child(ui::icon(IconName::ChevronLeft, 16., theme::mute()))
                    .on_click(cx.listener(|this, _, window, cx| this.back_once(window, cx))),
            )
            .child(section)
            .child(ui::icon(IconName::ChevronRight, 14., theme::faint()))
            .child(
                div()
                    .text_color(theme::text())
                    .font_weight(FontWeight::SEMIBOLD)
                    .truncate()
                    .child(name.to_string()),
            ),
    )
}

fn page_with_grid(
    app: &mut AppView,
    head: AnyElement,
    packs: Option<Div>,
    width: f32,
    cx: &mut Context<AppView>,
) -> Div {
    let grid_w = width - 340.;
    div()
        .flex_1()
        .min_w_0()
        .flex()
        .flex_col()
        .child(head)
        .children(packs.map(|p| div().pt(px(12.)).child(p)))
        .child(div().pt(px(10.)).child(grid::toolbar(app, cx)))
        .child(
            div()
                .flex_1()
                .min_h_0()
                .flex()
                .child(grid::grid(app, grid_w, cx))
                .child(grid::inspector(app, cx)),
        )
}

pub struct Side {
    pub pack: Pack,
    pub grid: AssetGrid,
}

pub struct Compare {
    pub left: Side,
    pub right: Side,
}

/// Two packs side by side: the facts in two columns, then their assets.
pub fn compare(app: &mut AppView, width: f32, cx: &mut Context<AppView>) -> Div {
    let Some(c) = app.compare.as_ref() else {
        return div()
            .flex_1()
            .flex()
            .flex_col()
            .child(ui::bar(div()))
            .child(div().p(px(24.)).child(ui::note("Opening both packs…")));
    };
    let title = format!(
        "{} and {}",
        c.left.pack.summary.name, c.right.pack.summary.name
    );
    let col_w = (width - 48. - 24.) / 2.;
    let facts = |s: &Side| -> Vec<(&'static str, String)> {
        let p = &s.pack.summary;
        let mut formats: Vec<String> = Vec::new();
        for a in &s.grid.assets {
            for f in &a.formats {
                let f = f.to_uppercase();
                if !formats.contains(&f) {
                    formats.push(f);
                }
            }
        }
        formats.truncate(6);
        let kinds = [
            ("models", p.counts.model),
            ("images", p.counts.image),
            ("sounds", p.counts.audio),
            ("fonts", p.counts.font),
        ]
        .into_iter()
        .filter(|k| k.1 > 0)
        .map(|k| format!("{} {}", ui::count(k.1), k.0))
        .collect::<Vec<_>>()
        .join(", ");
        vec![
            (
                "License",
                ui::license_label(p.license.as_deref()).0.to_string(),
            ),
            ("Holds", kinds),
            ("Size", ui::bytes(p.bytes)),
            ("Formats", formats.join(", ")),
            ("Added", ui::when(p.added_at)),
        ]
    };
    let (lf, rf) = (facts(&c.left), facts(&c.right));
    let head = |s: &Side, f: Vec<(&'static str, String)>, side: &'static str| {
        let id = s.pack.summary.id.clone();
        div()
            .w(px(col_w))
            .flex_none()
            .child(
                div()
                    .id(side)
                    .text_size(px(18.))
                    .font_weight(FontWeight::SEMIBOLD)
                    .truncate()
                    .cursor_pointer()
                    .hover(|s| s.underline())
                    .child(s.pack.summary.name.clone())
                    .on_click(cx.listener(move |this, _, window, cx| {
                        this.go(Route::Pack(id.clone()), window, cx)
                    })),
            )
            .child(
                div()
                    .mt(px(8.))
                    .flex()
                    .flex_col()
                    .gap(px(5.))
                    .text_size(px(12.5))
                    .children(f.into_iter().map(|(k, v)| {
                        div()
                            .flex()
                            .child(
                                div()
                                    .w(px(70.))
                                    .flex_none()
                                    .text_color(theme::faint())
                                    .child(k),
                            )
                            .child(div().min_w_0().truncate().child(v))
                    })),
            )
    };
    let top = div()
        .flex()
        .gap(px(24.))
        .px(px(24.))
        .pt(px(18.))
        .pb(px(14.))
        .border_b_1()
        .border_color(theme::line2())
        .child(head(&c.left, lf, "cmp-left"))
        .child(head(&c.right, rf, "cmp-right"));
    let lists = div()
        .flex_1()
        .min_h_0()
        .flex()
        .gap(px(24.))
        .px(px(24.))
        .child(compare_list(app, true, col_w, cx))
        .child(compare_list(app, false, col_w, cx));
    let bar = crumbs("Compare", &title, app, cx);
    div()
        .flex_1()
        .min_w_0()
        .flex()
        .flex_col()
        .child(bar)
        .child(top)
        .child(lists)
}

fn compare_list(app: &mut AppView, left: bool, w: f32, cx: &mut Context<AppView>) -> AnyElement {
    const T: f32 = 84.;
    let Some(c) = app.compare.as_ref() else {
        return div().into_any_element();
    };
    let side = if left { &c.left } else { &c.right };
    let cols = (((w + 8.) / (T + 8.)).floor() as usize).max(1);
    let n = side.grid.assets.len();
    uniform_list(
        if left { "cmp-l" } else { "cmp-r" },
        n.div_ceil(cols),
        cx.processor(
            move |this: &mut AppView, range: std::ops::Range<usize>, _, cx| {
                let mut out = Vec::new();
                for r in range {
                    let Some(c) = this.compare.as_ref() else {
                        break;
                    };
                    let side = if left { &c.left } else { &c.right };
                    let items: Vec<_> = side
                        .grid
                        .assets
                        .iter()
                        .skip(r * cols)
                        .take(cols)
                        .cloned()
                        .collect();
                    let mut row = div().flex().gap(px(8.)).h(px(T + 26.));
                    for a in items {
                        let id = a.id.clone();
                        let audio = a.kind == "audio";
                        let body = div()
                            .size(px(T))
                            .bg(theme::tile())
                            .rounded(px(6.))
                            .flex()
                            .items_center()
                            .justify_center()
                            .overflow_hidden();
                        let body = if audio {
                            body.px(px(6.))
                                .child(crate::cards::wave(a.thumb.as_deref(), 28., cx))
                        } else {
                            body.child(crate::cards::thumb(a.thumb.as_deref(), T * 0.82, cx))
                        };
                        row = row.child(
                            div()
                                .id(SharedString::from(format!("c-{}", a.id)))
                                .w(px(T))
                                .flex()
                                .flex_col()
                                .gap(px(4.))
                                .child(body)
                                .child(
                                    div()
                                        .truncate()
                                        .text_size(px(11.))
                                        .text_color(theme::mute())
                                        .child(a.name.clone()),
                                )
                                .on_hover(cx.listener(move |this, h: &bool, _, cx| {
                                    if audio {
                                        this.audition(&id, *h, cx);
                                    }
                                })),
                        );
                    }
                    out.push(row);
                }
                out
            },
        ),
    )
    .pt(px(14.))
    .w(px(w))
    .h_full()
    .into_any_element()
}

/// Pick a second pack to compare with `first`.
pub fn compare_picker(
    app: &mut AppView,
    first: String,
    window: &mut Window,
    cx: &mut Context<AppView>,
) {
    let input = cx.new(|cx| InputState::new(window, cx).placeholder("Pack name"));
    input.update(cx, |i, cx| i.focus(window, cx));
    let packs = app.packs.clone();
    let this = cx.entity().downgrade();
    window.open_dialog(cx, move |dialog, _, cx| {
        let q = input.read(cx).value().to_lowercase();
        let mut list = div()
            .flex()
            .flex_col()
            .gap(px(2.))
            .mt(px(8.))
            .max_h(px(380.))
            .overflow_hidden();
        let matches = packs
            .all
            .iter()
            .filter(|p| p.id != first && (q.is_empty() || p.name.to_lowercase().contains(&q)))
            .take(12);
        for p in matches {
            let (id, first, this) = (p.id.clone(), first.clone(), this.clone());
            let kind = UiKind::of(p, &packs.music);
            list = list.child(
                div()
                    .id(SharedString::from(format!("pick-{}", p.id)))
                    .flex()
                    .items_center()
                    .gap(px(8.))
                    .h(px(30.))
                    .px(px(8.))
                    .rounded(px(5.))
                    .cursor_pointer()
                    .hover(|s| s.bg(theme::hover()))
                    .child(ui::icon(kind.icon(), 14., theme::mute()))
                    .child(
                        div()
                            .flex_1()
                            .truncate()
                            .text_size(px(12.5))
                            .child(p.name.clone()),
                    )
                    .child(
                        div()
                            .text_size(px(11.5))
                            .text_color(theme::faint())
                            .child(kind.noun(kind.count_in(p))),
                    )
                    .on_click(move |_, window, cx| {
                        window.close_dialog(cx);
                        let route = Route::Compare(first.clone(), id.clone());
                        let _ = this.update(cx, |this, cx| this.go(route, window, cx));
                    }),
            );
        }
        dialog
            .title("Compare with")
            .w(px(460.))
            .child(Input::new(&input))
            .child(list)
    });
}
