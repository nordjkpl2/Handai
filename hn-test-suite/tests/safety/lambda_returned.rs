fn make() -> Box<dyn Fn() -> i32> { let x = 5; Box::new(|| x) }
fn main() { make()(); }
