// pgr4-nx (2026-12-08): hand-written natives for the audio threads (the user: "15 hand-written natives for the CPU core
// that is busiest with audio work"). Included by banjo_hand_natives.h at its end, inside namespace banjo::hand, so the
// helpers there (detail::, katamari::, pgr4::) are in scope. No #include lines.
//
// Evidence: the console race of build e50 (out/console_logs/bench/cmp_e50_b, reports 26-52, 270 s of racing, stock
// clocks, the ELF out/elf/renut_e50.elf). The game's audio runs on two guest threads that float over cores 0-2 (mask
// 0x7): XT@827FF688 (the game's software mixer: voices, effects, buses; 74.6 % of a core, 2873 busy samples) and
// XT@8291DA20 (the XAudio render thread and its submix callbacks; 32.7 %, 1694 samples). The host's XMA decoder (Opus)
// and audio output run on core 3 and have no guest code. Samples inside the machine copies were named by their guest
// function with the shards compiled again with -g1 (line tables only; the code is the e50 build's byte for byte).
//
// Every native here is EXACT: the same guest stores (bytes, stack words and store cards), the same registers left as
// the machine copy leaves them (hand.txt exact= names them all), the flush mode as the copy leaves it. Each was written
// from the copy's own statements (app/generated/hot/n_<ADDR>.h), changing only the cost its samples showed; anything it
// does not cover exactly it declines before writing (the copy then runs). Checked on the PC host against the copies'
// statements with random inputs (docs/pgr4-notes.md, "The audio threads' hand natives", says how).
//
// Guest function addresses may be named in this folder only (tools/localize_native.py reads every other source's
// addresses as hooked functions).
#pragma once

namespace pgr4a {

[[gnu::always_inline]] inline float F32(uint32_t w) {
  float f;
  std::memcpy(&f, &w, 4);
  return f;
}
[[gnu::always_inline]] inline uint32_t U32(float f) {
  uint32_t w;
  std::memcpy(&w, &f, 4);
  return w;
}
// A guest float word as the generated code reads it into a register (lfs: single to double).
[[gnu::always_inline]] inline float LdF(uint8_t* base, uint32_t a) { return F32(pgr4::GetW(base, a)); }
[[gnu::always_inline]] inline void StF(uint8_t* base, uint32_t a, float f) { pgr4::PutW(base, a, U32(f)); }
[[gnu::always_inline]] inline void PutD(uint8_t* base, uint32_t a, uint64_t v) {
  const uint64_t be = __builtin_bswap64(v);
  std::memcpy(::banjo::hot::Raw(base, a), &be, 8);
}
[[gnu::always_inline]] inline uint64_t GetD(uint8_t* base, uint32_t a) {
  uint64_t v;
  std::memcpy(&v, ::banjo::hot::Raw(base, a), 8);
  return __builtin_bswap64(v);
}
// The store cards of [a, a + n) as the copies' own stores mark them (banjo_hot_prelude.h's card runs): only the pages
// whose card Renut reads, each card byte written only when it is not zero yet. ::banjo::hot::Card does the same for a
// range of one or two pages but clears every page's card for a longer one (cards nothing reads); this keeps the card
// bytes the copy leaves, page by page, for any length.
[[gnu::always_inline]] inline void CardV(uint8_t* base, uint32_t a, uint32_t n) {
#if !defined(BLUR_CARD_RUN_ALL_PAGES)
  if (!n) return;
  const uint32_t last = uint32_t((uint64_t(a) + n - 1) >> 12);
  for (uint32_t page = a >> 12; page <= last; ++page) ::banjo::hot::CardPage(base, page);
#else
  ::banjo::hot::Card(base, a, n);
#endif
}
// A single's bits are a NaN (quiet or signalling).
[[gnu::always_inline]] inline bool NaN(uint32_t w) { return (w & 0x7FFFFFFFu) > 0x7F800000u; }
// fcmpu's "equal" of two singles on their bits: both zeros, or the same bits and not a NaN (no float compare, so the
// flush mode does not enter: a denormal equals only itself, as with the flush mode off).
[[gnu::always_inline]] inline bool SameF(uint32_t a, uint32_t b) {
  if (((a | b) << 1) == 0) return true;
  return a == b && (a & 0x7FFFFFFFu) <= 0x7F800000u;
}

}  // namespace pgr4a

// ---------------------------------------------------------------------------------------------------------------------
// sub_8280B878 - the mixer's biquad (effect type 9 of the effect stage sub_827E45A8): r3 = the filter (+8 the channel
// count, +12/+16/+20 the wanted parameters and +28/+32/+36 the ones the coefficients were made from, +24 the clamp
// level, +40..+56 the five coefficients, the four per-channel state words x1 / y1 / x2 / y2 at +60 / +84 / +108 / +132
// + 4 ch), r4 = the samples (256 floats a channel, the channels one after another), the low byte of r6 = run. Each
// sample: y = b0 x + b1 x1 + b2 x2 - a1 y1 - a2 y2 in single precision (fmuls, fmadds, fnmsubs), then clamped to
// [-level, level] by two fsel, stored over x. r3 = 1.
// Console (e50 race, XT@827FF688): 476 of the thread's 2873 samples (16.6 %, 12 % of a core), all in the sample loop
// (inside the effect stage's copy n_827E45A8), most on the two clamps: the copy makes each fsel's test FRA >= 0 an
// integer test of the double's bits (rex::ppc::GeZeroAnyMode: fcvt, fmov to a general register, two compares, cset,
// fcsel), and the clamp of one sample feeds the next sample's recurrence, so that chain is the loop's critical path.
// The copy's statements prove the flush mode off there (REX_FLUSH_KNOWN_OFF): with it off a float compare has the same
// truth table (true for both zeros, positives and +inf; false for NaNs and negatives, denormals included), so the
// native tests d >= 0 as one fcmp. Everything else is the copy's statements in single precision.
// Writes: the zeros the copy stores at r1 - 56 / - 48 / - 40 (its f29-f31 saves) and the back chain at r1 - 144 (no
// cards, as the copy's stack stores), the samples and the four state words of each channel with their cards. Flush
// mode off, as the copy leaves it.
// Registers as the copy leaves them: f1-f13, r3 = 1, r8, r9, r10 (r1 unchanged).
// Declines: the parameters changed (the copy recomputes the coefficients through its sine and cosine), over 64
// channels, ranges that wrap or cross the physical view, the samples overlapping the filter or the stack words, the
// stack words overlapping the filter, a NaN in the clamp level or a coefficient, and a signalling NaN in the three
// samples of a channel that reach the state words unchanged (the copy's float -> double -> float of them is left to the
// copy).
namespace n_8280B878 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  using namespace pgr4a;
  if (!katamari::KOn(kP4Biquad)) [[unlikely]] return false;
  const uint32_t obj = ctx.r3.u32, buf = ctx.r4.u32, sp = ctx.r1.u32;
  if (!detail::Straight(obj, 136) || !detail::Straight(sp - 144u, 144)) [[unlikely]] return false;
  if (pgr4::Overlap(obj, 136, sp - 144u, 4) || pgr4::Overlap(obj, 136, sp - 56u, 24)) [[unlikely]] return false;
  const uint32_t p12 = pgr4::GetW(base, obj + 12), p36 = pgr4::GetW(base, obj + 36);
  if (!SameF(p12, pgr4::GetW(base, obj + 28)) || !SameF(pgr4::GetW(base, obj + 16), pgr4::GetW(base, obj + 32)) ||
      !SameF(pgr4::GetW(base, obj + 20), p36)) [[unlikely]]
    return false;
  const bool run = ctx.r6.u8 != 0;
  const uint32_t count = run ? pgr4::GetW(base, obj + 8) : 0u;
  if (count > 64u) [[unlikely]] return false;
  const uint32_t blen = count * 1024u, slen = 136u + 4u * count;
  if (count) {
    if (!detail::Straight(buf, blen) || !detail::Straight(obj, slen)) [[unlikely]] return false;
    if (pgr4::Overlap(buf, blen, obj, slen) || pgr4::Overlap(buf, blen, sp - 144u, 4) ||
        pgr4::Overlap(buf, blen, sp - 56u, 24) || pgr4::Overlap(obj + 60u, slen - 60u, sp - 144u, 4) ||
        pgr4::Overlap(obj + 60u, slen - 60u, sp - 56u, 24)) [[unlikely]]
      return false;
    // A NaN level or coefficient: which of two NaN operands an operation keeps depends on the order the compiler gives
    // them; those calls are left to the copy.
    for (uint32_t o : {24u, 40u, 44u, 48u, 52u, 56u})
      if (pgr4a::NaN(pgr4::GetW(base, obj + o))) [[unlikely]] return false;
    for (uint32_t ch = 0; ch < count; ++ch) {
      const uint32_t e = buf + ch * 1024u + 1012u;
      if (katamari::Snan(pgr4::GetW(base, e)) || katamari::Snan(pgr4::GetW(base, e + 4)) ||
          katamari::Snan(pgr4::GetW(base, e + 8))) [[unlikely]]
        return false;
    }
  }
  s.Hand(kP4Biquad, count);
  if (!s.Note(sp - 56u, 24) || !s.Note(sp - 144u, 4)) [[unlikely]] return true;
  if (count) {
    if (!s.Note(buf, blen)) [[unlikely]] return true;
    for (uint32_t k = 0; k < 4; ++k)
      if (!s.Note(obj + 60u + 24u * k, 4u * count)) [[unlikely]] return true;
  }
  // The prologue's stores: f29-f31 (locals of the copy, zero) and the back chain.
  PutD(base, sp - 56u, 0);
  PutD(base, sp - 48u, 0);
  PutD(base, sp - 40u, 0);
  pgr4::PutW(base, sp - 144u, sp);  // (stack stores mark no card, as in the copy)
  ctx.fpscr.disableFlushMode();
  // The parameter compares leave f13 = +12 and f12 = +36 (lfs).
  double d13 = double(F32(p12)), d12 = double(F32(p36));
  double d1 = ctx.f1.f64, d2 = ctx.f2.f64, d3 = ctx.f3.f64, d4 = ctx.f4.f64, d5 = ctx.f5.f64, d6 = ctx.f6.f64,
         d7 = ctx.f7.f64, d8 = ctx.f8.f64, d9 = ctx.f9.f64, d10 = ctx.f10.f64, d11 = ctx.f11.f64;
  uint64_t r8 = ctx.r8.u64, r9 = ctx.r9.u64, r10 = ctx.r10.u64;
  if (run) {
    r8 = 0;
    if (count) {
      uint32_t p = buf;
      for (uint32_t ch = 0; ch < count; ++ch) {
        const uint32_t st = obj + 84u + 4u * ch;  // r11
        const float lim = LdF(base, obj + 24);
        const float lo = -lim;                    // f0
        float f6 = LdF(base, st - 24u), f7 = LdF(base, st), f4 = LdF(base, st + 24u), f3 = LdF(base, st + 48u);
        const float b0 = LdF(base, obj + 48), b2 = LdF(base, obj + 56), b1 = LdF(base, obj + 52);  // f12 f11 f10
        const float a1 = LdF(base, obj + 40), a2 = LdF(base, obj + 44), hi = LdF(base, obj + 24);  // f9 f8 f13
        float f1 = 0, f2 = 0, f5 = 0, f29, f30, f31;
        uint8_t* q = ::banjo::hot::Raw(base, p);
        for (uint32_t it = 0; it < 64; ++it, q += 16) {
          f5 = F32(katamari::LoadW(q));
          f2 = b1 * f6;
          f30 = f5;
          f29 = f6;
          f1 = f4;
          f4 = F32(katamari::LoadW(q + 4));
          f31 = f3;
          f3 = f7;
          f6 = __builtin_fmaf(b0, f30, f2);
          f2 = f4;
          f30 = b1 * f4;
          f6 = __builtin_fmaf(b2, f1, f6);
          f1 = b1 * f5;
          f7 = -__builtin_fmaf(a1, f7, -f6);
          f6 = F32(katamari::LoadW(q + 8));
          f2 = __builtin_fmaf(b0, f2, f1);
          f7 = -__builtin_fmaf(a2, f31, -f7);
          f1 = __builtin_fmaf(b2, f29, f2);
          f31 = f6;
          f2 = f7 - lo;
          f31 = __builtin_fmaf(b0, f31, f30);
          f7 = f2 >= 0.0f ? f7 : lo;
          f2 = f5;
          f5 = f6;
          f6 = F32(katamari::LoadW(q + 12));
          f31 = __builtin_fmaf(b2, f2, f31);
          f2 = hi - f7;
          f30 = b1 * f5;
          f7 = f2 >= 0.0f ? f7 : hi;
          const float y0 = f7;
          f30 = __builtin_fmaf(b0, f6, f30);
          f2 = f7;
          f7 = -__builtin_fmaf(a1, f7, -f1);
          f7 = -__builtin_fmaf(a2, f3, -f7);
          f3 = f7 - lo;
          f7 = f3 >= 0.0f ? f7 : lo;
          f3 = hi - f7;
          f7 = f3 >= 0.0f ? f7 : hi;
          const float y1 = f7;
          f1 = f7;
          f7 = -__builtin_fmaf(a1, f7, -f31);
          f7 = -__builtin_fmaf(a2, f2, -f7);
          f2 = f4;
          f4 = f5;
          f3 = f7 - lo;
          f5 = __builtin_fmaf(b2, f2, f30);
          f7 = f3 >= 0.0f ? f7 : lo;
          f3 = hi - f7;
          f7 = f3 >= 0.0f ? f7 : hi;
          const float y2 = f7;
          f3 = f7;
          f7 = -__builtin_fmaf(a1, f7, -f5);
          f7 = -__builtin_fmaf(a2, f1, -f7);
          f5 = f7 - lo;
          f7 = f5 >= 0.0f ? f7 : lo;
          f5 = hi - f7;
          f7 = f5 >= 0.0f ? f7 : hi;
          const uint32_t w[4] = {__builtin_bswap32(U32(y0)), __builtin_bswap32(U32(y1)), __builtin_bswap32(U32(y2)),
                                 __builtin_bswap32(U32(f7))};
          std::memcpy(q, w, 16);
        }
        CardV(base, p, 1024);
        p += 1024u;
        StF(base, st - 24u, f6);
        StF(base, st, f7);
        StF(base, st + 24u, f4);
        StF(base, st + 48u, f3);
        CardV(base, st - 24u, 4);
        CardV(base, st, 4);
        CardV(base, st + 24u, 4);
        CardV(base, st + 48u, 4);
        r8 = ch + 1u;
        d1 = f1, d2 = f2, d3 = f3, d4 = f4, d5 = f5, d6 = f6, d7 = f7;
        d8 = a2, d9 = a1, d10 = b1, d11 = b2, d12 = b0, d13 = hi;
      }
      r9 = count;  // the count read again after the last channel
      r10 = p;
    }
  }
  ctx.f1.f64 = d1;
  ctx.f2.f64 = d2;
  ctx.f3.f64 = d3;
  ctx.f4.f64 = d4;
  ctx.f5.f64 = d5;
  ctx.f6.f64 = d6;
  ctx.f7.f64 = d7;
  ctx.f8.f64 = d8;
  ctx.f9.f64 = d9;
  ctx.f10.f64 = d10;
  ctx.f11.f64 = d11;
  ctx.f12.f64 = d12;
  ctx.f13.f64 = d13;
  ctx.r8.u64 = r8;
  ctx.r9.u64 = r9;
  ctx.r10.u64 = r10;
  ctx.r3.s64 = 1;
  return true;
}

}  // namespace n_8280B878

