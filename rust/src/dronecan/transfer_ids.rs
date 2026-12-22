//! The transfer ID for every (destination, service) pair a node calls.
//!
//! DroneCAN keeps a separate transfer ID for each pair. This is a fixed table of them (as C++
//! `TransferIds`): when it is full, the pair used least recently is forgotten and starts again
//! from 0, which is harmless because receivers forget a transfer ID within a few seconds.

use super::tx::TransferId;

#[derive(Clone, Copy, Default)]
struct Entry {
    /// 0: free.
    dest: u8,
    service: u8,
    tid: TransferId,
    last_use: u32,
}

/// `N` pairs.
pub struct TransferIds<const N: usize> {
    entries: [Entry; N],
    uses: u32,
}

impl<const N: usize> Default for TransferIds<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> TransferIds<N> {
    pub fn new() -> Self {
        Self {
            entries: [Entry::default(); N],
            uses: 0,
        }
    }

    /// The transfer ID for `(dest, service)`: its own entry, else a free one, else the one used
    /// least recently. `None` only when `N` is 0.
    pub fn get(&mut self, dest: u8, service: u8) -> Option<&mut TransferId> {
        self.uses += 1;
        let uses = self.uses;
        if let Some(i) = self
            .entries
            .iter()
            .position(|e| e.dest == dest && e.service == service)
        {
            self.entries[i].last_use = uses;
            return Some(&mut self.entries[i].tid);
        }
        let victim = self
            .entries
            .iter_mut()
            .min_by_key(|e| if e.dest == 0 { 0 } else { e.last_use })?;
        *victim = Entry {
            dest,
            service,
            tid: TransferId::new(0),
            last_use: uses,
        };
        Some(&mut victim.tid)
    }

    pub fn clear(&mut self) {
        self.entries = [Entry::default(); N];
        self.uses = 0;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn each_pair_counts_on_its_own() {
        let mut t = TransferIds::<4>::new();
        assert_eq!(t.get(10, 1).unwrap().take_next(), 0);
        assert_eq!(t.get(10, 1).unwrap().take_next(), 1);
        assert_eq!(t.get(11, 1).unwrap().take_next(), 0);
        assert_eq!(t.get(10, 2).unwrap().take_next(), 0);
        assert_eq!(t.get(10, 1).unwrap().value(), 2);
    }

    #[test]
    fn a_full_table_forgets_the_pair_used_least_recently() {
        let mut t = TransferIds::<2>::new();
        t.get(10, 1).unwrap().take_next();
        t.get(11, 1).unwrap().take_next();
        t.get(10, 1).unwrap().take_next();
        // (11, 1) is the oldest: (12, 1) takes its entry.
        assert_eq!(t.get(12, 1).unwrap().value(), 0);
        assert_eq!(t.get(10, 1).unwrap().value(), 2);
        assert_eq!(t.get(11, 1).unwrap().value(), 0);
        t.clear();
        assert_eq!(t.get(10, 1).unwrap().value(), 0);
        assert!(TransferIds::<0>::new().get(10, 1).is_none());
    }
}
