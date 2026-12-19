fn drop_one(a: &mut Vec<Box<i32>>, i: usize) {
    let r = &a[i];
    a.remove(i);
    println!("{}", r);
}
fn main() { drop_one(&mut vec![Box::new(1)], 0); }
