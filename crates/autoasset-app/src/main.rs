//! Autoasset's desktop app: browse, audition and drag out the game assets you already own.

mod app;
mod audio;
mod cards;
mod drag;
mod fonts;
mod grid;
mod home;
mod library;
mod ops;
mod pack;
mod pages;
mod preview;
mod state;
mod theme;
mod thumbs;
mod ui;

use gpui_kit::*;
use std::sync::Arc;

fn main() -> anyhow::Result<()> {
    let home = autoasset_core::db::default_home();
    let local = library::LocalLibrary::open(home.clone())?;
    drag::clear_cache();
    let mut state = state::AppState::load(home.join("app.json"));
    local.repair_shortlists(&mut state)?;
    let lib: Arc<dyn library::Library> = Arc::new(local);

    gpui_kit::application()
        .with_assets(ui::Assets)
        .run(move |cx| {
            gpui_kit::init(cx);
            theme::init(cx);
            app::bind_keys(cx);
            cx.set_global(library::Current(lib.clone()));
            thumbs::init(lib.clone(), cx);
            let bounds = Bounds::centered(None, size(px(1440.), px(900.)), cx);
            // The app draws its own title bar, with the window controls in its top row.
            let options = WindowOptions {
                window_bounds: Some(WindowBounds::Windowed(bounds)),
                titlebar: Some(TitlebarOptions {
                    title: Some("Autoasset".into()),
                    ..gpui_kit::component::TitleBar::title_bar_options()
                }),
                window_decorations: Some(WindowDecorations::Client),
                app_id: Some("autoasset".into()),
                ..gpui_kit::component::TitleBar::window_options()
            };
            gpui_kit::open_window(options, cx, move |window, cx| {
                cx.new(|cx| app::AppView::new(lib, state, window, cx))
            })
            .detach_and_log_err(cx);
            cx.activate(true);
        });
    Ok(())
}
