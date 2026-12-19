fn f<'a>() -> &'a i32 { let x = 3; &x }
fn main() { println!("{}", f()); }