// ---------------------------------------------------------------------------------------------------------------------
// sub_827E35D0 - clears r4 kilobytes from r3 (a voice's or bus's channel blocks before it is mixed into): for block i,
// eight dcbz128 (each clears the 128-byte line holding its address: [(r3 & ~127) + 1024 i, + 1024)), the block's address
// kept in the stack word r1 - 16 and the block number in r1 - 12 (0 stored first), each read back after every clear.
// The same routine as sub_8280F230's loop (its native above, n_8280F230), called directly with the buffer and count.
// Console (e50 race, XT@827FF688): 61 samples inside the node copy n_827E5CD0 (2.1 % of the thread; its hottest
// member), on the reload of the stack word right after each pair of DC ZVA (the stack word, the card test and the clear
// alternate; the clear itself stays). Here: one clear of the whole range and one card pass,
// the two stack words as the loop leaves them. Registers as the copy leaves them: r10 = 896 (after any block).
// Declines: over 4096 blocks, ranges that wrap or cross the physical view, a cleared range over the stack words (the
// original would read the cleared values back).
namespace n_827E35D0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  using namespace pgr4a;
  if (!katamari::KOn(kP4ZeroKBlocks)) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32, count = ctx.r4.u32, sp = ctx.r1.u32;
  if (count > 4096u || !detail::Straight(sp - 16u, 8)) [[unlikely]] return false;
  const uint32_t z0 = dst & ~127u, zlen = count * 1024u;
  if (count && (!detail::Straight(z0, zlen) || pgr4::Overlap(z0, zlen, sp - 16u, 8))) [[unlikely]] return false;
  s.Hand(kP4ZeroKBlocks, zlen);
  if (!s.Note(sp - 12u, 4)) [[unlikely]] return true;
  pgr4::PutW(base, sp - 12u, count);  // 0 first, then each block's next number: the count stays
  if (count == 0) return true;
  if (!s.Note(sp - 16u, 4) || !s.Note(z0, zlen)) [[unlikely]] return true;
  pgr4::PutW(base, sp - 16u, dst + (count - 1u) * 1024u);
  std::memset(::banjo::hot::Raw(base, z0), 0, zlen);
  CardV(base, z0, zlen);
  ctx.r10.s64 = 896;
  return true;
}

}  // namespace n_827E35D0

