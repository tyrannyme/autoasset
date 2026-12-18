//! The window. Home has a top bar with the kind tabs; every other page has a sidebar. The route
//! says which page is showing, and each page's data is loaded on a background thread when it opens.

use crate::audio::Player;
use crate::cards::UiKind;
use crate::grid::AssetGrid;
use crate::home::{self, HomeData, Packs};
use crate::library::{Library, Pack};
use crate::pages::KindPage;
use crate::state::AppState;
use crate::{pack, pages, theme, thumbs, ui};
use autoasset_core::query::AssetQuery;
use gpui_kit::assets::IconName;
use gpui_kit::component::input::{Input, InputEvent, InputState};
use gpui_kit::prelude::*;
use gpui_kit::*;
use std::collections::{HashMap, HashSet};
use std::sync::Arc;

actions!(
    autoasset,
    [FocusSearch, Back, Left, Right, Up, Down, Play, Escape]
);

#[derive(Debug, Clone, PartialEq)]
pub enum Route {
    Home,
    Kind(UiKind),
    Pack(String),
    Search(String),
    Shortlist(usize),
    Compare(String, String),
}

pub struct AppView {
    pub lib: Arc<dyn Library>,
    pub packs: Arc<Packs>,
    pub state: AppState,
    pub route: Route,
    history: Vec<Route>,
    pub search: Entity<InputState>,
    /// Filters the grid on the current page.
    pub filter: Entity<InputState>,
    pub focus: FocusHandle,
    pub home: Option<HomeData>,
    pub kind_packs: HashMap<UiKind, i64>,
    pub error: Option<String>,
    pub player: Player,
    placeholder_set: bool,
    /// The open pack, on the pack page.
    pub pack: Option<Pack>,
    /// The asset grid on the pack, search and shortlist pages.
    pub grid: Option<AssetGrid>,
    pub kind_page: Option<KindPage>,
    pub compare: Option<pages::Compare>,
    /// Which shortlist "Add to" puts things in.
    pub target_list: usize,
    pub list_menu: bool,
    /// The inspector's live 3D view and the thread that renders it.
    pub view3d: crate::preview::View,
    pub renderer: crate::preview::Renderer,
    /// The window's scale factor at the last paint, for sizing rendered frames.
    pub scale: f32,
    /// Pack cards above the grid on the search and shortlist pages.
    pub strip: Vec<crate::cards::PackCard>,
    /// A page to open once home has loaded, from `AUTOASSET_APP_ROUTE` (for screenshots).
    dev_route: Option<String>,
    /// Bumped on every route change, so loads for a page that was left are dropped.
    generation: u64,
}

pub fn bind_keys(cx: &mut App) {
    cx.bind_keys([
        KeyBinding::new("/", FocusSearch, Some("AppView")),
        KeyBinding::new("alt-left", Back, None),
        KeyBinding::new("backspace", Back, Some("AppView")),
        KeyBinding::new("left", Left, Some("AppView")),
        KeyBinding::new("right", Right, Some("AppView")),
        KeyBinding::new("up", Up, Some("AppView")),
        KeyBinding::new("down", Down, Some("AppView")),
        KeyBinding::new("space", Play, Some("AppView")),
        KeyBinding::new("escape", Escape, None),
    ]);
}

