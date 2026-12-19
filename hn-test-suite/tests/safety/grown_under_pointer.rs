fn main() {
    let mut v = vec![0; 4];
    let first = &mut v[0];
    v.push(1);
    *first = 1;
}