// ---------------------------------------------------------------------------------------------------------------------
// sub_827E3D10 - a gain ramp over one 1 KB channel block: r3 = destination, r4 = source (256 floats; the same block or
// another), f1 = the gain at sample 0, f2 = the gain at sample 256: d[i] = s[i] * (f1 + i * (f2 - f1) / 256) in single
// precision (fsubs, fmuls by 1/256 from 0x821AA730, fcfid / frsp of the index, fmadds, fmuls). When r3 != r4 first the
// eight dcbz (32 zero bytes at (r3 + 128 k) & ~31). Unrolled by eight: each pass stores its eight indices to the stack
// doublewords r1 - 112 .. r1 - 56 (std) and converts them from there (lfd, fcfid). Blur's sub_822E48F8 (blur-nx's
// native n_822E48F8) is the same ramp in another build of Bizarre Creations' mixer, unrolled by four.
// Console (e50 race, XT@827FF688): 18 samples inlined in the voice node's copy n_827E5CD0; the eight index stores
// a pass (a byte reverse and a store each) and the reloads are what the copy keeps of the stack round trip after the
// codegen's store forwarding. Here: each index converted in a register, the doublewords stored once with the last
// pass's values. The arithmetic is the copy's (REX_FSUBS_L, REX_FMULS, REX_FMADDS in the order it uses them).
// Writes: the copy's frame saves (zero) at r1 - 40 .. - 8, the zones (r3 != r4), d[0..256) and its cards, the eight
// index doublewords. Flush mode off, as the copy leaves it. Registers as the copy leaves them: f2-f13, r3-r10.
// Declines: ranges that wrap or cross the physical view, a source that is not the destination and overlaps it or its
// zones, the stack words overlapping either block or the zones.
namespace n_827E3D10 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  using namespace pgr4a;
  if (!katamari::KOn(kP4Ramp)) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32, src = ctx.r4.u32, sp = ctx.r1.u32;
  const bool zero = dst != src;
  const uint32_t zlo = dst & ~31u, zlen = (dst - zlo) + 1024u;  // the zones lie inside [zlo, zlo + zlen)
  if (!detail::Straight(zlo, zlen) || !detail::Straight(src, 1024) || !detail::Straight(sp - 112u, 112)) [[unlikely]]
    return false;
  if (zero && pgr4::Overlap(src, 1024, zlo, zlen)) [[unlikely]] return false;
  if (pgr4::Overlap(sp - 112u, 112, zlo, zlen) || pgr4::Overlap(sp - 112u, 112, src, 1024)) [[unlikely]] return false;
  s.Hand(kP4Ramp, 1024);
  if (!s.Note(sp - 112u, 112)) [[unlikely]] return true;
  if (zero) {
    for (uint32_t k = 0; k < 8; ++k)
      if (!s.Note((dst + 128u * k) & ~31u, 32)) [[unlikely]] return true;
  }
  if (!s.Note(dst, 1024)) [[unlikely]] return true;
  // The frame saves (r30, r31, f29-f31: locals of the copy, zero).
  PutD(base, sp - 16u, 0);
  PutD(base, sp - 8u, 0);
  PutD(base, sp - 40u, 0);
  PutD(base, sp - 32u, 0);
  PutD(base, sp - 24u, 0);
  if (zero) {
    for (uint32_t k = 0; k < 8; ++k) {
      const uint32_t z = (dst + 128u * k) & ~31u;
      std::memset(::banjo::hot::Raw(base, z), 0, 32);
      CardV(base, z, 32);
    }
  }
  ctx.fpscr.disableFlushMode();
  const double f1 = ctx.f1.f64;
  PPCRegister temp{};
  temp.u32 = REX_RO_U32(0x821AA730, 0x3B800000);
  const double f13a = REX_FSUBS_L(ctx.f2.f64, f1);
  const double f0 = REX_FMULS(f13a, double(temp.f32));
  const uint8_t* const p = ::banjo::hot::Raw(base, src);
  uint8_t* const q = ::banjo::hot::Raw(base, dst);
  double f2 = 0, f3 = 0, f4 = 0, f5 = 0, f6 = 0, f7 = 0, f8 = 0, f9 = 0, f10 = 0, f11 = 0, f12 = 0, f13 = 0;
  for (uint32_t i = 0; i < 256; i += 8) {
    const uint8_t* a = p + 4u * i;
    uint8_t* d = q + 4u * i;
    f13 = double(F32(katamari::LoadW(a)));
    f12 = double(F32(katamari::LoadW(a + 4)));
    f11 = double(F32(katamari::LoadW(a + 8)));
    f10 = double(F32(katamari::LoadW(a + 12)));
    f9 = double(F32(katamari::LoadW(a + 16)));
    f8 = double(F32(katamari::LoadW(a + 20)));
    f7 = double(F32(katamari::LoadW(a + 24)));
    f6 = REX_FMADDS(double(float(double(int64_t(i)))), f0, f1);
    f5 = REX_FMADDS(double(float(double(int64_t(i + 1)))), f0, f1);
    f4 = REX_FMADDS(double(float(double(int64_t(i + 2)))), f0, f1);
    f3 = REX_FMADDS(double(float(double(int64_t(i + 3)))), f0, f1);
    f2 = REX_FMADDS(double(float(double(int64_t(i + 4)))), f0, f1);
    const double f31 = REX_FMADDS(double(float(double(int64_t(i + 5)))), f0, f1);
    const double f30 = REX_FMADDS(double(float(double(int64_t(i + 6)))), f0, f1);
    StF(base, dst + 4u * i, float(REX_FMULS(f6, f13)));
    StF(base, dst + 4u * i + 4u, float(REX_FMULS(f5, f12)));
    StF(base, dst + 4u * i + 8u, float(REX_FMULS(f4, f11)));
    f12 = double(F32(katamari::LoadW(a + 28)));  // read after the first three stores, as the original
    StF(base, dst + 4u * i + 12u, float(REX_FMULS(f3, f10)));
    StF(base, dst + 4u * i + 16u, float(REX_FMULS(f2, f9)));
    StF(base, dst + 4u * i + 20u, float(REX_FMULS(f31, f8)));
    StF(base, dst + 4u * i + 24u, float(REX_FMULS(f30, f7)));
    const double f29 = REX_FMADDS(double(float(double(int64_t(i + 7)))), f0, f1);
    f13 = REX_FMULS(f29, f12);
    StF(base, dst + 4u * i + 28u, float(f13));
    (void)d;
  }
  CardV(base, dst, 1024);
  for (uint32_t k = 0; k < 8; ++k) PutD(base, sp - 112u + 8u * k, 248u + k);  // the last pass's indices
  ctx.f2.f64 = f2;
  ctx.f3.f64 = f3;
  ctx.f4.f64 = f4;
  ctx.f5.f64 = f5;
  ctx.f6.f64 = f6;
  ctx.f7.f64 = f7;
  ctx.f8.f64 = f8;
  ctx.f9.f64 = f9;
  ctx.f10.f64 = f10;
  ctx.f11.f64 = f11;
  ctx.f12.f64 = f12;
  ctx.f13.f64 = f13;
  ctx.r8.u64 = ctx.r4.u64 - ctx.r3.u64;
  ctx.r9.s64 = ctx.r4.s64 + 12 + 1024;
  ctx.r10.s64 = ctx.r3.s64 + 4 + 1024;
  ctx.r3.u64 = 253;
  ctx.r4.u64 = 252;
  ctx.r5.u64 = 251;
  ctx.r6.u64 = 255;
  ctx.r7.u64 = 256;
  return true;
}

}  // namespace n_827E3D10

// ---------------------------------------------------------------------------------------------------------------------
// sub_8280DBD8 - an XAudio submix effect of the game's (called on XT@8291DA20, the XAudio render thread): r3 = the
// effect (+12 the mode, +16 / +20 gains, +32 the slot of two 64-entry rings of mean squares at +36 and +292, +548 /
// +552 the two levels, +556 the last width), r4 = XAudio's frame buffer (its six 1 KB channels: the word +28 of the
// object 8 bytes in front of it, through sub_82915428, a 9-instruction leaf that copies three words to the stack).
// Mode 2: the front channels scaled by +16, side differences into channels 4 and 5, the four channels' sums of squares
// into the two ring slots (fmadds x * x + slot), the rings summed, two square roots, a width from them and a ramp
// over channels 4 and 5 (indices converted through the stack). Mode 1: channels 0 and 1 scaled by +20 into 4 and 5.
// Console (e50 race, XT@8291DA20): 113 of the thread's 1694 samples (6.7 %, the thread's largest after the reverb
// sub_8290FFA8), 80 of them in the four mean-square loops: each sample reads the slot index +32 again, then the slot
// it stored one sample before (a store forwarded through guest memory, byte reversed both ways) - a loop-carried chain
// through memory - and the gain loops read the gain +16 again for every sample. Here: the copy's own statements with
// +16, +20 and +32 read once (nothing the function stores reaches them: checked below) and each accumulator taken
// from the register that was just stored instead of read back (the store stays). pgr3-nx's level meter sub_8239AA98 was
// the same cost (its native: "the same fmadds chain in a register, bit-exact"). The body below is the copy's text put
// through those four changes by a script (docs/pgr4-notes.md, "The audio threads' hand natives"), nothing else.
// Writes what the copy writes, in its order (the back chain at r1 - 192, the three stack words of sub_82915428, the
// channels, the ring slots, +548 / +552 / +556, the stack doublewords of the ramp loop), with its cards.
// Registers as the copy leaves them: f3, f4 (mode 2), r1, r3 = 0, r4.
// Declines: ranges that wrap or cross the physical view; the six channels overlapping the effect or the stack frame;
// sub_82915428's three words overlapping the frame; the effect overlapping the frame; a ring slot outside its ring
// (mode 2 with +32 over 63: the copy would store into other words of the effect).
namespace n_8280DBD8 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  using namespace pgr4a;
  if (!katamari::KOn(kP4Upmix)) [[unlikely]] return false;
  {
    const uint32_t obj = ctx.r3.u32, arg = ctx.r4.u32, sp = ctx.r1.u32;
    if (!detail::Straight(sp - 192u, 192) || !detail::Straight(obj, 560) || pgr4::Overlap(obj, 560, sp - 192u, 192))
        [[unlikely]]
      return false;
    const uint32_t hdr = arg != 0 ? arg - 8u : 0u;
    if (!detail::Straight(hdr + 20u, 12) || pgr4::Overlap(hdr + 20u, 12, sp - 192u, 192)) [[unlikely]] return false;
    const uint32_t buf = pgr4::GetW(base, hdr + 28u);
    if (!detail::Straight(buf, 6144) || pgr4::Overlap(buf, 6144, obj, 560) || pgr4::Overlap(buf, 6144, sp - 192u, 192))
        [[unlikely]]
      return false;
    if (pgr4::GetW(base, obj + 12) == 2u && pgr4::GetW(base, obj + 32) > 63u) [[unlikely]] return false;
    // A NaN gain: which of two NaN operands a product keeps depends on the order the compiler gives them; the native
    // reads the gains once, so it leaves those calls to the copy.
    if (pgr4a::NaN(pgr4::GetW(base, obj + 16)) || pgr4a::NaN(pgr4::GetW(base, obj + 20))) [[unlikely]] return false;
    s.Hand(kP4Upmix, 0);
  }
  const float g16 = LdF(base, ctx.r3.u32 + 16), g20 = LdF(base, ctx.r3.u32 + 20);
  const uint32_t idx32 = pgr4::GetW(base, ctx.r3.u32 + 32);
  uint32_t acc = 0;
  bool acc_ok = false;
	PPCRegister l_f3 = ctx.f3;
	PPCRegister l_f4 = ctx.f4;
	PPCRegister l_f5 = ctx.f5;
	PPCRegister l_f6 = ctx.f6;
	PPCRegister l_f7 = ctx.f7;
	PPCRegister l_f8 = ctx.f8;
	PPCRegister l_f9 = ctx.f9;
	PPCRegister l_f10 = ctx.f10;
	PPCRegister l_f11 = ctx.f11;
	PPCRegister l_f12 = ctx.f12;
	PPCRegister l_f13 = ctx.f13;
	PPCRegister l_r1 = ctx.r1;
	PPCRegister l_r3 = ctx.r3;
	PPCRegister l_r4 = ctx.r4;
	PPCRegister l_r5 = ctx.r5;
	PPCRegister l_r6 = ctx.r6;
	PPCRegister l_r7 = ctx.r7;
	PPCRegister l_r8 = ctx.r8;
	PPCRegister l_r9 = ctx.r9;
	PPCRegister l_r10 = ctx.r10;
	REX_LOOP_LOCAL(PPCRegister, ll_f3, l_f3);
	REX_LOOP_LOCAL(PPCRegister, ll_f4, l_f4);
	REX_LOOP_LOCAL(PPCRegister, ll_f5, l_f5);
	REX_LOOP_LOCAL(PPCRegister, ll_f6, l_f6);
	REX_LOOP_LOCAL(PPCRegister, ll_f7, l_f7);
	REX_LOOP_LOCAL(PPCRegister, ll_f9, l_f9);
	REX_LOOP_LOCAL(PPCRegister, ll_f10, l_f10);
	REX_LOOP_LOCAL(PPCRegister, ll_f11, l_f11);
	REX_LOOP_LOCAL(PPCRegister, ll_f12, l_f12);
	REX_LOOP_LOCAL(PPCRegister, ll_f13, l_f13);
	REX_LOOP_LOCAL(PPCRegister, ll_r1, l_r1);
	REX_LOOP_LOCAL(PPCRegister, ll_r3, l_r3);
	REX_LOOP_LOCAL(PPCRegister, ll_r4, l_r4);
	REX_LOOP_LOCAL(PPCRegister, ll_r5, l_r5);
	REX_LOOP_LOCAL(PPCRegister, ll_r6, l_r6);
	REX_LOOP_LOCAL(PPCRegister, ll_r7, l_r7);
	REX_LOOP_LOCAL(PPCRegister, ll_r8, l_r8);
	REX_LOOP_LOCAL(PPCRegister, ll_r9, l_r9);
	REX_LOOP_LOCAL(PPCRegister, ll_r10, l_r10);
	PPCXERRegister xer{};
	PPCCRRegister cr6{};
	PPCRegister r11{};
	PPCRegister r12{};
	PPCRegister r26{};
	PPCRegister r27{};
	PPCRegister r28{};
	PPCRegister r29{};
	PPCRegister r30{};
	PPCRegister r31{};
	PPCRegister f0{};
	PPCRegister temp{};
	PPCRegister fb11{};
	uint32_t ea{};
	r12.u64 = ctx.lr;
	ea = -192 + l_r1.u32;
	REX_CHAIN_STORE(BANJO_HOT_STORE_U32(ea, l_r1.u32));
	if (s.Stopped()) return true;
	l_r1.u32 = ea;
	r31.u64 = l_r3.u64;
	l_r3.u64 = l_r4.u64;
	l_r4.s64 = l_r1.s64 + 112;
	{  // native: sub_82915428 (its member copy's statements)
		PPCRegister r11b{};
		r11b.s64 = l_r3.u32 != 0 ? l_r3.s64 + -8 : 0;
		l_r10.s64 = r11b.s64 + 20;
		l_r3.s64 = 0;
		l_r9.u64 = REX_LOAD_D_U32(l_r10.u32, 0);
		BANJO_HOT_STORE_D_U32(l_r4.u32, 0, l_r9.u32);
		if (s.Stopped()) return true;
		l_r10.u64 = REX_LOAD_D_U32(l_r10.u32, 4);
		BANJO_HOT_STORE_D_U32(l_r4.u32, 4, l_r10.u32);
		if (s.Stopped()) return true;
		r11b.u64 = REX_LOAD_D_U32(r11b.u32, 28);
		BANJO_HOT_STORE_D_U32(l_r4.u32, 8, r11b.u32);
		if (s.Stopped()) return true;
		REX_CARD((u32)(l_r4.u32) + (u32)(0));
		REX_CARD((u32)(l_r4.u32) + (u32)(8));
	}
	l_r6.u64 = REX_LOAD_D_U32(l_r1.u32, 120);
	l_r9.s64 = 64;
	r11.s64 = l_r6.s64 + 8;
	l_r8.s64 = l_r6.s64 + 1024;
	r27.s64 = l_r6.s64 + 4096;
	r26.s64 = l_r6.s64 + 5120;
	l_r10.u64 = r11.u64;
	ctx.fpscr.disableFlushMode(); // flush_hoist.py