impl AppView {
    pub fn new(
        lib: Arc<dyn Library>,
        state: AppState,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) -> Self {
        let search = cx.new(|cx| InputState::new(window, cx).placeholder("Search assets"));
        cx.subscribe_in(
            &search,
            window,
            |this, input, ev: &InputEvent, window, cx| {
                if let InputEvent::PressEnter { .. } = ev {
                    let q = input.read(cx).value().trim().to_string();
                    if !q.is_empty() {
                        this.go(Route::Search(q), window, cx);
                    }
                }
            },
        )
        .detach();
        let filter = cx.new(|cx| InputState::new(window, cx).placeholder("Search here"));
        cx.subscribe_in(
            &filter,
            window,
            |this, input, ev: &InputEvent, window, cx| match ev {
                InputEvent::Change => {
                    let q = input.read(cx).value().trim().to_string();
                    if let Some(g) = this.grid.as_mut() {
                        g.filter = q;
                        g.refilter();
                        g.selected = g.visible.first().copied();
                    }
                    cx.notify();
                }
                InputEvent::PressEnter { .. } => window.focus(&this.focus, cx),
                _ => {}
            },
        )
        .detach();
        // The audio thread says when a sound ends, so play buttons go back to idle.
        let (wake, mut woken) = futures::channel::mpsc::unbounded::<()>();
        cx.spawn(async move |this, cx| {
            while futures::StreamExt::next(&mut woken).await.is_some() {
                if this.update(cx, |_, cx| cx.notify()).is_err() {
                    break;
                }
            }
        })
        .detach();
        // Rendered preview frames come back here; only the newest request's frame is kept.
        let (frames, mut frames_in) = futures::channel::mpsc::unbounded::<crate::preview::Frame>();
        cx.spawn(async move |this, cx| {
            while let Some(f) = futures::StreamExt::next(&mut frames_in).await {
                let alive = this.update(cx, |this, cx| {
                    if f.token == this.view3d.token {
                        let old = this.view3d.image.replace(f.image);
                        this.view3d.retired.extend(old);
                        cx.notify();
                    }
                });
                if alive.is_err() {
                    break;
                }
            }
        })
        .detach();
        let mut this = Self {
            lib,
            packs: Arc::new(Packs {
                all: Vec::new(),
                music: HashSet::new(),
            }),
            state,
            route: Route::Home,
            history: Vec::new(),
            search,
            filter,
            focus: cx.focus_handle(),
            home: None,
            kind_packs: HashMap::new(),
            error: None,
            player: Player::new(wake),
            placeholder_set: false,
            pack: None,
            grid: None,
            kind_page: None,
            compare: None,
            target_list: 0,
            list_menu: false,
            strip: Vec::new(),
            view3d: Default::default(),
            renderer: crate::preview::Renderer::new(frames),
            scale: 1.0,
            dev_route: None,
            generation: 0,
        };
        this.load_home(cx);
        window.focus(&this.focus, cx);
        // dev/shot.sh waits for this line before it captures the active window.
        cx.observe_window_activation(window, |_, window, _| {
            let state = if window.is_window_active() {
                "active"
            } else {
                "inactive"
            };
            eprintln!("autoasset-app: window {state}");
        })
        .detach();
        if let Ok(r) = std::env::var("AUTOASSET_APP_ROUTE") {
            this.dev_route = Some(r);
        }
        this
    }

    fn load_home(&mut self, cx: &mut Context<Self>) {
        let lib = self.lib.clone();
        let opened = self.state.opened.clone();
        cx.spawn(async move |this, cx| {
            let loaded = cx
                .background_executor()
                .spawn(async move {
                    let packs = Arc::new(Packs::load(&*lib)?);
                    let data = HomeData::load(&*lib, &packs, &opened)?;
                    anyhow::Ok((packs, data))
                })
                .await;
            this.update(cx, |this, cx| {
                match loaded {
                    Ok((packs, data)) => {
                        this.kind_packs = packs.counts();
                        this.packs = packs;
                        this.home = Some(data);
                    }
                    Err(e) => this.error = Some(format!("{e:#}")),
                }
                cx.notify();
            })
        })
        .detach();
    }

    pub fn shuffle(&mut self, cx: &mut Context<Self>) {
        let lib = self.lib.clone();
        let packs = self.packs.clone();
        let opened = self.state.opened.clone();
        cx.spawn(async move |this, cx| {
            let cards = cx
                .background_executor()
                .spawn(async move { home::rediscover(&*lib, &packs, &opened) })
                .await;
            this.update(cx, |this, cx| {
                if let Some(h) = &mut this.home {
                    h.rediscover = cards;
                }
                cx.notify();
            })
        })
        .detach();
    }

    pub fn go(&mut self, route: Route, window: &mut Window, cx: &mut Context<Self>) {
        if route == self.route {
            return;
        }
        let old = std::mem::replace(&mut self.route, route);
        self.history.push(old);
        self.enter(window, cx);
    }

    pub fn back_once(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if let Some(r) = self.history.pop() {
            self.route = r;
            self.enter(window, cx);
        }
    }

    /// Set up the page the route now points at.
    fn enter(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        self.generation += 1;
        self.player.stop();
        self.list_menu = false;
        self.grid = None;
        self.pack = None;
        self.kind_page = None;
        self.compare = None;
        self.strip.clear();
        self.filter.update(cx, |f, cx| f.set_value("", window, cx));
        window.focus(&self.focus, cx);
        match self.route.clone() {
            Route::Home => {}
            Route::Kind(k) => self.kind_page = Some(KindPage::new(k, &self.packs)),
            Route::Pack(id) => {
                self.state.mark_opened(&id);
                self.open_pack(id, cx);
            }
            Route::Search(q) => {
                self.search
                    .update(cx, |s, cx| s.set_value(q.clone(), window, cx));
                self.load_search(q, cx);
            }
            Route::Shortlist(i) => self.load_shortlist(i, cx),
            Route::Compare(a, b) => self.load_compare(a, b, cx),
        }
        cx.notify();
    }

