struct S { d: Box<i32> }
fn main() {
    let p = S { d: Box::new(1) };
    let q = &p.d;
    drop(p.d);
    println!("{}", q);
}
