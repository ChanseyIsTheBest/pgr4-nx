# The memory predictor: fetching a game's data before it asks

A guide for any port of the base: what the predictor is, what it is worth, how to make a game's own rules for it, what it
costs, and what has been tried and lost. The short form of the steps is in both prompts
([porting](porting-a-360-game-prompt.md), [rebasing](rebasing-a-port-prompt.md)); the numbers behind it are in
[game-code-ideas.md](game-code-ideas.md), batch 3.

Not to be confused with the [shader variant predictor](shader-variant-predictor.md), which is about shaders.

## In short

- The game code of these ports stands still 40 to 50 % of its time on the Switch, waiting for memory. A trip to the
  memory takes about 80 ns there, some 160 cycles.
- The predictor asks for data some steps before the game reads it, with the processor's prefetch instruction. **It only asks:
  what it predicts is never used as data, so a wrong prediction costs a little time and can never change the game.**
- Each game has its own rules, a text file of at most some dozens of lines. They are found on the PC by themselves: a
  recording of the game's memory accesses, a timing model of the Switch's caches, and a search.
- It is a compile-time thing. The player needs no file, no training and no setting.

## What it is worth, and what is proven

Beautiful Katamari, plain builds, handheld at CPU 1963.5 / GPU 691.2 / memory 2733 MHz: CPU seconds over 190 s of the title's
attract loop with its three gameplay demos (2026-12-13):

| Build | Main thread | Draw thread | All threads |
| --- | --- | --- | --- |
| Before batch 3 (two runs) | 76.2 | 56.5 | 180.1 |
| Batch 3's universal ideas without the predictor (one run) | 71.0 (-7 %) | 52.5 (-7 %) | 167.9 (-7 %) |
| With 39 rules (and some smaller ideas, two runs) | 54.5 (-28 %) | 50.5 (-11 %) | 150.0 (-17 %) |
| With 82 rules, 20 of them learned (two runs) | 54.2 (-29 %) | 50.1 (-11 %) | 149.5 (-17 %) |

Two runs of one build are up to 2 % apart, so the last two rows are the same. About 4 points of the main thread's 28 are work on Katamari's own
hand-written natives, which another game does not get.

In the model the 39 rules take the main thread's waiting from 43 to 20 % of its time. The best single rule is worth 4 %, most
well under 1 %: it is the sum that counts.

| Rules | State |
| --- | --- |
| `lines`, `ahead`, `list`, `array`, `via` | **Proven** on the console (the table above) |
| `path2`, `path3` | In the 39 rules above; too few to show by themselves |
| `log`, `logat` (the learned ones) | **No gain on the console.** The model promised -2.7 % on the main thread and -4.4 % on the draw thread; two runs of each build gave -0.6 and -0.8 %, inside the noise. Nothing got worse either. The search tries them only with `--logs`; no game's rules have them. Worth a try only for a game whose busiest waits lie behind pointers without any fixed distance, and then with two console runs of each build |

## How it works

### Rules with a fixed distance

Many loops walk over objects that lie at regular distances, in an array of pointers, or in a list. One rule is one line: the
address of the guest load, the kind, and the offsets to ask for.

| Rule | Asks for |
| --- | --- |
| `ADDR lines 64 1840` | What lies so many bytes behind the pointer this load gets: more lines of the object, or the next object |
| `ADDR ahead 128` | What lies so many bytes behind the load's own address: a walk through an array |
| `ADDR array 8 0 64` | The array's entry 8 bytes further on, and there the lines at 0 and 64 |
| `ADDR list 1500 64` | The next node (its pointer lies 1,500 bytes into this one), and there the line at 64 |
| `ADDR via 4 36 8` | The next entry, the pointer at 36 in it, and what that points to; `path2` and `path3` go one and two pointers further |

An `f` behind an offset (`2032f`) asks for it into the L2 cache only. `#` starts a comment.

### Learned rules: the log (off unless asked for)

Some objects lie anywhere. No distance leads to the next one, but a game does nearly the same work every frame, so they come
**in the same order as the last time**.

| Rule | Asks for |
| --- | --- |
| `ADDR log 3 11 12 24` | The object that came 3 visits later the last time, its lines at 12 and 24. 2^11 = 2,048 visits are remembered |
| `ADDR logat 4 12 0` | The same for a load without a pointer (a table read by an index): its addresses are remembered |

1. At each visit the pointer is written at the end of the log.
2. A second place in the log marks where the last round had this same pointer. If it matches, the mark moves on by one.
3. What stands a few places further on is what comes next: ask for it.
4. No match: look up to seven places further (objects that are gone), else stay (a new object). Lost twice in a row: a small
   index, which holds every eighth pointer, finds the place again.

