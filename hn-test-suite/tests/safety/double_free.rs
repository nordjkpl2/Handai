fn main() {
    let p = Box::new(1);
    drop(p);
    drop(p);
}
