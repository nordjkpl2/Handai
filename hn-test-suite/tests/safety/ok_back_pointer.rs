struct Node<'a> { next: Option<&'a mut Node<'a>>, prev: Option<&'a Node<'a>> }
fn main() {
    let mut b = Node { next: None, prev: None };
    let mut a = Node { next: None, prev: None };
    a.next = Some(&mut b);
    b.prev = Some(&a);
}