loc_8280DC10:
	REX_FLUSH_HOIST_KNOWN_OFF();
	f0.f64 = double(g16);
	l_r9.s64 = l_r9.s64 + -1;
	l_f13.f64 = double(REX_LOAD_D_F32(l_r10.u32, -8));
	f0.f64 = REX_FMULS(l_f13.f64, f0.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(l_r10.u32, -8, temp.u32);
	if (s.Stopped()) return true;
	f0.f64 = double(g16);
	cr6.compare<uint32_t>(l_r9.u32, 0, xer);
	l_f13.f64 = double(REX_LOAD_D_F32(l_r10.u32, -4));
	f0.f64 = REX_FMULS(l_f13.f64, f0.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(l_r10.u32, -4, temp.u32);
	if (s.Stopped()) return true;
	l_f13.f64 = double(g16);
	f0.f64 = double(REX_LOAD_D_F32(l_r10.u32, 0));
	f0.f64 = REX_FMULS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(l_r10.u32, 0, temp.u32);
	if (s.Stopped()) return true;
	f0.f64 = double(REX_LOAD_D_F32(l_r10.u32, 4));
	l_f13.f64 = double(g16);
	f0.f64 = REX_FMULS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(l_r10.u32, 4, temp.u32);
	if (s.Stopped()) return true;
	REX_CARD((u32)(l_r10.u32) + (u32)(-8));
	REX_CARD((u32)(l_r10.u32) + (u32)(4));
	l_r10.s64 = l_r10.s64 + 16;
	if (!cr6.eq) goto loc_8280DC10;
	r28.s64 = l_r8.s64 + 8;
	l_r9.s64 = 64;
	l_r10.u64 = r28.u64;
loc_8280DC6C:
	REX_FLUSH_KNOWN_OFF();
	f0.f64 = double(g16);
	l_r9.s64 = l_r9.s64 + -1;
	l_f13.f64 = double(REX_LOAD_D_F32(l_r10.u32, -8));
	f0.f64 = REX_FMULS(l_f13.f64, f0.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(l_r10.u32, -8, temp.u32);
	if (s.Stopped()) return true;
	f0.f64 = double(g16);
	cr6.compare<uint32_t>(l_r9.u32, 0, xer);
	l_f13.f64 = double(REX_LOAD_D_F32(l_r10.u32, -4));
	f0.f64 = REX_FMULS(l_f13.f64, f0.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(l_r10.u32, -4, temp.u32);
	if (s.Stopped()) return true;
	l_f13.f64 = double(g16);
	f0.f64 = double(REX_LOAD_D_F32(l_r10.u32, 0));
	f0.f64 = REX_FMULS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(l_r10.u32, 0, temp.u32);
	if (s.Stopped()) return true;
	f0.f64 = double(REX_LOAD_D_F32(l_r10.u32, 4));
	l_f13.f64 = double(g16);
	f0.f64 = REX_FMULS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(l_r10.u32, 4, temp.u32);
	if (s.Stopped()) return true;
	REX_CARD((u32)(l_r10.u32) + (u32)(-8));
	REX_CARD((u32)(l_r10.u32) + (u32)(4));
	l_r10.s64 = l_r10.s64 + 16;
	if (!cr6.eq) goto loc_8280DC6C;
	l_r10.u64 = REX_LOAD_D_U32(r31.u32, 12);
	cr6.compare<uint32_t>(l_r10.u32, 2, xer);
	if (!cr6.eq) goto loc_8280E2F0;
	r29.s64 = r27.s64 + 8;
	l_r7.u64 = l_r6.u64;
	l_r10.s64 = l_r8.s64 + 4;
	l_r4.u64 = l_r6.u64 - l_r8.u64;
	l_r3.u64 = r27.u64 - l_r8.u64;
	r30.u64 = l_r6.u64 - r27.u64;
	l_r5.s64 = 64;
	l_r9.u64 = r29.u64;
loc_8280DCE8:
	REX_FLUSH_KNOWN_OFF();
	l_f13.f64 = double(REX_LOAD_D_F32(l_r10.u32, -4));
	l_r5.s64 = l_r5.s64 + -1;
	f0.f64 = double(REX_LOAD_D_F32(l_r7.u32, 0));
	f0.f64 = REX_FSUBS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(l_r9.u32, -8, temp.u32);
	if (s.Stopped()) return true;
	l_f13.f64 = double(REX_LOAD_D_F32(l_r10.u32, 0));
	cr6.compare<uint32_t>(l_r5.u32, 0, xer);
	f0.f64 = double(REX_LOAD_F32(l_r4.u32 + l_r10.u32));
	f0.f64 = REX_FSUBS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(l_r3.u32 + l_r10.u32, temp.u32);
	if (s.Stopped()) return true;
	l_f13.f64 = double(REX_LOAD_D_F32(l_r10.u32, 4));
	f0.f64 = double(REX_LOAD_F32(r30.u32 + l_r9.u32));
	f0.f64 = REX_FSUBS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(l_r9.u32, 0, temp.u32);
	if (s.Stopped()) return true;
	f0.f64 = double(REX_LOAD_D_F32(l_r7.u32, 12));
	l_r7.s64 = l_r7.s64 + 16;
	l_f13.f64 = double(REX_LOAD_D_F32(l_r10.u32, 8));
	l_r10.s64 = l_r10.s64 + 16;
	f0.f64 = REX_FSUBS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(l_r9.u32, 4, temp.u32);
	if (s.Stopped()) return true;
	REX_CARD((u32)(l_r9.u32) + (u32)(-8));
	REX_CARD((u32)(l_r9.u32) + (u32)(4));
	l_r9.s64 = l_r9.s64 + 16;
	if (!cr6.eq) goto loc_8280DCE8;
	l_r3.s64 = r26.s64 + 8;
	l_r10.s64 = l_r6.s64 + 4;
	l_r5.u64 = l_r8.u64 - l_r6.u64;
	l_r6.u64 = r26.u64 - l_r6.u64;
	l_r4.u64 = l_r8.u64 - r26.u64;
	l_r7.s64 = 64;
	l_r9.u64 = l_r3.u64;
loc_8280DD5C:
	REX_FLUSH_KNOWN_OFF();
	l_f13.f64 = double(REX_LOAD_D_F32(l_r10.u32, -4));
	l_r7.s64 = l_r7.s64 + -1;
	f0.f64 = double(REX_LOAD_D_F32(l_r8.u32, 0));
	f0.f64 = REX_FSUBS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(l_r9.u32, -8, temp.u32);
	if (s.Stopped()) return true;
	l_f13.f64 = double(REX_LOAD_D_F32(l_r10.u32, 0));
	cr6.compare<uint32_t>(l_r7.u32, 0, xer);
	f0.f64 = double(REX_LOAD_F32(l_r5.u32 + l_r10.u32));
	f0.f64 = REX_FSUBS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(l_r6.u32 + l_r10.u32, temp.u32);
	if (s.Stopped()) return true;
	l_f13.f64 = double(REX_LOAD_D_F32(l_r10.u32, 4));
	f0.f64 = double(REX_LOAD_F32(l_r9.u32 + l_r4.u32));
	f0.f64 = REX_FSUBS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(l_r9.u32, 0, temp.u32);
	if (s.Stopped()) return true;
	f0.f64 = double(REX_LOAD_D_F32(l_r8.u32, 12));
	l_r8.s64 = l_r8.s64 + 16;
	l_f13.f64 = double(REX_LOAD_D_F32(l_r10.u32, 8));
	l_r10.s64 = l_r10.s64 + 16;
	f0.f64 = REX_FSUBS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(l_r9.u32, 4, temp.u32);
	if (s.Stopped()) return true;
	REX_CARD((u32)(l_r9.u32) + (u32)(-8));
	REX_CARD((u32)(l_r9.u32) + (u32)(4));
	l_r9.s64 = l_r9.s64 + 16;
	if (!cr6.eq) goto loc_8280DD5C;
	l_r9.s64 = -2111438848;
	l_r10.u64 = idx32;
	l_r10.s64 = l_r10.s64 + 9;
	fb11.u32 = REX_RO_CFG_U32(0x82258A0C, 0x0u, REX_LOAD_D_U32(l_r9.u32, -30196));
	l_f11.f64 = rex::ppc::SingleToDoublePure(fb11.u32);
	l_r9.u64 = ((uint32_t)(l_r10.u32 << 2));
	l_r10.s64 = 64;
	temp.u32 = rex::ppc::QuietSingleBits(fb11.u32);
	BANJO_HOT_STORE_U32_C(l_r9.u32 + r31.u32, temp.u32);
	if (s.Stopped()) return true;
	l_r9.u64 = idx32;
	l_r9.s64 = l_r9.s64 + 73;
	l_r9.u64 = ((uint32_t)(l_r9.u32 << 2));
	temp.u32 = rex::ppc::QuietSingleBits(fb11.u32);
	BANJO_HOT_STORE_U32_C(l_r9.u32 + r31.u32, temp.u32);
	if (s.Stopped()) return true;
	REX_LOOP_IN(ll_f13, l_f13);
	REX_LOOP_IN(ll_r9, l_r9);
	REX_LOOP_IN(ll_r10, l_r10);
loc_8280DDE0:
	acc_ok = false;  // native: the accumulator is read from memory once a pass (then forwarded)
	REX_LOOP_BARRIER_W();
	ll_r9.u64 = idx32;
	REX_FLUSH_KNOWN_OFF();
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, -8));
	ll_r10.s64 = ll_r10.s64 + -1;
	ll_r9.s64 = ll_r9.s64 + 9;
	cr6.compare<uint32_t>(ll_r10.u32, 0, xer);
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	if (acc_ok) { temp.u32 = acc; ll_f13.f64 = double(temp.f32); } else ll_f13.f64 = double(REX_LOAD_F32(ll_r9.u32 + r31.u32));
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	ll_r9.u64 = idx32;
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, -4));
	ll_r9.s64 = ll_r9.s64 + 9;
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	temp.u32 = acc;  // native: the value stored just before at this address
	ll_f13.f64 = double(temp.f32);
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	ll_r9.u64 = idx32;
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, 0));
	ll_r9.s64 = ll_r9.s64 + 9;
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	temp.u32 = acc;  // native: the value stored just before at this address
	ll_f13.f64 = double(temp.f32);
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	ll_r9.u64 = idx32;
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, 4));
	r11.s64 = r11.s64 + 16;
	ll_r9.s64 = ll_r9.s64 + 9;
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	temp.u32 = acc;  // native: the value stored just before at this address
	ll_f13.f64 = double(temp.f32);
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	if (!cr6.eq) goto loc_8280DDE0;
	REX_LOOP_OUT(ll_f13, l_f13);
	REX_LOOP_OUT(ll_r9, l_r9);
	REX_LOOP_OUT(ll_r10, l_r10);
	r11.u64 = r28.u64;
	l_r10.s64 = 64;
	REX_LOOP_IN(ll_f13, l_f13);
	REX_LOOP_IN(ll_r9, l_r9);
	REX_LOOP_IN(ll_r10, l_r10);
