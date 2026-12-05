# PaperTrail — Project Report

CS2001 Data Structures, Fall 2026 — Final Project

Team: Muhammad Ahmed (roll no. ________), ______________________ (roll no. ________), ______________________ (roll no. ________)

---

## 1. Overview

PaperTrail is written in C++17 with manual memory management. It uses no STL containers or algorithms and no smart pointers; only `std::string` and the iostream family (`iostream`, `fstream`, `iomanip`) are used. It compiles with `-Wall -Wextra -Wpedantic -Wshadow -Wconversion` and produces no warnings.

| Module | Contents |
|---|---|
| `ds.h` | dynamic array, ring queue, stack, hash map / hash set, bounded min-heap, stable merge sort, hash functions |
| `linetree.h/.cpp` | order-statistic AVL tree (`select`, `rank`, insert-after, erase) and `DocText` (tree + LineID map) |
| `bptree.h/.cpp` | B+ tree inverted index (order is a compile-time constant: 4 normally, 3 in fuzz runs) |
| `bloom.h` | plain and counting Bloom filters with double hashing |
| `engine.cpp` | console loop, scripts, parsing, input checks, breadcrumb |
| `explorer.cpp` | N-ary tree, path table, `ls`, stars, `props`, recycle bin |
| `text.cpp` | line operations, staging, `save`, `discard`, `show`, `authors` |
| `history.cpp` | commit DAG, reference counting, `log`, `view`, `fork`, LCA (`common`) |
| `merge.cpp` | merge replay table, conflicts, atomic commit |
| `search.cpp` | index upkeep, commit filters, `search`, blocklist, `similar`, `fptest` |
| `graph.cpp` | link graph, embed graph, BFS (`related`), DFS cycle check |
| `checker.cpp`, `fuzz.cpp`, `tracker.cpp` | invariant checker, seeded fuzzer, allocation tracker |

**Testing.** `tests/` holds a script for each worked example in the specification. The merge examples A to D, search, links, embeds, the blocklist and the recycle bin all reproduce the spec transcripts. `make test` compares every transcript and also checks that the program exits with status 0, because a leak makes it exit non-zero. `make unit` runs 111 unit checks built from the worked examples in Sections 5.1, 5.3.1, 5.7.1 and 5.10. Forty-two fuzz seeds of 5,000 commands each were run with the checker on, and every one passed. The fuzzer only generates commands the engine accepts: it reads the engine's state first (staged changes, shared history, stars, the blocklist, embed cycles), and replaying each of the 42 logs printed no `error:` line. All runs also passed AddressSanitizer and UBSan, and every run ends with `0 live` allocations.

**Testing tools.** The invariant checker rebuilds each document's saved text by replaying the first-parent chain of its head commit; it never takes the working text as the saved text. For a document with nothing staged it also checks that the working text equals that replay, line by line (LineID, text and author). Every fuzz log starts with a header line, and `run fuzz_<seed>.txt` (or `./papertrail fuzz_<seed>.txt`) replays it in the fuzzer's own setup: a fresh engine with B+ tree order 3 and the checker on, so the replay starts from the same state as the original run.

**Choices where the specification leaves room.** A restored item goes back to its original parent folder only if that same folder is still in the tree; a new folder created later at the same path does not count, so the item goes to `/`. It also goes back to its original place in creation order, so `ls` ties are unchanged. When the name is taken, `_restored` is inserted before the extension (the text from the last dot, as `props` reports it, so `.env` becomes `_restored.env`). Names stay within 32 characters: the part before the extension is shortened from its end when needed. `fptest` accepts m up to 16,777,216, k up to 1,000 and n up to 1,000,000 so that one command cannot exhaust memory; larger values print an error that states these limits. Other numeric arguments (line numbers, `restore`, `related`, `similar`, `fuzz`) accept any number of digits.

---

## 2. Complexity targets (Section 8)

Notation: N = lines in a document, T = distinct tokens in the index, m = B+ tree order, k = hash functions, V/E = documents/edges of a graph, C = commits reachable from two heads, P = live documents, S = shingles per document.

