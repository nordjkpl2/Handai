fn destroy(_p: Box<i32>) {}
fn main() {
    let p = Box::new(3);
    destroy(p);
    println!("{}", p);
}
