fn f(n: i32) {
    let p = Box::new(0u8);
    if n == 0 { drop(p); }
    drop(p);
}
fn main() { f(0); }
