use super::fake;
use super::*;
use std::io::Cursor;
use std::sync::atomic::AtomicBool;

fn connect() -> (Arc<Client>, Arc<Mutex<fake::FakeState>>) {
    let (r, w, st) = fake::spawn();
    let c = Client::new(Box::new(r), Box::new(w), Box::new(|| {}));
    (c, st)
}

fn pattern(n: usize) -> Vec<u8> {
    (0..n).map(|i| (i * 31 + i / 7) as u8).collect()
}

#[test]
fn hello_ls_df() {
    let (c, st) = connect();
    let h = c.hello().unwrap();
    assert_eq!(h["app"], "SCHOOL");
    assert_eq!(h["proto"], 1);
    let roots = c.ls("/").unwrap();
    assert_eq!(roots.len(), 2);
    st.lock().unwrap().files.insert("/sd/a \"q\".txt".into(), vec![1, 2, 3]);
    let l = c.ls("/sd").unwrap();
    assert_eq!(l, vec![Entry { n: "a \"q\".txt".into(), d: 0, s: 3, t: 1700000000 }]);
    let df = c.df().unwrap();
    assert_eq!(df["sd"]["total"], 9000);
}

#[test]
fn device_errors_carry_code() {
    let (c, _) = connect();
    let e = c.ls("/etc").unwrap_err();
    assert_eq!(e.code, "denied");
    let e = c.rm("/sd/none").unwrap_err();
    assert_eq!(e.code, "notfound");
}

#[test]
fn put_then_get_roundtrip_various_sizes() {
    let (c, st) = connect();
    let cancel = AtomicBool::new(false);
    for size in [0usize, 1, 4095, 4096, 4097, 100_000] {
        let data = pattern(size);
        let path = format!("/sd/Café résumé {size}.bin");
        let mut last = (0, 0);
        c.put(&path, &mut Cursor::new(data.clone()), size as u64, &mut |d, t| last = (d, t), &cancel)
            .unwrap();
        assert_eq!(last, (size as u64, size as u64));
        assert_eq!(st.lock().unwrap().files.get(&path).unwrap(), &data);
        let mut out = Vec::new();
        let n = c.get(&path, Some(size as u64), &mut out, &mut |_, _| {}, &cancel).unwrap();
        assert_eq!(n as usize, size);
        assert_eq!(out, data);
        // size unknown: read until the empty frame
        let mut out2 = Vec::new();
        c.get(&path, None, &mut out2, &mut |_, _| {}, &cancel).unwrap();
        assert_eq!(out2, data);
    }
}

#[test]
fn get_retries_after_bad_crc_then_gives_up() {
    let (c, st) = connect();
    let cancel = AtomicBool::new(false);
    st.lock().unwrap().files.insert("/sd/f".into(), pattern(500));
    st.lock().unwrap().bad_get_crc = 1;
    let mut out = Vec::new();
    c.get("/sd/f", Some(500), &mut out, &mut |_, _| {}, &cancel).unwrap();
    assert_eq!(out, pattern(500));
    st.lock().unwrap().bad_get_crc = 10;
    let e = c.get("/sd/f", Some(500), &mut Vec::new(), &mut |_, _| {}, &cancel).unwrap_err();
    assert_eq!(e.code, "crc");
}

#[test]
fn put_cancel_stops_early() {
    let (c, st) = connect();
    let cancel = AtomicBool::new(false);
    let data = pattern(50_000);
    let mut calls = 0;
    let e = c
        .put("/sd/x", &mut Cursor::new(data), 50_000, &mut |d, _| {
            calls += 1;
            if d >= 8192 {
                cancel.store(true, Ordering::Relaxed);
            }
        }, &cancel)
        .unwrap_err();
    assert_eq!(e.code, "cancelled");
    assert!(!st.lock().unwrap().files.contains_key("/sd/x"));
}

#[test]
fn mv_rm_mkdir_time_shot_ring() {
    let (c, st) = connect();
    st.lock().unwrap().files.insert("/sd/a".into(), vec![9]);
    c.mv("/sd/a", "/sd/b").unwrap();
    assert_eq!(c.mv("/sd/b", "/sd/b").unwrap_err().code, "exists");
    c.rm("/sd/b").unwrap();
    c.mkdir("/sd/new folder").unwrap();
    assert!(st.lock().unwrap().dirs.contains(&"/sd/new folder".to_string()));
    c.set_time(1_800_000_000, Some("CET-1CEST,M3.5.0,M10.5.0/3")).unwrap();
    assert_eq!(
        st.lock().unwrap().time,
        Some((1_800_000_000, Some("CET-1CEST,M3.5.0,M10.5.0/3".to_string())))
    );
    let (w, h, px) = c.shot().unwrap();
    assert_eq!((w, h, px.len()), (240, 135, 240 * 135 * 2));
    let rl = c.ring_list().unwrap();
    assert_eq!(rl[0]["key"], "built-in:dawn");
    c.play("built-in:dawn").unwrap();
    c.stop().unwrap();
}

#[test]
fn disconnect_wakes_waiters_and_runs_on_close() {
    let (r, w, _st) = fake::spawn();
    let closed = Arc::new(AtomicBool::new(false));
    let cl = closed.clone();
    let c = Client::new(Box::new(r), Box::new(w), Box::new(move || cl.store(true, Ordering::SeqCst)));
    c.hello().unwrap();
    c.close();
    for _ in 0..100 {
        if closed.load(Ordering::SeqCst) {
            break;
        }
        std::thread::sleep(Duration::from_millis(20));
    }
    assert!(closed.load(Ordering::SeqCst));
    assert_eq!(c.hello().unwrap_err().code, "disconnected");
}

#[test]
fn silent_device_times_out() {
    // reader that never produces anything and a writer that swallows bytes
    struct Quiet;
    impl Read for Quiet {
        fn read(&mut self, _: &mut [u8]) -> std::io::Result<usize> {
            std::thread::sleep(Duration::from_millis(10));
            Err(ErrorKind::TimedOut.into())
        }
    }
    let c = Client::new(Box::new(Quiet), Box::new(std::io::sink()), Box::new(|| {}));
    let e = c.request("hello", Duration::from_millis(100)).unwrap_err();
    assert_eq!(e.code, "timeout");
    c.close();
}

#[test]
fn long_command_is_rejected_locally() {
    let (c, _) = connect();
    let long = "x".repeat(1100);
    assert_eq!(c.rm(&format!("/sd/{long}")).unwrap_err().code, "toolong");
}