loc_8280DE68:
	acc_ok = false;  // native: the accumulator is read from memory once a pass (then forwarded)
	REX_LOOP_BARRIER_W();
	ll_r9.u64 = idx32;
	REX_FLUSH_KNOWN_OFF();
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, -8));
	ll_r10.s64 = ll_r10.s64 + -1;
	ll_r9.s64 = ll_r9.s64 + 9;
	cr6.compare<uint32_t>(ll_r10.u32, 0, xer);
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	if (acc_ok) { temp.u32 = acc; ll_f13.f64 = double(temp.f32); } else ll_f13.f64 = double(REX_LOAD_F32(ll_r9.u32 + r31.u32));
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	ll_r9.u64 = idx32;
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, -4));
	ll_r9.s64 = ll_r9.s64 + 9;
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	temp.u32 = acc;  // native: the value stored just before at this address
	ll_f13.f64 = double(temp.f32);
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	ll_r9.u64 = idx32;
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, 0));
	ll_r9.s64 = ll_r9.s64 + 9;
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	temp.u32 = acc;  // native: the value stored just before at this address
	ll_f13.f64 = double(temp.f32);
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	ll_r9.u64 = idx32;
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, 4));
	r11.s64 = r11.s64 + 16;
	ll_r9.s64 = ll_r9.s64 + 9;
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	temp.u32 = acc;  // native: the value stored just before at this address
	ll_f13.f64 = double(temp.f32);
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	if (!cr6.eq) goto loc_8280DE68;
	REX_LOOP_OUT(ll_f13, l_f13);
	REX_LOOP_OUT(ll_r9, l_r9);
	REX_LOOP_OUT(ll_r10, l_r10);
	r11.u64 = r29.u64;
	l_r10.s64 = 64;
	REX_LOOP_IN(ll_f13, l_f13);
	REX_LOOP_IN(ll_r9, l_r9);
	REX_LOOP_IN(ll_r10, l_r10);
loc_8280DEF0:
	acc_ok = false;  // native: the accumulator is read from memory once a pass (then forwarded)
	REX_LOOP_BARRIER_W();
	ll_r9.u64 = idx32;
	REX_FLUSH_KNOWN_OFF();
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, -8));
	ll_r10.s64 = ll_r10.s64 + -1;
	ll_r9.s64 = ll_r9.s64 + 73;
	cr6.compare<uint32_t>(ll_r10.u32, 0, xer);
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	if (acc_ok) { temp.u32 = acc; ll_f13.f64 = double(temp.f32); } else ll_f13.f64 = double(REX_LOAD_F32(ll_r9.u32 + r31.u32));
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	ll_r9.u64 = idx32;
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, -4));
	ll_r9.s64 = ll_r9.s64 + 73;
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	temp.u32 = acc;  // native: the value stored just before at this address
	ll_f13.f64 = double(temp.f32);
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	ll_r9.u64 = idx32;
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, 0));
	ll_r9.s64 = ll_r9.s64 + 73;
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	temp.u32 = acc;  // native: the value stored just before at this address
	ll_f13.f64 = double(temp.f32);
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	ll_r9.u64 = idx32;
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, 4));
	r11.s64 = r11.s64 + 16;
	ll_r9.s64 = ll_r9.s64 + 73;
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	temp.u32 = acc;  // native: the value stored just before at this address
	ll_f13.f64 = double(temp.f32);
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	if (!cr6.eq) goto loc_8280DEF0;
	REX_LOOP_OUT(ll_f13, l_f13);
	REX_LOOP_OUT(ll_r9, l_r9);
	REX_LOOP_OUT(ll_r10, l_r10);
	r11.u64 = l_r3.u64;
	l_r10.s64 = 64;
	REX_LOOP_IN(ll_f13, l_f13);
	REX_LOOP_IN(ll_r9, l_r9);
	REX_LOOP_IN(ll_r10, l_r10);
