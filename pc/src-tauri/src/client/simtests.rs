//! Integration tests against the TCP simulator (tools/sim/linksim, 127.0.0.1:7878).
//! Run: start linksim with an empty --root, then `cargo test sim_ -- --ignored`.

use super::*;
use std::io::Cursor;

fn connect() -> Arc<Client> {
    let c = crate::transport::open("sim", Box::new(|| {})).expect("is linksim running on 127.0.0.1:7878?");
    c.hello().expect("hello");
    c
}

#[test]
#[ignore]
fn sim_hello_df_ls() {
    let c = connect();
    let h = c.hello().unwrap();
    assert_eq!(h["proto"], 1);
    assert!(c.df().unwrap()["data"]["total"].as_u64().unwrap() > 0);
    let roots: Vec<String> = c.ls("/").unwrap().into_iter().map(|e| e.n).collect();
    assert!(roots.contains(&"data".to_string()));
    assert_eq!(c.ls("/etc").unwrap_err().code, "denied");
    assert_eq!(c.ls("/sd/../x").unwrap_err().code, "denied");
}

#[test]
#[ignore]
fn sim_files_roundtrip() {
    let c = connect();
    let never = AtomicBool::new(false);
    c.mkdir("/data/jl test/sub dir").unwrap();
    for (name, size) in [("zero.bin", 0usize), ("small é.txt", 10), ("big.bin", 300_000)] {
        let data: Vec<u8> = (0..size).map(|i| (i * 7 + i / 255) as u8).collect();
        let path = format!("/data/jl test/{name}");
        c.put(&path, &mut Cursor::new(data.clone()), size as u64, &mut |_, _| {}, &never).unwrap();
        let mut out = Vec::new();
        c.get(&path, Some(size as u64), &mut out, &mut |_, _| {}, &never).unwrap();
        assert_eq!(out, data, "{name}");
        let ls = c.ls("/data/jl test").unwrap();
        assert_eq!(ls.iter().find(|e| e.n == name).unwrap().s, size as u64);
    }
    c.mv("/data/jl test/small é.txt", "/data/jl test/moved.txt").unwrap();
    assert_eq!(c.mv("/data/jl test/moved.txt", "/data/jl test/zero.bin").unwrap_err().code, "exists");
    for n in ["moved.txt", "zero.bin", "big.bin"] {
        c.rm(&format!("/data/jl test/{n}")).unwrap();
    }
    c.rm("/data/jl test/sub dir").unwrap();
    c.rm("/data/jl test").unwrap();
    c.set_time(1_800_000_000, Some("CET-1CEST,M3.5.0,M10.5.0/3")).unwrap();
    let (w, h, px) = c.shot().unwrap();
    assert_eq!((w, h, px.len() as u32), (240, 135, 240 * 135 * 2));
    let _ = c.ring_list().unwrap();
}