    fn open_pack(&mut self, id: String, cx: &mut Context<Self>) {
        let lib = self.lib.clone();
        let generation = self.generation;
        let pack_id = id.clone();
        cx.spawn(async move |this, cx| {
            let pack = cx
                .background_executor()
                .spawn(async move { lib.pack(&pack_id) })
                .await;
            this.update(cx, |this, cx| {
                if this.generation == generation {
                    this.pack = pack.ok().flatten();
                    cx.notify();
                }
            })
        })
        .detach();
        let query = AssetQuery {
            pack: Some(id),
            ..Default::default()
        };
        self.load_grid(query, 100_000, cx);
    }

    /// Fill the page's grid from a query, a page at a time, up to `max` assets.
    pub fn load_grid(&mut self, query: AssetQuery, max: usize, cx: &mut Context<Self>) {
        self.grid = Some(AssetGrid::new());
        let lib = self.lib.clone();
        let generation = self.generation;
        cx.spawn(async move |this, cx| {
            let mut offset = 0usize;
            loop {
                let mut q = query.clone();
                q.offset = Some(offset as i64);
                q.limit = Some(if offset == 0 { 500 } else { 5000 });
                let lib = lib.clone();
                let page = cx
                    .background_executor()
                    .spawn(async move { lib.assets(&q) })
                    .await;
                let Ok(page) = page else { break };
                let n = page.items.len();
                offset += n;
                let done =
                    n == 0 || offset >= max || page.total.is_some_and(|t| offset as i64 >= t);
                let alive = this.update(cx, |this, cx| {
                    if this.generation != generation {
                        return false;
                    }
                    if let Some(g) = this.grid.as_mut() {
                        g.extend(page.items, page.total, done);
                    }
                    this.on_selection(cx);
                    cx.notify();
                    true
                });
                if done || !matches!(alive, Ok(true)) {
                    break;
                }
            }
        })
        .detach();
    }

    fn back(&mut self, _: &Back, window: &mut Window, cx: &mut Context<Self>) {
        self.back_once(window, cx);
    }

    fn focus_search(&mut self, _: &FocusSearch, window: &mut Window, cx: &mut Context<Self>) {
        if self.route == Route::Home || matches!(self.route, Route::Kind(_) | Route::Search(_)) {
            self.search.update(cx, |s, cx| s.focus(window, cx));
        } else {
            self.filter.update(cx, |s, cx| s.focus(window, cx));
        }
    }

    fn escape(&mut self, _: &Escape, window: &mut Window, cx: &mut Context<Self>) {
        self.list_menu = false;
        self.player.stop();
        window.focus(&self.focus, cx);
        cx.notify();
    }

    fn step(&mut self, dx: isize, dy: isize, cx: &mut Context<Self>) {
        let Some(g) = self.grid.as_mut() else { return };
        let Some(a) = g.step(dx, dy).cloned() else {
            return;
        };
        self.on_selection(cx);
        // Arrow keys audition sounds: moving onto one plays it.
        if a.kind == "audio" {
            self.play(&a.id, cx);
        }
        cx.notify();
    }

    fn left(&mut self, _: &Left, _: &mut Window, cx: &mut Context<Self>) {
        self.step(-1, 0, cx);
    }
    fn right(&mut self, _: &Right, _: &mut Window, cx: &mut Context<Self>) {
        self.step(1, 0, cx);
    }
    fn up(&mut self, _: &Up, _: &mut Window, cx: &mut Context<Self>) {
        self.step(0, -1, cx);
    }
    fn down(&mut self, _: &Down, _: &mut Window, cx: &mut Context<Self>) {
        self.step(0, 1, cx);
    }
    fn play_selected(&mut self, _: &Play, _: &mut Window, cx: &mut Context<Self>) {
        if let Some(a) = self.grid.as_ref().and_then(|g| g.selected()).cloned()
            && a.kind == "audio"
        {
            self.toggle_play(&a.id, cx);
        }
    }

    pub fn select(&mut self, i: usize, window: &mut Window, cx: &mut Context<Self>) {
        if let Some(g) = self.grid.as_mut() {
            g.selected = Some(i);
        }
        self.list_menu = false;
        window.focus(&self.focus, cx);
        self.on_selection(cx);
        cx.notify();
    }

