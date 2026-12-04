# Project Gotham Racing 4: the not-exact forms, with their censuses

The base's not-exact code-generation forms and threading keys (docs/off-by-default.md sections 2, 4, 7 and 13; the
porting prompt's step 7), checked on PGR4 as pgr3-nx checked them on PGR3 (pgr3-nx's docs/pgr3-near-exact.md). Each
census is a PC run of the plain PC build (`BLUR_FPCR_ONE_MODE` OFF there) with `banjo_diag_runtime_census = true`, the
"[census]" lines every 10 s. The rule: a form whose census counts 0 in every gameplay window is cleared; one that counts
has its sites looked at and stays off until the user decides.

## The scene

| Run | What it played | Windows | Flush-mode switches a second | FPU-mode regions a second |
|---|---|---|---|---|
| census1 (2026-12-04, out/pc_runs/census1, 330 s) | the logos, the intro, a new profile, the menus to Catch Me If You Can's first street race at St Petersburg, the accelerator held from 170 s (the car round the walls to lap 3) | 32 of 10 s (16 in the race) | about 575,000 (each an `msr fpcr` on the console that the Switch build leaves out) | about 283,000 |

One scene: the other cities, the weather, night, the other modes and Geometry Wars are not measured yet.

## The table

| Item | Switch | Census (census1, cumulative) | Sites | Verdict | In the build |
|---|---|---|---|---|---|
| CG-13, one flush mode | `BLUR_FPCR_ONE_MODE` (ON in the base's Switch build) | 976 of 283,442 FPU-mode regions a second with a denormal operand or an underflow (0.34 %), 718 any-mode cold paths a second | 30.9 % at one scalar load, `sub_8282EE58` `lfs f1,12(r11)`: a float getter reached only through a pointer (returns a constant when r5 is not 0, else the field at `[this+16] + r4 + 12`; PGR3's top site had the same shape, a virtual getter `lfs f1,12(r3)`); then vector code (55 %: the Xenon's VMX flushes anyway), one `stfs f31,92(r31)` (`sub_8281A8E0`, 5.9 %), three scalar loads of `sub_82437FC0` (0.3 %), and `banjo::FormsSelfCheck`'s own (the start-up self-check) | **Not classified**: what the getter's callers do with a flushed value is unknown. Left as the base ships it, as PGR3 did: **a decision for the user** with this evidence | ON (the base's Switch default) |
| #1 signalling NaNs at float copy stores | REX_NX_SNAN_PASS (BLUR_NEAR_EXACT) | 0 | none | Cleared | off (the cleared set's NRO not built) |
| #2 NaNs into float-to-integer conversions | REX_NX_FCTI_NO_NAN (BLUR_NX_ONLY) | 0 | none | Cleared (PGR3: 23,510) | off |
| #17 divisions by zero, INT_MIN / -1 | REX_NX_DIV_NO_CHECK | 0 signed, 0 INT_MIN / -1, 0 unsigned | none | Cleared | off |
| #41 float compares with a NaN | REX_NX_FCMP_NO_UN | 7,432 | not listed | Not cleared | off |
| #42 vector max / min lanes that differ | REX_NX_VMINMAX_FAST (BLUR_NX_ONLY) | 3,455,276 of 155,466,669 lanes (2.2 %) | not listed | Not cleared | off |
| #5 integer compares copying XER[SO] = 1 | REX_NX_XER_SO_ZERO | 0 | none | Cleared | off |
| fp_sign_ops (exact only without round-up / round-down) | `BANJO_GEN_FP_SIGN_OPS` (ON in the base) | FPSCR rounding mode written: to nearest 42, toward zero 0, **up or down 0** | | **Exact for this game** (PGR3: 1.15 M round-up / round-down writes, OFF there) | ON (the base's) |
| h. the denormal flush of the float copies | REX_SSASR_PURE_FLUSH | denormal singles through float copies 138,268 | | Not cleared | off |
| g. relaxed floats | SSASR_RELAXED_FLOATS | single operations with an input that is not a single 63,698 of 1.018 G; the relaxed result 1 ulp or less apart 3,489, more than 1 ulp 0, NaN / infinite differences 0 | | a picture change: the user's decision | off |
| b-f, i, j (r1 assume, ABI trust, the stack-frame elisions, loose barriers, NaN signs, LiveOut trimming, call reloads, the submit worker, setter log, draw runs, tags narrowing) | | not measured: each needs a guard or census build of its own (the prompt's step 7 b-j) | | not cleared | off |

The related exact items (cumulative, census1): #3 FPSCR writes 42 (0 changing the mode), #4 FPSCR reads 42; #32 71
words written by guest compare-and-swaps, 64 by one thread only (5.13 M of 10.57 M); #38 card marks of the generated tree
14.0 G; #57 / #34 single-object waits that succeeded 239,671, polls 60,914 (21,429 timed out). Blur's node-loop audio
census: 0 (PGR4's mixer is not Blur's).

## The threading keys (step 7 k)

| Key | Census (race windows, a second) | Threshold | Verdict |
|---|---|---|---|
| `kernel_handle_lookup_striped` (port 401) | handle lookups about 2,550 a second, **1-3 of them a window found the global lock taken** (every race window but one; 408 in the run, up to 518,000 lookups a second in the loads) | about 10,000 a second, or any that found the lock taken | **Fine**. The PC check run with it on (out/pc_runs/striped1, 300 s, the same scenes): the same three errors as without (`ResolvePath(\Device)`, `XMPGetInfo` twice), no guest thread stuck, the race as before, 0 lookups finding the lock taken. On in the player's toml once its Ryujinx check is clean (below) |
| `kernel_critsec_direct_futex` (port 402) | critical-section waits 7-39 (233 at most, in a load) | about 100 a second in gameplay | Below: off |
| `thread_mutant_acquire_fast` (port 403) | mutant waits 30 (4,640 at most, in a load) | about 1,000 a second in gameplay | Below: off |
| `thread_event_pulse_exact` (port 404) | PulseEvent 0, SignalObjectAndWait on an event 0 | both above 0 | Nothing to act on: off |
| `REX_THREADING_HORIZON_WAITS` (CMake, port 400) | no census line | the profile's waits | Not measured (needs a console profile) |
