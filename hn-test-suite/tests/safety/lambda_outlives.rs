fn main() {
    let f: Box<dyn Fn() -> i32>;
    {
        let v = Box::new(5);
        let q = &*v;
        f = Box::new(move || *q);
    }
    f();
}