It learns in one round and keeps learning, so a new level needs nothing. In Katamari's recordings most of the pointers that
no fixed distance reaches were predicted right 80 to 100 % of the time, up to eight visits ahead.

**Why a log and not a table.** A table by the pointer ("after A comes B") says the same, but each of its words is used
once a frame, and by then the game has pushed it out of the cache: the larger the table, the more it knew and the slower it
was. A log is read in order, sixteen visits to a cache line.

### Why it is safe

- A prefetch changes nothing in the game's memory or registers and cannot fault.
- `array`, `list`, `via` and the paths read a word ahead of the game, through an address that is a guess. It is followed only where a
  guest object can lie, and the Switch's exception handler knows these reads: one that fails gets 0 and the program goes on. The first
  frame tests that and logs it.
- `log` and `logat` read nothing but their own memory, and every place in it is masked. Threads that share one can only spoil a
  prediction.
- A PC build reads no guess at all, and its self-check compares the code as always.

## Another game

Nothing in it is written for Katamari but the two rules files. The tools, the model and the learned rules take any game of the base
as it is.

| What differs from game to game | What to do |
| --- | --- |
| The rules | Make the game's own (below): about an hour, nearly all of it the machine's |
| The busy places | Choose three that this port measures. A game with very different modes (a race, a menu hub, a cut scene) wants one recording of each that is too slow |
| How much it gives | Not known before it is measured. It helps where the game thread waits for memory; a game limited by the GPU or by the render thread gains headroom, not frames |
| Its frame rate and threads | Nothing: a log learns by visits, not by frames, and the search leaves out threads that hardly wait |

What can get in the way: the port has to play on the PC, has to be on a base with batch 3, and its hand-written natives keep rules
out of the functions they replace. Only Katamari has been done so far, so the first other game is also the first test of that claim.

## Making a game's rules

Do this once the game plays on the PC, and for a Switch port before the PGO training. It needs the game, about 2 GB of disk and about an
hour, nearly all of it the machine's.

**1. Start from nothing.** The base's rules are addresses in Beautiful Katamari's code. Delete
`app/src/cpu/hot/prefetch_ahead.txt` and `app/src/cpu/hot/silent_stores.txt`. A game without them gets no rules and no harm.

**2. Keep two copies of the generated code:**

- `RAW`: `app/generated` as `rexglue codegen --ignore-stamp` wrote it, before `tools/post_codegen.py`.
- `GEN`: `app/generated` after `tools/post_codegen.py`, the one the next step builds. A recording names lines of exactly these files,
  so it is worthless without them. Both tools below stop with "not the generated code the ... was built from" when they get another tree.

**3. Build the recorder:** a PC build ([building.md](building.md)) in a folder of its own, with `-DRENUT_MISS_CENSUS=ON`.

**4. Record.** Run it with `--banjo_cpu_enhancements=false` (the optimised copies are not recorded) and go to a busy place, the ones this port measures.
It runs at a few frames a second. Then, in the program's folder:

```
touch logs/miss_trace.go
```

Some seconds later the file is gone and `logs/miss_trace_1.bin` is there (36 million accesses, 432 MB). Do that at **three
different places in one run** of the program: each run numbers the code's lines anew, so recordings of two runs do not go together. Keep
that run's `logs/miss_trace_sites.txt` and `logs/miss_silent.txt` too.

