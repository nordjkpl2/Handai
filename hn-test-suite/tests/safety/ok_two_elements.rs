fn swap(a: &mut i32, b: &mut i32) { std::mem::swap(a, b); }
fn main() { let mut v = [1, 2]; swap(&mut v[0], &mut v[1]); }
