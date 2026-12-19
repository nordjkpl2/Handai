fn main() {
    let release: fn(Box<i32>) = drop;
    let p = Box::new(2);
    release(p);
    println!("{}", p);
}
