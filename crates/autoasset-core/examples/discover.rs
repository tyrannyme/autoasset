use autoasset_core::{packs, walk};
use std::time::Instant;
fn main() {
    let root = std::path::PathBuf::from(std::env::args().nth(1).unwrap());
    let excl: Vec<String> = std::env::args().skip(2).collect();
    let t = Instant::now();
    let (mut es, st) = walk::walk(&root, &excl, 8).unwrap();
    eprintln!("walk {:?} {:?} entries={}", t.elapsed(), st, es.len());
    let t = Instant::now();
    let zips: Vec<walk::Entry> = es
        .iter()
        .filter(|e| walk::is_zip(&e.path))
        .cloned()
        .collect();
    let mut members = 0;
    let mut bad = 0;
    let mut hid = 0;
    for z in &zips {
        match walk::list_zip(&root, z) {
            Ok((m, h)) => {
                members += m.len();
                hid += h;
                es.extend(m)
            }
            Err(e) => {
                bad += 1;
                eprintln!("zip err {}: {e}", z.path)
            }
        }
    }
    es.sort_by(|a, b| a.path.cmp(&b.path));
    eprintln!(
        "zips {} members {} hidden {} bad {} in {:?}",
        zips.len(),
        members,
        hid,
        bad,
        t.elapsed()
    );
    let t = Instant::now();
    let mut tree = packs::Tree::build(&es);
    tree.root_name = root
        .file_name()
        .map(|n| n.to_string_lossy().into_owned())
        .unwrap_or_default();
    let ps = packs::discover(&tree, &es);
    eprintln!(
        "packs {} dirs {} in {:?}",
        ps.len(),
        tree.dirs.len(),
        t.elapsed()
    );
    for p in &ps {
        println!("{}\t{}\t{}\t{}", p.files.len(), p.loose, p.id, p.root);
    }
}