loc_8280DF78:
	acc_ok = false;  // native: the accumulator is read from memory once a pass (then forwarded)
	REX_LOOP_BARRIER_W();
	ll_r9.u64 = idx32;
	REX_FLUSH_KNOWN_OFF();
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, -8));
	ll_r10.s64 = ll_r10.s64 + -1;
	ll_r9.s64 = ll_r9.s64 + 73;
	cr6.compare<uint32_t>(ll_r10.u32, 0, xer);
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	if (acc_ok) { temp.u32 = acc; ll_f13.f64 = double(temp.f32); } else ll_f13.f64 = double(REX_LOAD_F32(ll_r9.u32 + r31.u32));
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	ll_r9.u64 = idx32;
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, -4));
	ll_r9.s64 = ll_r9.s64 + 73;
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	temp.u32 = acc;  // native: the value stored just before at this address
	ll_f13.f64 = double(temp.f32);
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	ll_r9.u64 = idx32;
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, 0));
	ll_r9.s64 = ll_r9.s64 + 73;
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	temp.u32 = acc;  // native: the value stored just before at this address
	ll_f13.f64 = double(temp.f32);
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	ll_r9.u64 = idx32;
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, 4));
	r11.s64 = r11.s64 + 16;
	ll_r9.s64 = ll_r9.s64 + 73;
	ll_r9.u64 = ((uint32_t)(ll_r9.u32 << 2));
	temp.u32 = acc;  // native: the value stored just before at this address
	ll_f13.f64 = double(temp.f32);
	f0.f64 = REX_FMADDS_KNOWN(f0.f64, f0.f64, ll_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_U32_C(ll_r9.u32 + r31.u32, temp.u32);
	acc = temp.u32; acc_ok = true;
	if (s.Stopped()) return true;
	if (!cr6.eq) goto loc_8280DF78;
	REX_LOOP_OUT(ll_f13, l_f13);
	REX_LOOP_OUT(ll_r9, l_r9);
	REX_LOOP_OUT(ll_r10, l_r10);
	r11.u64 = idx32;
	l_r8.s64 = 0;
	r11.s64 = r11.s64 + 1;
	cr6.compare<uint32_t>(r11.u32, 64, xer);
	BANJO_HOT_STORE_D_U32_C(r31.u32, 32, r11.u32);
	if (s.Stopped()) return true;
	if (!cr6.eq) goto loc_8280E014;
	BANJO_HOT_STORE_D_U32_C(r31.u32, 32, l_r8.u32);
	if (s.Stopped()) return true;
loc_8280E014:
	l_f12.f64 = l_f11.f64;
	r11.s64 = r31.s64 + 40;
	l_f13.f64 = l_f11.f64;
	l_r10.s64 = 8;
loc_8280E024:
	REX_FLUSH_KNOWN_OFF();
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, -4));
	l_r10.s64 = l_r10.s64 + -1;
	f0.f64 = REX_FADDS(f0.f64, l_f12.f64);
	l_f12.f64 = double(REX_LOAD_D_F32(r11.u32, 0));
	l_f10.f64 = double(REX_LOAD_D_F32(r11.u32, 4));
	cr6.compare<uint32_t>(l_r10.u32, 0, xer);
	l_f9.f64 = double(REX_LOAD_D_F32(r11.u32, 8));
	l_f8.f64 = double(REX_LOAD_D_F32(r11.u32, 12));
	l_f7.f64 = double(REX_LOAD_D_F32(r11.u32, 16));
	l_f6.f64 = double(REX_LOAD_D_F32(r11.u32, 20));
	l_f5.f64 = double(REX_LOAD_D_F32(r11.u32, 24));
	r11.s64 = r11.s64 + 32;
	f0.f64 = REX_FADDS(f0.f64, l_f12.f64);
	f0.f64 = REX_FADDS(f0.f64, l_f10.f64);
	f0.f64 = REX_FADDS(f0.f64, l_f9.f64);
	f0.f64 = REX_FADDS(f0.f64, l_f8.f64);
	f0.f64 = REX_FADDS(f0.f64, l_f7.f64);
	f0.f64 = REX_FADDS(f0.f64, l_f6.f64);
	l_f12.f64 = REX_FADDS(f0.f64, l_f5.f64);
	if (!cr6.eq) goto loc_8280E024;
	r11.s64 = r31.s64 + 296;
	l_r10.s64 = 8;
loc_8280E07C:
	REX_FLUSH_KNOWN_OFF();
	f0.f64 = double(REX_LOAD_D_F32(r11.u32, -4));
	l_r10.s64 = l_r10.s64 + -1;
	f0.f64 = REX_FADDS(f0.f64, l_f13.f64);
	l_f13.f64 = double(REX_LOAD_D_F32(r11.u32, 0));
	l_f10.f64 = double(REX_LOAD_D_F32(r11.u32, 4));
	cr6.compare<uint32_t>(l_r10.u32, 0, xer);
	l_f9.f64 = double(REX_LOAD_D_F32(r11.u32, 8));
	l_f8.f64 = double(REX_LOAD_D_F32(r11.u32, 12));
	l_f7.f64 = double(REX_LOAD_D_F32(r11.u32, 16));
	l_f6.f64 = double(REX_LOAD_D_F32(r11.u32, 20));
	l_f5.f64 = double(REX_LOAD_D_F32(r11.u32, 24));
	r11.s64 = r11.s64 + 32;
	f0.f64 = REX_FADDS(f0.f64, l_f13.f64);
	f0.f64 = REX_FADDS(f0.f64, l_f10.f64);
	f0.f64 = REX_FADDS(f0.f64, l_f9.f64);
	f0.f64 = REX_FADDS(f0.f64, l_f8.f64);
	f0.f64 = REX_FADDS(f0.f64, l_f7.f64);
	f0.f64 = REX_FADDS(f0.f64, l_f6.f64);
	l_f13.f64 = REX_FADDS(f0.f64, l_f5.f64);
	if (!cr6.eq) goto loc_8280E07C;
	r11.s64 = -2111700992;
	temp.u32 = REX_RO_U32(0x82223400, 0x38000000);
	f0.f64 = double(temp.f32);
	l_f12.f64 = REX_FMULS(f0.f64, l_f12.f64);
	f0.f64 = REX_FMULS(f0.f64, l_f13.f64);
	l_f13.f64 = REX_FSQRTS(l_f12.f64);
	temp.f32 = float(l_f13.f64);
	BANJO_HOT_STORE_D_U32(r31.u32, 548, temp.u32);
	if (s.Stopped()) return true;
	l_f12.f64 = REX_FSQRTS(f0.f64);
	cr6.compare(l_f12.f64, l_f11.f64);
	temp.f32 = float(l_f12.f64);
	BANJO_HOT_STORE_D_U32(r31.u32, 552, temp.u32);
	if (s.Stopped()) return true;
	REX_CARD((u32)(r31.u32) + (u32)(548));
	REX_CARD((u32)(r31.u32) + (u32)(552));
	if (cr6.eq) goto loc_8280E3C0;
	r11.s64 = -2111700992;
	temp.u32 = REX_RO_U32(0x822233E0, 0x3F800000);
	f0.f64 = double(temp.f32);
	r11.s64 = -2113929216;
	l_f8.f64 = REX_FDIVS(f0.f64, l_f12.f64);
	temp.u32 = REX_RO_U32(0x82000FA0, 0x41000000);
	l_f12.f64 = double(temp.f32);
	l_f10.f64 = REX_FMADDS_KNOWN(l_f8.f64, l_f13.f64, -l_f12.f64);
	cr6.compare(l_f10.f64, f0.f64);
	if (!cr6.lt) goto loc_8280E118;
	l_f10.f64 = f0.f64;
loc_8280E118:
	REX_FLUSH_KNOWN_OFF();
	l_f12.f64 = double(g20);
	r11.s64 = -2111438848;
	l_f7.f64 = REX_FMULS(l_f12.f64, l_f13.f64);
	l_r6.s64 = -2112159744;
	l_f12.f64 = double(REX_LOAD_D_F32(r31.u32, 24));
	l_r9.s64 = 2;
	l_f11.f64 = double(REX_LOAD_D_F32(r31.u32, 28));
	l_r10.s64 = r27.s64 + 12;
	l_f13.f64 = double(REX_LOAD_D_F32(r31.u32, 556));
	l_r7.u64 = r27.u64 - r26.u64;
	temp.u32 = REX_RO_U32(0x82258A18, 0x3F000000);
	l_f9.f64 = double(temp.f32);
	r11.s64 = r26.s64 + 4;
	l_f8.f64 = REX_FMULS(l_f7.f64, l_f8.f64);
	l_f7.f64 = REX_FSUBS(f0.f64, l_f11.f64);
	l_f10.f64 = REX_FDIVS(l_f8.f64, l_f10.f64);
	l_f10.f64 = REX_FMADDS_KNOWN(l_f10.f64, l_f9.f64, f0.f64);
	l_f9.f64 = REX_FSUBS(f0.f64, l_f12.f64);
	l_f10.f64 = REX_FDIVS(f0.f64, l_f10.f64);
	l_f10.f64 = REX_FSUBS(f0.f64, l_f10.f64);
	temp.u32 = REX_RO_U32(0x821B5D88, 0x40000000);
	f0.f64 = double(temp.f32);
	l_r6.s64 = -2112159744;
	l_f8.f64 = REX_FMULS(l_f10.f64, f0.f64);
	f0.f64 = REX_FMADDS_KNOWN(l_f11.f64, l_f13.f64, l_f7.f64);
	l_f12.f64 = REX_FMULS(l_f12.f64, l_f8.f64);
	l_f12.f64 = REX_FMADDS_KNOWN(l_f9.f64, l_f13.f64, l_f12.f64);
	l_f12.f64 = REX_FSUBS(l_f12.f64, l_f13.f64);
	temp.u32 = REX_RO_U32(0x821AA730, 0x3B800000);
	l_f13.f64 = double(temp.f32);
	l_f13.f64 = REX_FMULS(l_f12.f64, l_f13.f64);
	REX_LOOP_IN(ll_f3, l_f3);
	REX_LOOP_IN(ll_f4, l_f4);
	REX_LOOP_IN(ll_f5, l_f5);
	REX_LOOP_IN(ll_f6, l_f6);
	REX_LOOP_IN(ll_f7, l_f7);
	REX_LOOP_IN(ll_f9, l_f9);
	REX_LOOP_IN(ll_f10, l_f10);
	REX_LOOP_IN(ll_f11, l_f11);
	REX_LOOP_IN(ll_f12, l_f12);
	REX_LOOP_IN(ll_f13, l_f13);
	REX_LOOP_IN(ll_r1, l_r1);
	REX_LOOP_IN(ll_r3, l_r3);
	REX_LOOP_IN(ll_r4, l_r4);
	REX_LOOP_IN(ll_r5, l_r5);
	REX_LOOP_IN(ll_r6, l_r6);
	REX_LOOP_IN(ll_r7, l_r7);
	REX_LOOP_IN(ll_r8, l_r8);
	REX_LOOP_IN(ll_r9, l_r9);
	REX_LOOP_IN(ll_r10, l_r10);
