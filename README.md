# PaperTrail

A terminal document explorer with built-in version control. Final project for CS2001 Data Structures, Fall 2026.

## Build and run

```
make                         # ./papertrail, zero warnings (g++ and clang++)
./papertrail                 # interactive
./papertrail script.txt      # run a script, then exit with the allocation report
make unit                    # unit tests of every hand-written structure
make test                    # every script in tests/ against its expected transcript and exit status
sh tests/run_tests.sh        # the same without make (Windows: tests\run_tests.ps1)
```

Requires a C++17 compiler. Only `std::string` and iostream are used from the standard library.

## Layout

```
src/ds.h            DynArray, RingQueue, Stack, HashMap/HashSet, BoundedMinHeap, stableSort, hashes
src/linetree.*      order-statistic AVL tree + LineID map (document text)
src/bptree.*        B+ tree inverted index (order BPLUS_ORDER = 4; fuzz uses 3)
src/bloom.h         Bloom filter and counting Bloom filter (double hashing)
src/engine.*        console, scripts, parsing, validation, shared helpers
src/explorer.cpp    folders, path table, ls/star/props, recycle bin
src/text.cpp        add/insert/edit/delete, staging, save, discard, show, authors
src/history.cpp     commit DAG, ref counting, log, view, fork, common (LCA)
src/merge.cpp       merge + conflict resolution
src/search.cpp      index upkeep, search, blocklist, similar, fptest
src/graph.cpp       links, backlinks, related (BFS), broken, orphans, embeds (DFS)
src/checker.cpp     invariant checker (check on|off)
src/fuzz.cpp        seeded fuzzer (fuzz <seed> <count>)
src/tracker.cpp     global operator new/delete allocation tracker
tests/              one script per worked example in the spec + expected outputs
REPORT.md           complexity justifications and the false-positive experiment
```

## Verification done

* All worked examples in the specification reproduce their transcripts, including merges A to D, search, links, embeds, the blocklist, the bin and limits.
* 111 unit checks built from the spec's traces: hash buckets, ring-queue growth, heap, stable sort, AVL single and double rotations, and B+ tree split, borrow and merge.
* 42 fuzz seeds × 5,000 commands with the invariant checker on: all pass. The fuzzer generates only commands the engine accepts, so replaying any log prints no `error:` line.
* `run fuzz_<seed>.txt` (or `./papertrail fuzz_<seed>.txt`) replays a fuzz log in the fuzzer's own setup: a fresh engine, B+ tree order 3, checker on.

## Limits beyond the specification

* `fptest` accepts m up to 16,777,216, k up to 1,000 and n up to 1,000,000; larger values print an error that names these limits.
* Every other numeric argument (line numbers, `restore`, `related`, `similar`, `fuzz`) accepts any number of digits.
* A restored name never exceeds 32 characters: the part before the extension is shortened from its end when `_restored` would not fit.
* AddressSanitizer and UBSan are clean, and every run reports `0 live` allocations.
