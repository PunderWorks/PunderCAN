//! A byte FIFO of `N` bytes, no heap (C++ `ByteRing`).

pub struct ByteRing<const N: usize> {
    buf: [u8; N],
    head: usize,
    len: usize,
}

impl<const N: usize> Default for ByteRing<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> ByteRing<N> {
    pub const fn new() -> Self {
        Self {
            buf: [0; N],
            head: 0,
            len: 0,
        }
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn capacity(&self) -> usize {
        N
    }

    pub fn space(&self) -> usize {
        N - self.len
    }

    /// Appends what fits of `data`; returns how many bytes.
    pub fn push(&mut self, data: &[u8]) -> usize {
        let n = data.len().min(self.space());
        for (i, &b) in data[..n].iter().enumerate() {
            self.buf[(self.head + self.len + i) % N] = b;
        }
        self.len += n;
        n
    }

    /// Copies up to `out.len()` bytes from the front without removing them.
    pub fn peek(&self, out: &mut [u8]) -> usize {
        let n = out.len().min(self.len);
        for (i, o) in out[..n].iter_mut().enumerate() {
            *o = self.buf[(self.head + i) % N];
        }
        n
    }

    pub fn drop_front(&mut self, n: usize) {
        let n = n.min(self.len);
        if N > 0 {
            self.head = (self.head + n) % N;
        }
        self.len -= n;
    }

    pub fn pop(&mut self, out: &mut [u8]) -> usize {
        let n = self.peek(out);
        self.drop_front(n);
        n
    }

    pub fn clear(&mut self) {
        self.head = 0;
        self.len = 0;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn wraps_and_keeps_order() {
        let mut r = ByteRing::<4>::new();
        assert_eq!(r.push(&[1, 2, 3]), 3);
        let mut out = [0u8; 2];
        assert_eq!(r.pop(&mut out), 2);
        assert_eq!(out, [1, 2]);
        assert_eq!(r.push(&[4, 5, 6, 7]), 3); // one doesn't fit
        assert_eq!((r.len(), r.space(), r.capacity()), (4, 0, 4));
        let mut out = [0u8; 8];
        assert_eq!(r.peek(&mut out), 4);
        assert_eq!(&out[..4], &[3, 4, 5, 6]);
        r.drop_front(10);
        assert!(r.is_empty());
        r.push(&[9]);
        r.clear();
        assert_eq!(r.pop(&mut out), 0);
        let mut empty = ByteRing::<0>::new();
        assert_eq!(empty.push(&[1]), 0);
        empty.drop_front(1);
    }
}
