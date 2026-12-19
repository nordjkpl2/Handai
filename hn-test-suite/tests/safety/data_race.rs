fn main() {
    let mut n = 0;
    std::thread::scope(|s| {
        s.spawn(|| n += 1);
        s.spawn(|| n += 1);
    });
}
