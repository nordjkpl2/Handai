fn main() {
    let p = Box::new(1);
    let r = &*p;
    drop(p);
    println!("{}", r);
}
