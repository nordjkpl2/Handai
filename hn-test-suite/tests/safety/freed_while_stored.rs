fn main() {
    let p = Box::new(1);
    let tab = vec![&*p];
    drop(p);
    println!("{}", tab[0]);
}