loc_8280E188:
	REX_LOOP_BARRIER_W();
	ll_r6.s64 = ll_r8.s32;
	REX_FLUSH_KNOWN_OFF();
	ll_f7.f64 = double(REX_LOAD_D_F32(ll_r10.u32, -12));
	ll_r5.s64 = ll_r9.s64 + -1;
	ll_r4.s64 = ll_r9.s32;
	ll_r5.s64 = ll_r5.s32;
	ll_r3.s64 = ll_r9.s64 + 1;
	BANJO_HOT_STORE_D_U64(ll_r1.u32, 80, ll_r6.u64);
	if (s.Stopped()) return true;
	ll_r9.s64 = ll_r9.s64 + 4;
	ll_r6.s64 = ll_r3.s32;
	BANJO_HOT_STORE_D_U64(ll_r1.u32, 88, ll_r4.u64);
	if (s.Stopped()) return true;
	ll_r8.s64 = ll_r8.s64 + 4;
	BANJO_HOT_STORE_D_U64(ll_r1.u32, 96, ll_r5.u64);
	if (s.Stopped()) return true;
	cr6.compare<int32_t>(ll_r9.s32, 255, xer);
	BANJO_HOT_STORE_D_U64(ll_r1.u32, 104, ll_r6.u64);
	if (s.Stopped()) return true;
	ll_f12.u64 = REX_LOAD_D_U64(ll_r1.u32, 80);
	ll_f12.f64 = double(ll_f12.s64);
	ll_f11.u64 = REX_SFWD_LOOSE(ll_r4.u64, REX_LOAD_D_U64(ll_r1.u32, 88));  /*lfwd*/
	ll_f10.u64 = REX_SFWD_LOOSE(ll_r5.u64, REX_LOAD_D_U64(ll_r1.u32, 96));  /*lfwd*/
	ll_f11.f64 = double(ll_f11.s64);
	ll_f10.f64 = double(ll_f10.s64);
	ll_f9.u64 = ll_r6.u64;  /*fwd*/
	ll_f9.f64 = double(ll_f9.s64);
	ll_f12.f64 = double(float(ll_f12.f64));
	ll_f11.f64 = double(float(ll_f11.f64));
	ll_f10.f64 = double(float(ll_f10.f64));
	ll_f9.f64 = double(float(ll_f9.f64));
	ll_f12.f64 = REX_FMULS(ll_f12.f64, ll_f13.f64);
	ll_f11.f64 = REX_FMULS(ll_f11.f64, ll_f13.f64);
	ll_f10.f64 = REX_FMULS(ll_f10.f64, ll_f13.f64);
	ll_f9.f64 = REX_FMULS(ll_f9.f64, ll_f13.f64);
	ll_f6.f64 = REX_FADDS(ll_f12.f64, f0.f64);
	ll_f12.f64 = REX_FADDS(ll_f12.f64, f0.f64);
	ll_f5.f64 = REX_FADDS(ll_f11.f64, f0.f64);
	ll_f4.f64 = REX_FADDS(ll_f10.f64, f0.f64);
	ll_f10.f64 = REX_FADDS(ll_f10.f64, f0.f64);
	ll_f11.f64 = REX_FADDS(ll_f11.f64, f0.f64);
	ll_f3.f64 = REX_FADDS(ll_f9.f64, f0.f64);
	ll_f9.f64 = REX_FADDS(ll_f9.f64, f0.f64);
	ll_f7.f64 = REX_FMULS(ll_f6.f64, ll_f7.f64);
	temp.f32 = float(ll_f7.f64);
	BANJO_HOT_STORE_D_U32(ll_r10.u32, -12, temp.u32);
	if (s.Stopped()) return true;
	ll_f7.f64 = double(REX_LOAD_D_F32(r11.u32, -4));
	ll_f12.f64 = REX_FMULS(ll_f12.f64, ll_f7.f64);
	temp.f32 = float(ll_f12.f64);
	BANJO_HOT_STORE_D_U32_C(r11.u32, -4, temp.u32);
	if (s.Stopped()) return true;
	ll_f12.f64 = double(REX_LOAD_F32(ll_r7.u32 + r11.u32));
	ll_f12.f64 = REX_FMULS(ll_f4.f64, ll_f12.f64);
	temp.f32 = float(ll_f12.f64);
	BANJO_HOT_STORE_U32_C(ll_r7.u32 + r11.u32, temp.u32);
	if (s.Stopped()) return true;
	ll_f12.f64 = double(REX_LOAD_D_F32(r11.u32, 0));
	ll_f12.f64 = REX_FMULS(ll_f10.f64, ll_f12.f64);
	temp.f32 = float(ll_f12.f64);
	BANJO_HOT_STORE_D_U32(r11.u32, 0, temp.u32);
	if (s.Stopped()) return true;
	ll_f12.f64 = double(REX_LOAD_D_F32(ll_r10.u32, -4));
	ll_f12.f64 = REX_FMULS(ll_f5.f64, ll_f12.f64);
	temp.f32 = float(ll_f12.f64);
	BANJO_HOT_STORE_D_U32(ll_r10.u32, -4, temp.u32);
	if (s.Stopped()) return true;
	ll_f12.f64 = double(REX_LOAD_D_F32(r11.u32, 4));
	ll_f12.f64 = REX_FMULS(ll_f11.f64, ll_f12.f64);
	temp.f32 = float(ll_f12.f64);
	BANJO_HOT_STORE_D_U32(r11.u32, 4, temp.u32);
	if (s.Stopped()) return true;
	ll_f12.f64 = double(REX_LOAD_D_F32(ll_r10.u32, 0));
	ll_f12.f64 = REX_FMULS(ll_f3.f64, ll_f12.f64);
	temp.f32 = float(ll_f12.f64);
	BANJO_HOT_STORE_D_U32(ll_r10.u32, 0, temp.u32);
	if (s.Stopped()) return true;
	REX_CARD((u32)(ll_r10.u32) + (u32)(-12));
	REX_CARD((u32)(ll_r10.u32) + (u32)(0));
	ll_f12.f64 = double(REX_LOAD_D_F32(r11.u32, 8));
	ll_r10.s64 = ll_r10.s64 + 16;
	ll_f12.f64 = REX_FMULS(ll_f9.f64, ll_f12.f64);
	temp.f32 = float(ll_f12.f64);
	BANJO_HOT_STORE_D_U32(r11.u32, 8, temp.u32);
	if (s.Stopped()) return true;
	REX_CARD((u32)(r11.u32) + (u32)(0));
	REX_CARD((u32)(r11.u32) + (u32)(8));
	r11.s64 = r11.s64 + 16;
	if (cr6.lt) goto loc_8280E188;
	REX_LOOP_OUT(ll_f3, l_f3);
	REX_LOOP_OUT(ll_f4, l_f4);
	REX_LOOP_OUT(ll_f5, l_f5);
	REX_LOOP_OUT(ll_f6, l_f6);
	REX_LOOP_OUT(ll_f7, l_f7);
	REX_LOOP_OUT(ll_f9, l_f9);
	REX_LOOP_OUT(ll_f10, l_f10);
	REX_LOOP_OUT(ll_f11, l_f11);
	REX_LOOP_OUT(ll_f12, l_f12);
	REX_LOOP_OUT(ll_r3, l_r3);
	REX_LOOP_OUT(ll_r4, l_r4);
	REX_LOOP_OUT(ll_r5, l_r5);
	REX_LOOP_OUT(ll_r6, l_r6);
	REX_LOOP_OUT(ll_r8, l_r8);
	REX_LOOP_OUT(ll_r9, l_r9);
	REX_LOOP_OUT(ll_r10, l_r10);
	cr6.compare<int32_t>(l_r8.s32, 256, xer);
	if (!cr6.lt) goto loc_8280E2E0;
	r11.u64 = ((uint32_t)(l_r8.u32 << 2));
	r11.u64 = r11.u64 + r26.u64;
	REX_LOOP_IN(ll_f10, l_f10);
	REX_LOOP_IN(ll_f11, l_f11);
	REX_LOOP_IN(ll_f12, l_f12);
	REX_LOOP_IN(ll_f13, l_f13);
	REX_LOOP_IN(ll_r1, l_r1);
	REX_LOOP_IN(ll_r7, l_r7);
	REX_LOOP_IN(ll_r8, l_r8);
	REX_LOOP_IN(ll_r10, l_r10);
loc_8280E298:
	REX_LOOP_BARRIER_W();
	ll_r10.s64 = ll_r8.s32;
	REX_FLUSH_KNOWN_OFF();
	ll_f11.f64 = double(REX_LOAD_F32(r11.u32 + ll_r7.u32));
	ll_r8.s64 = ll_r8.s64 + 1;
	cr6.compare<int32_t>(ll_r8.s32, 256, xer);
	BANJO_HOT_STORE_D_U64(ll_r1.u32, 104, ll_r10.u64);
	if (s.Stopped()) return true;
	ll_f12.u64 = ll_r10.u64;  /*fwd*/
	ll_f12.f64 = double(ll_f12.s64);
	ll_f12.f64 = double(float(ll_f12.f64));
	ll_f12.f64 = REX_FMULS(ll_f12.f64, ll_f13.f64);
	ll_f10.f64 = REX_FADDS(ll_f12.f64, f0.f64);
	ll_f12.f64 = REX_FADDS(ll_f12.f64, f0.f64);
	ll_f11.f64 = REX_FMULS(ll_f10.f64, ll_f11.f64);
	temp.f32 = float(ll_f11.f64);
	BANJO_HOT_STORE_U32_C(r11.u32 + ll_r7.u32, temp.u32);
	if (s.Stopped()) return true;
	ll_f11.f64 = double(REX_LOAD_D_F32(r11.u32, 0));
	ll_f12.f64 = REX_FMULS(ll_f12.f64, ll_f11.f64);
	temp.f32 = float(ll_f12.f64);
	BANJO_HOT_STORE_D_U32_C(r11.u32, 0, temp.u32);
	if (s.Stopped()) return true;
	r11.s64 = r11.s64 + 4;
	if (cr6.lt) goto loc_8280E298;
	REX_LOOP_OUT(ll_f10, l_f10);
	REX_LOOP_OUT(ll_f11, l_f11);
	REX_LOOP_OUT(ll_f12, l_f12);
	REX_LOOP_OUT(ll_r8, l_r8);
	REX_LOOP_OUT(ll_r10, l_r10);