    /// Get the selected asset ready to be dragged out.
    fn on_selection(&mut self, cx: &mut Context<Self>) {
        let Some(a) = self.grid.as_ref().and_then(|g| g.selected()).cloned() else {
            return;
        };
        crate::drag::stage(&a.id, cx);
        if a.kind == "model" {
            self.open_model(a.id, cx);
        } else {
            self.view3d.clear();
        }
    }

    pub fn status_line(&self) -> String {
        match self.home.as_ref().map(|h| h.overview.packs_indexing) {
            Some(n) if n > 0 => format!("Indexing {} packs", ui::count(n)),
            Some(_) => "Up to date".into(),
            None => "Reading the catalog".into(),
        }
    }

    pub fn filter_input(&self) -> Input {
        Input::new(&self.filter)
            .h(px(30.))
            .prefix(ui::icon(IconName::Search, 15., theme::faint()))
            .suffix(kbd("/"))
    }

    pub fn shortlist_links(&mut self, cx: &mut Context<Self>) -> Div {
        let mut col = div().flex().flex_col().gap(px(2.));
        if self.state.shortlists.is_empty() {
            col = col.child(ui::note("Shortlist assets for a game."));
        }
        for (i, l) in self.state.shortlists.iter().enumerate() {
            let on = self.route == Route::Shortlist(i);
            col = col.child(
                div()
                    .id(("sl", i))
                    .flex()
                    .items_center()
                    .gap(px(8.))
                    .h(px(28.))
                    .text_color(theme::mute())
                    .cursor_pointer()
                    .child(ui::icon(IconName::Bookmark, 14., theme::mute()))
                    .child(
                        div()
                            .flex_1()
                            .truncate()
                            .text_color(theme::text())
                            .font_weight(if on {
                                FontWeight::SEMIBOLD
                            } else {
                                FontWeight::MEDIUM
                            })
                            .child(l.name.clone()),
                    )
                    .child(
                        div()
                            .text_size(px(11.5))
                            .text_color(theme::faint())
                            .child(l.items.len().to_string()),
                    )
                    .on_click(cx.listener(move |this, _, window, cx| {
                        this.go(Route::Shortlist(i), window, cx)
                    })),
            );
        }
        col
    }

    fn top_bar(
        &mut self,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) -> gpui_kit::component::TitleBar {
        let total = self.home.as_ref().map(|h| h.overview.assets).unwrap_or(0);
        if total > 0 && !self.placeholder_set {
            self.placeholder_set = true;
            let p = format!("Search {} assets", ui::short_count(total));
            self.search
                .update(cx, |s, cx| s.set_placeholder(p, window, cx));
        }
        let mut tabs = div().flex().gap(px(2.)).child(self.tab(
            "All",
            None,
            None,
            self.route == Route::Home,
            Route::Home,
            cx,
        ));
        for k in UiKind::ALL {
            let on = self.route == Route::Kind(k);
            let n = self.kind_packs.get(&k).copied();
            tabs = tabs.child(self.tab(k.label(), Some(k.icon()), n, on, Route::Kind(k), cx));
        }
        let row = div()
            .flex()
            .items_center()
            .gap(px(22.))
            .px(px(20.))
            .child(
                div()
                    .id("brand")
                    .w(px(150.))
                    .flex()
                    .items_center()
                    .gap(px(8.))
                    .text_size(px(13.5))
                    .font_weight(FontWeight::BOLD)
                    .cursor_pointer()
                    .child(ui::icon(IconName::Layers, 18., theme::text()))
                    .child("Autoasset")
                    .on_click(cx.listener(|this, _, window, cx| this.go(Route::Home, window, cx))),
            )
            .child(tabs)
            .child(div().ml_auto().w(px(250.)).child(self.search_input()));
        ui::bar(row)
    }

    pub fn search_input(&self) -> Input {
        Input::new(&self.search)
            .h(px(30.))
            .prefix(ui::icon(IconName::Search, 15., theme::faint()))
            .suffix(kbd("/"))
    }

    fn tab(
        &self,
        label: &'static str,
        icon: Option<IconName>,
        n: Option<i64>,
        on: bool,
        route: Route,
        cx: &mut Context<Self>,
    ) -> Stateful<Div> {
        let color = if on { theme::text() } else { theme::mute() };
        div()
            .id(SharedString::from(format!("tab-{label}")))
            .flex()
            .items_center()
            .gap(px(6.))
            .h(px(30.))
            .px(px(10.))
            .rounded(px(7.))
            .text_size(px(13.))
            .text_color(color)
            .cursor_pointer()
            .when(on, |d| {
                d.bg(theme::hover()).font_weight(FontWeight::SEMIBOLD)
            })
            .hover(|s| s.bg(theme::hover()))
            .children(icon.map(|i| ui::icon(i, 14., color)))
            .child(label)
            .children(n.map(|n| {
                div()
                    .text_size(px(11.5))
                    .text_color(theme::faint())
                    .font_weight(FontWeight::NORMAL)
                    .child(ui::count(n))
            }))
            .on_click(cx.listener(move |this, _, window, cx| this.go(route.clone(), window, cx)))
    }