**5. Build the model** (devkitPro's clang64; its `bin` has to be in the PATH):

```
clang++ -std=c++23 -O3 -static -Iapp/src tools/miss_replay.cpp -o miss_replay.exe
```

**6. The stores that change nothing** (a small extra from the same run):

```
python tools/silent_stores.py --make logs/miss_silent.txt --gen GEN --raw RAW --rules app/src/cpu/hot/silent_stores.txt
```

**7. Search.** The last recording is the test: the search never sees it.

```
python tools/prefetch_tune.py logs/miss_trace_1.bin logs/miss_trace_2.bin logs/miss_trace_3.bin --sites logs/miss_trace_sites.txt --gen GEN --raw RAW --replay miss_replay.exe --silent app/src/cpu/hot/silent_stores.txt --out app/src/cpu/hot/prefetch_ahead.txt
```

A quarter of an hour to an hour on 16 threads. It prints each rule it takes, and at the end what they are worth on the test recording,
thread by thread. `--logs` tries the learned rules too; `--start FILE` goes on from earlier rules; `--least 0.0004` asks more of each rule.

**8. Build with them:** `tools/post_codegen.py`, then the Switch build. `python tools/prefetch_ahead.py --gen app/generated --retune` changes
the numbers of rules that are in the code already, without the whole of it.

Delete the recordings afterwards. The rules stay good when the code is generated again or the base is synced: they go by guest address.
Make them again for another title update, or when the port's busy places have changed.

## Checking on the console

1. The log's first frame says `[prefetch] a look-ahead's read where nothing is: 0, and the program goes on (as it should)`. If it says
   anything else, build with `-DRENUT_PREFETCH_AHEAD=OFF` and report it.
2. Measure with and without: the same scene, the same clocks, **each thread's CPU time**, not the frame rate (a game at its cap
   shows nothing). **Add up the whole scene, from before its start to after its end.** Do not pick 10 s reports from inside it: a scene's load
   changes, which part a report hits depends on when the run began, and Katamari's same file read 2 % (main thread) and 4 % (all) apart that way.
   Run each build twice and keep the rules only if the limiting thread's time falls by more than the two runs differ.
3. `logs/rex/rex_profile.log`, "look-aheads' reads": guesses that fault. More than a few a second is a bad rule; the report names the load.
4. `tools/console_waits.py` (a build with `-DBANJO_SWITCH_GAME_LINES=ON`) says which guest instructions still wait.

The model is fitted to the clocks above. A trip to the memory is a time, not a number of cycles, so at other clocks give the search
the cycles it takes there, `--model "--memory N"` (80 ns x the CPU's GHz is a first guess). Nobody has measured the rules at
stock clocks yet: expect less, the waits are a smaller part of the time there. It followed the main thread
within 0.2 % of a core over the five builds it was fitted to, but promises too much for the draw thread and for what comes after the first large
gains: take its last few per cent as a maybe.

## What it costs

| | |
| --- | --- |
| A rule with a fixed distance | Two to about seven instructions, and one for each further line |
| `log`, `logat` | About 22 instructions a visit with three lines; every eighth visit a short call more |
| Memory | Nothing for fixed rules; 4.5 bytes a remembered visit for a log (2^11: 9 KB) |
| Memory traffic | Katamari: a fifth more lines from the memory, by the model |

The search charges all of that, so a rule it keeps has paid for itself in the model. At Katamari's hardest place a log
saves 0.8 % of the main thread's time there and costs 0.2 %; on the console the sum of twenty did not show.

## What lost

| Tried | What happened |
| --- | --- |
| All lines of an object into the L1 at once | Few misses can be open at a time, and a prefetch that finds no room waits: 7 to 11 % of the main thread stood on prefetches. The first lines go into the L1, the others into the L2 (`f`) |
| Prefetches for stores | The store buffer hides a missed store; the prefetch waits instead. Loads only |
| A guess followed without a check | Build B7 read through a garbage pointer and ended two minutes in. Hence the range test and the exception handler's table |
| Guesses into pages not mapped in that view | 1,000 to 4,400 faults a second ate some of the draw thread's gain. The handler maps such a page once |
| A learned table by the pointer (32 KB) | Missed the cache as often as the objects did |
| A learned list, edited when the order changed | A draw list that reorders: 12 % of a core spent moving the list |
| The remembered order alone, at lists that had a fixed distance | Saved less than its upkeep |
| The log, at the loads no fixed distance reaches (20 rules) | 80 to 100 % predicted right, no measurable gain: those waits are many and small, and each log costs its 22 instructions |

## Files and switches

| | |
| --- | --- |
| `app/src/cpu/hot/prefetch_ahead.txt` | The game's rules. None: nothing happens. `tools/ult_port_sync.py` never copies it into a port |
| `app/src/cpu/hot/silent_stores.txt` | The game's stores that change nothing. The same |
| `RENUT_PREFETCH_AHEAD` (CMake, on) | OFF compiles every rule out: the build to compare with |
| `RENUT_SILENT_STORES` (CMake, on) | OFF makes every store |
| `RENUT_MISS_CENSUS` (CMake, off) | The recorder, PC only. `RENUT_MISS_CENSUS_PREFETCH` shows what the rules leave |
| `tools/prefetch_ahead.py` | Puts the rules into the generated code (post_codegen runs it) |
| `tools/miss_replay.cpp`, `tools/prefetch_tune.py` | The model and the search |
| `tools/tests/prefetch_ahead_test.py`, `prefetch_tune_test.py`, `miss_census_test.cpp`, `silent_stores_test.py` | Their tests; run them after a change to any of these |

A rule inside a function that a hand-written native replaces never runs; the native can ask for it with the macro
`REX_PF_SITE_<address>(pointer)`.