loc_8280E2E0:
	REX_FLUSH_KNOWN_OFF();
	temp.f32 = float(l_f8.f64);
	BANJO_HOT_STORE_D_U32_C(r31.u32, 556, temp.u32);
	if (s.Stopped()) return true;
	l_r3.s64 = 0;
	l_r1.s64 = l_r1.s64 + 192;
	{ ctx.f3 = l_f3; ctx.f4 = l_f4; ctx.r1 = l_r1; ctx.r3 = l_r3; ctx.r4 = l_r4; return true; }
loc_8280E2F0:
	cr6.compare<uint32_t>(l_r10.u32, 1, xer);
	if (!cr6.eq) goto loc_8280E3C0;
	l_r10.s64 = l_r6.s64 + 12;
	r11.s64 = r27.s64 + 4;
	l_r7.u64 = l_r6.u64 - r27.u64;
	l_r9.s64 = 64;
loc_8280E308:
	REX_FLUSH_KNOWN_OFF();
	f0.f64 = double(REX_LOAD_D_F32(l_r10.u32, -12));
	l_r9.s64 = l_r9.s64 + -1;
	l_f13.f64 = double(g20);
	f0.f64 = REX_FMULS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(r11.u32, -4, temp.u32);
	if (s.Stopped()) return true;
	f0.f64 = double(REX_LOAD_F32(r11.u32 + l_r7.u32));
	cr6.compare<uint32_t>(l_r9.u32, 0, xer);
	l_f13.f64 = double(g20);
	f0.f64 = REX_FMULS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(r11.u32, 0, temp.u32);
	if (s.Stopped()) return true;
	f0.f64 = double(REX_LOAD_D_F32(l_r10.u32, -4));
	l_f13.f64 = double(g20);
	f0.f64 = REX_FMULS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(r11.u32, 4, temp.u32);
	if (s.Stopped()) return true;
	f0.f64 = double(REX_LOAD_D_F32(l_r10.u32, 0));
	l_r10.s64 = l_r10.s64 + 16;
	l_f13.f64 = double(g20);
	f0.f64 = REX_FMULS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(r11.u32, 8, temp.u32);
	if (s.Stopped()) return true;
	REX_CARD((u32)(r11.u32) + (u32)(-4));
	REX_CARD((u32)(r11.u32) + (u32)(8));
	r11.s64 = r11.s64 + 16;
	if (!cr6.eq) goto loc_8280E308;
	l_r10.s64 = l_r8.s64 + 12;
	r11.s64 = r26.s64 + 4;
	l_r8.u64 = l_r8.u64 - r26.u64;
	l_r9.s64 = 64;
loc_8280E36C:
	REX_FLUSH_KNOWN_OFF();
	f0.f64 = double(REX_LOAD_D_F32(l_r10.u32, -12));
	l_r9.s64 = l_r9.s64 + -1;
	l_f13.f64 = double(g20);
	f0.f64 = REX_FMULS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(r11.u32, -4, temp.u32);
	if (s.Stopped()) return true;
	f0.f64 = double(REX_LOAD_F32(r11.u32 + l_r8.u32));
	cr6.compare<uint32_t>(l_r9.u32, 0, xer);
	l_f13.f64 = double(g20);
	f0.f64 = REX_FMULS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(r11.u32, 0, temp.u32);
	if (s.Stopped()) return true;
	f0.f64 = double(REX_LOAD_D_F32(l_r10.u32, -4));
	l_f13.f64 = double(g20);
	f0.f64 = REX_FMULS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(r11.u32, 4, temp.u32);
	if (s.Stopped()) return true;
	f0.f64 = double(REX_LOAD_D_F32(l_r10.u32, 0));
	l_r10.s64 = l_r10.s64 + 16;
	l_f13.f64 = double(g20);
	f0.f64 = REX_FMULS(f0.f64, l_f13.f64);
	temp.f32 = float(f0.f64);
	BANJO_HOT_STORE_D_U32(r11.u32, 8, temp.u32);
	if (s.Stopped()) return true;
	REX_CARD((u32)(r11.u32) + (u32)(-4));
	REX_CARD((u32)(r11.u32) + (u32)(8));
	r11.s64 = r11.s64 + 16;
	if (!cr6.eq) goto loc_8280E36C;
loc_8280E3C0:
	l_r3.s64 = 0;
	l_r1.s64 = l_r1.s64 + 192;
	{ ctx.r1 = l_r1; ctx.r3 = l_r3; ctx.r4 = l_r4; return true; }

}

}  // namespace n_8280DBD8

// ---------------------------------------------------------------------------------------------------------------------
// sub_8280C500 - the effect stage's check of a 1 KB channel block (r3 = 256 floats): r3 = 1 when every sample is finite
// and |x| <= 100 (0x8218CE54), else 0 at the first that is not. Finiteness is sub_828D8C78 (8 instructions, inlined):
// the sample as a double stored to the stack word r1 + 16 (stfd) and its top halfword read back (lhz) for the
// exponent. Console (e50 race, XT@827FF688): 13 samples inside the effect stage's copy n_827E45A8, on the sample loads
// of the loop; each sample is converted (lfs), stored as a doubleword to the stack, read back as a halfword (a narrower
// load of a store just made) and loaded and converted again for the |x| test. Here: both tests on the single's bits
// (exponent 0xFF: not finite; magnitude bits over 0x42C80000: over 100; NaNs have stopped at the first test), the
// conversion (rex::ppc::SingleToDoubleAnyMode, the copy's) and the stack doubleword only for the last sample tested.
// Writes what the copy writes: its frame saves (the link register at r1 - 8 as REX_DEAD_LR_SAVE stores it, zeros for
// the locals r30, r31, f31 at r1 - 24 / - 16 / - 32), the back chain at r1 - 112, the last sample's double at r1 - 96.
// Registers as the copy leaves them: f1 (the last sample, as a double), r3. Declines: the block or the frame wrapping
// or crossing the physical view, the block overlapping the frame.
namespace n_8280C500 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  using namespace pgr4a;
  if (!katamari::KOn(kP4BlockCheck)) [[unlikely]] return false;
  const uint32_t p = ctx.r3.u32, sp = ctx.r1.u32;
  if (!detail::Straight(p, 1024) || !detail::Straight(sp - 112u, 112) || pgr4::Overlap(p, 1024, sp - 112u, 112))
      [[unlikely]]
    return false;
  s.Hand(kP4BlockCheck, 1024);
  if (!s.Note(sp - 112u, 112)) [[unlikely]] return true;
  PPCRegister r12{};
  REX_LR_READ(r12);
  REX_DEAD_LR_SAVE(pgr4::PutW(base, sp - 8u, r12.u32));
  REX_DEAD_SAVE(PutD(base, sp - 24u, 0));
  REX_DEAD_SAVE(PutD(base, sp - 16u, 0));
  REX_DEAD_SAVE(PutD(base, sp - 32u, 0));
  REX_CHAIN_STORE(pgr4::PutW(base, sp - 112u, sp));
  const uint8_t* q = ::banjo::hot::Raw(base, p);
  uint32_t i = 0, w = 0, ok = 1;
  for (; i < 256; ++i) {
    w = katamari::LoadW(q + 4u * i);
    if ((w & 0x7F800000u) == 0x7F800000u || (w & 0x7FFFFFFFu) > 0x42C80000u) {
      ok = 0;
      break;
    }
  }
  if (i == 256) w = katamari::LoadW(q + 1020);
  const double f1 = rex::ppc::SingleToDoubleAnyMode(w);
  PutD(base, sp - 96u, std::bit_cast<uint64_t>(f1));
  ctx.f1.f64 = f1;
  ctx.r3.u64 = ok;
  return true;
}

}  // namespace n_8280C500

// ---------------------------------------------------------------------------------------------------------------------
// sub_828D8C78 - is f1 finite (the C runtime's _finite of a double): stfd f1,16(r1), lhz of the doubleword's top
// halfword, r3 = 0 when its exponent field is all ones (infinity or NaN), else 1. 8 instructions, inlined (a member)
// into the copies of its callers (the effect stage's block check before its native, the XAudio limiter check
// sub_8280E918 and six others). Console (e50 race, XT@8291DA20): 7 samples inside n_8280E918 alone, on the halfword
// load of the doubleword just stored (a narrower load of a store in flight). Here: the doubleword stored as the
// original does (r1 + 16; a stack store, no card), r3 from the register's bits. Registers as the copy leaves them: r3.
// Declines: the stack doubleword wrapping or crossing the physical view.
namespace n_828D8C78 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  using namespace pgr4a;
  if (!katamari::KOn(kP4Finite)) [[unlikely]] return false;
  const uint32_t a = ctx.r1.u32 + 16u;
  if (!detail::Straight(a, 8)) [[unlikely]] return false;
  s.Hand(kP4Finite, 0);
  if (!s.Note(a, 8)) [[unlikely]] return true;
  const uint64_t d = ctx.f1.u64;
  PutD(base, a, d);
  ctx.r3.u64 = (uint32_t(d >> 48) & 0x7FF0u) == 0x7FF0u ? 0u : 1u;
  return true;
}

}  // namespace n_828D8C78
