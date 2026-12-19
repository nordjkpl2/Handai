use std::sync::Mutex;
static G: Mutex<Option<&'static i32>> = Mutex::new(None);
fn keep(p: &'static i32) { *G.lock().unwrap() = Some(p); }
fn main() {
    { let x = 5; keep(&x); }
}