    fn page(&mut self, width: f32, cx: &mut Context<Self>) -> AnyElement {
        match self.route.clone() {
            Route::Home => unreachable!(),
            Route::Kind(_) => pages::kind(self, width, cx).into_any_element(),
            Route::Pack(_) => pack::render(self, width, cx).into_any_element(),
            Route::Search(q) => pages::search(self, &q, width, cx).into_any_element(),
            Route::Shortlist(i) => pages::shortlist(self, i, width, cx).into_any_element(),
            Route::Compare(..) => pages::compare(self, width, cx).into_any_element(),
        }
    }
}

pub fn kbd(s: &'static str) -> Div {
    div()
        .text_size(px(10.5))
        .text_color(theme::faint())
        .border_1()
        .border_color(theme::line())
        .rounded(px(4.))
        .px(px(5.))
        .line_height(px(16.))
        .child(s)
}

fn centered(s: String) -> Div {
    div()
        .flex_1()
        .flex()
        .items_center()
        .justify_center()
        .text_color(theme::faint())
        .child(s)
}

impl Render for AppView {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        if self.home.is_some()
            && let Some(r) = self.dev_route.take()
        {
            self.go(dev_route(&r, &self.packs), window, cx);
        }
        // Client-side decorations draw a shadow inside the viewport; lay out the rest.
        let pad = gpui_kit::component::window_paddings(window);
        let width = f32::from(window.viewport_size().width - pad.left - pad.right);
        let root = div()
            .key_context("AppView")
            .track_focus(&self.focus)
            .on_action(cx.listener(Self::back))
            .on_action(cx.listener(Self::focus_search))
            .on_action(cx.listener(Self::escape))
            .on_action(cx.listener(Self::left))
            .on_action(cx.listener(Self::right))
            .on_action(cx.listener(Self::up))
            .on_action(cx.listener(Self::down))
            .on_action(cx.listener(Self::play_selected))
            .size_full()
            .flex()
            .bg(theme::bg())
            .text_color(theme::text())
            .text_size(px(13.));
        let root = if let Some(e) = &self.error {
            root.child(centered(format!("Couldn't read the catalog: {e}")))
        } else if self.route == Route::Home {
            let bar = self.top_bar(window, cx);
            let body = match self.home.take() {
                Some(data) => {
                    let el = home::render(self, &data, cx).into_any_element();
                    self.home = Some(data);
                    el
                }
                None => centered("Reading the catalog…".into()).into_any_element(),
            };
            root.flex_col().child(bar).child(body)
        } else {
            let side = pack::sidebar(self, cx);
            let page = self.page(width - 212., cx);
            root.child(side).child(page)
        };
        thumbs::end_frame(window, cx);
        self.scale = window.scale_factor();
        for img in self.view3d.retired.drain(..) {
            let _ = window.drop_image(img);
        }
        root
    }
}

/// `AUTOASSET_APP_ROUTE` opens a page at start, for screenshots: `kind:3D`, `pack:<name or id>`,
/// `search:<words>`, `shortlist:<n>`.
fn dev_route(r: &str, packs: &Packs) -> Route {
    let (k, v) = r.split_once(':').unwrap_or((r, ""));
    let find = |v: &str| {
        packs
            .all
            .iter()
            .find(|p| p.id == v || p.name.eq_ignore_ascii_case(v))
            .map(|p| p.id.clone())
    };
    match k {
        "kind" => UiKind::ALL
            .into_iter()
            .find(|u| u.label().eq_ignore_ascii_case(v))
            .map(Route::Kind)
            .unwrap_or(Route::Home),
        "pack" => find(v).map(Route::Pack).unwrap_or(Route::Home),
        "compare" => v
            .split_once(',')
            .and_then(|(a, b)| Some(Route::Compare(find(a)?, find(b)?)))
            .unwrap_or(Route::Home),
        "search" => Route::Search(v.to_string()),
        "shortlist" => Route::Shortlist(v.parse().unwrap_or(0)),
        _ => Route::Home,
    }
}
