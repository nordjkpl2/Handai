struct P { x: i32 }
fn make() -> P { P { x: 1 } }
fn main() {
    let p;
    { p = &make(); }
    println!("{}", p.x);
}
