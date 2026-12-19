fn main() {
    let mut list = Vec::new();
    {
        let v = Box::new(5);
        list.push(&*v);
    }
    println!("{}", list[0]);
}