### 2.1 Path lookup — O(1) expected
**Bound.** `cd`, `open`, every name or path argument, and link resolution each resolve a path in O(1) expected time, plus O(L) to build the string for a path of length L.

**Justification.** The path table is a hash map from absolute path to node, using separate chaining and FNV-1a. After each insert, when size/buckets is above 0.75 the bucket array doubles and every entry is reinserted. The load factor therefore stays at most 0.75, so the expected chain length is O(1). A lookup hashes the key once and compares against O(1) entries on average. Doubling costs O(n) only after Θ(n) inserts, so it is O(1) amortised per insert.

### 2.2 select, rank, line insert and erase — O(log N)
**Bound.** `select(k)`, `rank(node)`, `insertAfter(anchor, node)` and `erase(node)` are each O(log N).

**Justification.** An AVL tree with N nodes has height at most about 1.44·log₂(N + 2), so every root-to-leaf path has O(log N) nodes.
* **select(k):** at each node it compares k with the size of the left subtree and moves one level down. That is O(1) work per level, O(log N) in total.
* **rank(node):** starts with `size(left) + 1` and walks up the parent pointers, adding `size(parent.left) + 1` each time it arrives from a right child. That is one step per level, O(log N).
* **insert:** placement walks down at most one path (to the leftmost node of the anchor's right subtree). `fixUp` then walks back to the root, updating height and size and doing at most O(1) rotations per level. Each rotation is O(1). Total O(log N).
* **erase:** finding the successor is one downward path. Relinking is O(1). `fixUp` walks to the root, with at most one single or double rotation per level. Total O(log N).
* Console commands use a line number, so they first call `select` (O(log N)). Ops use LineIDs, so they find their node through the per-document LineID hash map in O(1) expected time.

### 2.3 B+ tree search — O(logₘ T + postings)
**Bound.** The B+ tree lookup inside `search word` costs O(log_m T + p), where p is the length of the posting list. This is the Section 8 target, and it covers the index step only. The whole command does more work around it: O(D·k) for the Bloom filter test of each of the D live documents, plus O(r·log N) to print r matches, because each match needs the rank of its line in the AVL tree.

**Justification.** Every internal node except the root has at least ⌈m/2⌉ children, and all leaves are at the same depth. The height is therefore at most about log_⌈m/2⌉ T = O(log_m T). At each level the search scans at most m − 1 keys, and m is a constant. Reading the p postings from the leaf is O(p). So the index step is O(log_m T + p).

The full exact-word command is O(D·k + log_m T + p + r·log N). (1) It tests the word in the head filter of every live document: D tests of O(k) each (Section 2.4). If every filter rejects, it stops there. (2) It looks the word up in the B+ tree: O(log_m T + p). (3) For each of the p postings it checks in O(1) expected time that the document is live and passed its filter, and finds the line through the LineID hash map. (4) For each of the r ≤ p matches it prints, it computes the line number with `rank`, which is O(log N). D ≤ 50 and k = 3 are constants, so in practice the command is O(log_m T + p + r·log N).

A prefix query `search pre*` finds the first leaf in O(log_m T). It then follows leaf links over the s matching keys, which costs O(s + total postings). The merge and de-duplication pass is O(P log P) for P collected postings, and printing adds O(r·log N) as above.

### 2.4 Bloom filter query — O(k)
**Bound.** `test(token)` is O(k + |token|).

**Justification.** h1 = FNV-1a and h2 = djb2 | 1 are each computed once, in O(|token|) (a constant for bounded words). Position i is (h1 + i·h2) mod m, computed in O(1). At most k bits (or counters) are read, and the query stops at the first zero. The cost does not depend on m or on the number of items stored. The counting filter works the same way.

### 2.5 backlinks — O(number of backlinks)
**Bound.** `backlinks` is O(b), where b is the number of documents that link to the current one.

**Justification.** Each document keeps its own incoming adjacency list, a dynamic array of (FileID, count). `backlinks` reads that array from start to end and maps each FileID to a document through the FileID hash map in O(1) expected time. It never scans other documents or the whole graph.

### 2.6 related and the embed cycle check — O(V + E)
**Bound.** `related h` and `wouldCreateCycle(u, v)` are each O(V + E).

**Justification.**
* **related:** a BFS over the ring queue. A vertex is enqueued only the first time it is seen, because the distance map doubles as the visited set, so each vertex is dequeued at most once. When it is dequeued, its outgoing list is scanned once. Total work is Σ(1 + out-degree) = O(V + E). Hash-map visited checks are O(1) expected.
* **wouldCreateCycle:** an iterative DFS from v with an explicit stack and a visited/parent hash map. A vertex is pushed only when first discovered, and each popped vertex scans its outgoing embed list once, so each vertex and each edge is handled once: O(V + E). Rebuilding the cycle path is O(V).

### 2.7 LCA — O(C)
**Bound.** `common`, and the LCA step of `merge`, are O(C), where C is the number of commits reachable from the two heads.

**Justification.** Each traversal gets a fresh stamp. An iterative DFS over all parents marks a commit the first time it is reached and skips it after that. Each reachable commit is therefore visited once, and each parent link is followed once (a commit has at most two parents). This is done for both heads: O(C). One final pass over the commits stamped by the first head keeps the deepest one also stamped by the second (ties go to the lowest CommitID) and collects the "ahead" lists: O(C). Sorting the ahead lists for printing adds O(a log a) for a ahead commits.

### 2.8 view — O(commits on the chain × ops × log N)
**Bound.** `view cX` is O(c · o · log N), where c is the number of commits on the first-parent chain, o is the ops per commit, and N is the number of lines.

**Justification.** Walking from the head to cX and then from cX to the root touches each first-parent commit once, pushing it onto the stack: O(c). Popping then replays every op of every commit, oldest first, onto an empty tree. Each insert, delete or edit finds its line through the LineID map in O(1) and changes the AVL tree in O(log N). There are at most c·o ops, so the total is O(c · o · log N). Printing is O(N).

### 2.9 Similarity report — O(P²S + P² log k)
**Bound.** `similar k` is O(P²·S + P²·log k).

**Justification.** Building shingles, the Bloom filters (m = 10n, k = 7) and the exact sets is O(P·S). There are P(P−1)/2 = O(P²) pairs. For each pair, both containment directions test every shingle of one document against the other's filter and exact set. Each test is O(1) (k = 7 is constant, and hash-set lookups are O(1) expected), so this is O(S) per pair and O(P²S) in total. Each pair that reaches the threshold is offered to the bounded min-heap of size k, which costs O(log k): O(P² log k). Emptying the heap for the report is O(k log k). The LCA note for the reported pairs costs at most O(k·C).

---

## 3. False-positive experiment (Section 5.10)

`fptest bloom <m> <k> <n>` adds `w0 … w(n−1)` and then queries the 10,000 strings `x0 … x9999`, none of which were added. The formula column is (1 − e^(−kn/m))^k.

### 3.1 Filter size m, with k = 7 and n = 64

| m (bits) | bits per item m/n | formula | measured | positives / 10,000 |
|---:|---:|---:|---:|---:|
| 160  | 2.5  | 64.46 % | 79.72 % | 7972 |
| 320  | 5    | 13.78 % | 17.54 % | 1754 |
| 640  | 10   | 0.82 %  | 0.83 %  | 83 |
| 1280 | 20   | 0.02 %  | 0.04 %  | 4 |
| 2560 | 40   | 0.00 %  | 0.00 %  | 0 |

### 3.2 Number of hash functions k, with m = 640 and n = 64 (best k = (m/n)·ln 2 ≈ 6.9)

| k | formula | measured |
|---:|---:|---:|
| 1  | 9.52 % | 8.63 % |
| 2  | 3.29 % | 3.17 % |
| 4  | 1.18 % | 0.93 % |
| 7  | 0.82 % | 0.83 % |
| 10 | 1.02 % | 1.17 % |
| 14 | 1.90 % | 2.67 % |

### 3.3 Counting filter (same hashing, 4-bit saturating counters)

| m | k | n | formula | measured | saturated counters |
|---:|---:|---:|---:|---:|---:|
| 320 | 7 | 64  | 13.78 % | 17.54 % | 0 |
| 640 | 7 | 64  | 0.82 %  | 0.83 %  | 0 |
| 256 | 7 | 200 | 97.09 % | 97.33 % | 1 |

A counter is non-zero exactly when the matching bit would be set, so before any removals a counting filter answers exactly like a plain filter of the same m and k. That is why the m = 320 and m = 640 rows match Table 3.1. Saturation only appears when the filter is heavily overloaded (n = 200 in 256 counters, about 5.5 increments per counter on average).

### 3.4 Explaining the differences

**Between filter sizes.** The false-positive rate falls very quickly as m grows. Inserting n items sets about a fraction p = 1 − e^(−kn/m) of the bits, and a false positive needs all k probed bits to be set, which happens with probability about p^k. Doubling m roughly halves the exponent kn/m, and the result is then raised to the 7th power. So going from 5 to 10 bits per item cuts the rate from about 14 % to under 1 %, and 20 bits per item brings it to about 0.02 %. With too few bits (m = 160, 2.5 bits per item) most bits are already 1 and the filter is close to useless. The k table shows the trade-off on the other axis. Too few hash functions give each query too few chances to hit a 0. Too many fill the filter faster. The minimum is at k ≈ (m/n) ln 2 ≈ 6.9, and the measured minimum is at k = 7, matching the theory. This is why the similarity checker uses m = 10n with k = 7 (expected rate about 0.8 %).

**Between measured and formula rates.** Around the design point (m/n = 10, k = 7) the measurement matches the formula closely: 0.83 % against 0.82 %. Four effects explain the larger gaps at the extremes:
1. *One fixed filter.* All 10,000 queries test the same set of n items, so the measured rate estimates the false-positive rate of this particular filter, not the average over all filters. If the k probe positions of a query were independent and uniform, that rate would be about (actual fill fraction)^k. This is a prediction, not an exact identity: the program uses double hashing and a fixed query set (points 2 to 4 below). A small difference between the actual fill and the expected 1 − e^(−kn/m) is raised to the k-th power. We counted the set bits after inserting `w0 … w63`:

   | m | expected fill | actual fill | actual fill^7 | measured |
   |---:|---:|---:|---:|---:|
   | 160 | 0.939 | 0.969 | 80.1 % | 79.7 % |
   | 320 | 0.753 | 0.778 | 17.3 % | 17.5 % |
   | 640 | 0.503 | 0.503 | 0.82 % | 0.83 % |

   Once the real fill is used, the "fill^k" prediction comes much closer to the measurement (80.1 % predicted against 79.7 % measured at m = 160, and 17.3 % against 17.5 % at m = 320). The small gaps that remain come from points 2 to 4. At small m, 64 strings happened to cover a few percent more bits than average, and the 7th power magnifies that difference.
2. *Double hashing is not k independent hashes.* The positions h1 + i·h2 (mod m) form an arithmetic progression. Two keys with similar (h1, h2) probe correlated positions. The formula assumes k independent, uniform positions.
3. *Correlated keys.* `w0 … w63` and `x0 … x9999` differ only in a few trailing characters. FNV-1a and djb2 spread these well but not perfectly, especially in the low bits used by `mod m`.
4. *Sampling noise and approximation.* With 10,000 queries a rate near 1 % has a standard error of about 0.1 percentage points, and at rates of 0.02 % only a handful of positives are seen (4 measured against 2 expected). The formula itself approximates the exact (1 − (1 − 1/m)^(kn))^k, which matters for small m.

In every run the filters produced only false positives, never false negatives. Every query that should be present (all `w` strings, and every token checked by the invariant checker's "no head Bloom filter has a false negative" rule) was answered "probably present".

---

## 4. How to build and run

```
make                      # builds ./papertrail (no warnings)
make unit                 # 111 unit checks of the foundations
./papertrail              # interactive prompt
./papertrail tests/history.txt   # run a script, then exit with the allocation report
make test                 # runs every spec script, compares the transcripts and checks the exit status
sh tests/run_tests.sh     # the same without make
```

Inside the program: `check on` / `check off` turn the invariant checker on and off, `fuzz 42 5000` runs the seeded fuzzer and writes `fuzz_42.txt`, and `run fuzz_42.txt` replays that run in a fresh engine with B+ tree order 3 and the checker on, as the fuzzer ran it.
