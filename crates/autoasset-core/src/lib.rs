//! Autoasset core: the catalog, the indexer and search. No network, no UI.
//!
//! The entry points an app or tool should use, and keep stable:
//!
//! - [`db::default_home`], [`db::open_catalog`], [`db::open_thumbs`]: where the catalog lives and
//!   connections to it. Open one connection per thread; SQLite runs in WAL mode, so readers never
//!   wait on the indexer.
//! - [`index::add_source`], [`index::sources`], [`index::scan`]: library folders and indexing
//!   (incremental, resumable; progress and stop through [`index::ScanOptions`]).
//! - [`thumbs::generate`] makes missing thumbnails; [`thumbs::get`] reads one (WebP bytes) by
//!   content hash.
//! - [`query::overview`], [`query::packs`], [`query::pack`], [`query::assets`], [`query::asset`],
//!   [`query::resolve_id`]: browsing and search. They return the same JSON the HTTP API serves
//!   (`GET /v1/...`), so the two never drift apart.
//! - [`notes::annotate`], [`notes::revert`], [`notes::revert_ai`]: the AI and user notes layer.
//! - [`materialize::materialize`]: copy an asset and its dependencies into a folder.
//!
//! Everything else is public for tests, examples and the `autoasset` binary, and may change.
#![allow(clippy::type_complexity)]

pub mod classify;
pub mod db;
pub mod group;
pub mod ids;
pub mod index;
pub mod license;
pub mod materialize;
pub mod meta;
pub mod notes;
pub mod packs;
pub mod query;
pub mod read;
pub mod thumbs;
pub mod walk;
