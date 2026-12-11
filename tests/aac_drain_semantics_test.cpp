// A/B/C tests for the AAC drain semantics, against the project's own
// libswresample.
//
// Built with external/ffmpeg's headers, linked against external/ffmpeg's import
// libraries, and run beside the 5.x DLLs, so no result here can be attributed
// to the system FFmpeg -- which is a different major version (8.x /
// swresample-6 against the project's 7.x / swresample-5). The version is
// printed and asserted, not assumed.
//
// What this suite is allowed to claim
// ----------------------------------
// The resampler is real. The code around it -- drain_pending(), the pre-send
// drain, the per-frame budget -- is a transcription of SceAudiodecUser.cpp,
// because driving the original needs a guest. So these are integration tests of
// the resampler and of the drain contract, and model tests of the guest-facing
// control flow. They are not hardware verification, and nothing here says a
// game plays at the right speed.
//
// PCM content, not just counts
// ----------------------------
// Every packet carries a distinct deterministic waveform (see fill_frame). Each
// call's output is appended to a running buffer at the exact offset the caller
// would have advanced to, so the concatenation is the PCM stream a guest would
// receive. That stream is then compared sample by sample against an independent
// reference: one resampler, the same configuration, the same input, driven with
// no capacity limit at all. Comparing only totals would miss duplication, loss
// and reordering, which is precisely what this suite has to rule out.
extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}
#include <algorithm>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

static int failures = 0;
static int assertions = 0;

static void check(const char *what, int ok) {
  assertions++;
  printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
  if (!ok)
    failures++;
}

// No <math.h> and no libm: FFmpeg's headers already define M_PI-adjacent
// macros, and redefining them collides. A triangle wave is deterministic, needs
// no transcendental functions, and varies enough per packet that a duplicated
// or reordered packet is visible in the samples themselves.
static const int IN_CH = 2, OUT_CH = 1, IN_FRAMES = 2048;
static const int IN_RATE = 48000, OUT_RATE = 24000;
// 1 ch * 2048 B * 2 (is_sbr): the per-frame PCM budget SceAudiodecUser.cpp uses
// for AAC.
static const uint32_t PCM_MAX = 4096;

// A triangle in [-1, 1] with a period of `period` samples and a phase offset in
// cycles.
static double tri(double phase_cycles, double period) {
  double x = phase_cycles / period;
  x -= (double)(long long)x; // fractional part, positive
  return 4.0 * (x < 0.5 ? x : 1.0 - x) - 1.0;
}

// Each packet gets its own frequency and phase, so the output differs packet to
// packet and a repeat is detectable from content alone. Left and right differ,
// so a swapped plane shows up too.
static void fill_frame(float *planes[IN_CH], int packet) {
  const double period = 220.0 + 55.0 * (packet % 8);
  const double phase = 0.37 * packet;
  for (int i = 0; i < IN_FRAMES; i++) {
    planes[0][i] = (float)(0.30 * tri((double)i + phase * period, period));
    planes[1][i] =
        (float)(0.30 *
                tri((double)i * 1.5 + phase * period + 0.5 * period, period));
  }
}

// ---------------------------------------------------------------------------------------------------
// The decoder model. Mirrors AacDecoderState: same fields, same order of
// operations, same guards. `use_fixed_query` selects the new
// has_drainable_output() or the old delay-based one, so the bug and the fix can
// be compared under identical conditions.
// ---------------------------------------------------------------------------------------------------
struct Aac {
  SwrContext *swr = nullptr;
  bool frame_feedable = false;
  bool drain_exhausted = false;
  uint32_t progress_count = 0;
  bool resampler_broken = false;
  uint32_t output_capacity = UINT32_MAX;
  int out_sample_rate = OUT_RATE;
  bool use_fixed_query = true;
  int packets_sent = 0;
  // The frame currently held by the decoder, as send() would have left it.
  std::vector<float> cur[IN_CH];

  bool has_drainable_output() const {
    if (frame_feedable)
      return true;
    if (!swr)
      return false;
    if (resampler_broken)
      return false;
    if (use_fixed_query && drain_exhausted)
      return false;
    const int base = out_sample_rate > 0 ? out_sample_rate : 48000;
    return swr_get_delay(swr, base) > 0;
  }

  // Mirrors send(): decode a packet into the frame buffer. Here the "decode" is
  // the deterministic waveform, which is the only part of send() this suite
  // needs.
  void send_packet(int packet) {
    // Both planes are sized before either is written: fill_frame() writes both,
    // and a plane that has not been resized yet has a null data(), which is a
    // crash rather than a wrong sample.
    for (int c = 0; c < IN_CH; c++)
      cur[c].resize(IN_FRAMES);
    float *planes[IN_CH] = {cur[0].data(), cur[1].data()};
    fill_frame(planes, packet);
    frame_feedable = true;
    drain_exhausted = false;
    packets_sent++;
  }

  // Mirrors receive(). Returns the sample count via `out_samples`, exactly as
  // size->samples does.
  bool receive(uint8_t *data, uint32_t *out_samples) {
    *out_samples = 0;
    if (resampler_broken || !swr)
      return true;

    const uint32_t channels = OUT_CH;
    const uint32_t bytes_per_frame = sizeof(int16_t) * channels;

    const bool has_frame = frame_feedable && IN_FRAMES > 0;
    const uint32_t frame_frames = has_frame ? (uint32_t)IN_FRAMES : 0;

    uint32_t fits;
    if (output_capacity == UINT32_MAX) {
      const int base = out_sample_rate > 0 ? out_sample_rate : 48000;
      const int64_t pending = swr_get_delay(swr, base);
      const uint32_t pending_frames =
          pending > 0 ? (uint32_t)std::min<int64_t>(pending, INT32_MAX) : 0;
      fits = frame_frames + pending_frames + 0x100;
      fits = std::min<uint32_t>(fits, INT32_MAX);
    } else {
      fits = bytes_per_frame ? (output_capacity / bytes_per_frame) : 0;
      fits = std::min<uint32_t>(fits, INT32_MAX);
    }

    uint32_t produced = 0;
    bool ok = true;

    if (data) {
      const uint8_t **input = nullptr;
      int input_frames = 0;
      // Declared at this scope, not inside the branch below: swr_convert() is
      // called after the branch and reads through `input`, so an array that
      // went out of scope would leave it pointing at dead stack -- which is
      // exactly how this crashed on the first run.
      const uint8_t *planes[IN_CH] = {nullptr, nullptr};
      if (has_frame) {
        planes[0] = (const uint8_t *)cur[0].data();
        planes[1] = (const uint8_t *)cur[1].data();
        input = planes;
        input_frames = (int)frame_frames;
      }

      if (fits > 0) {
        const int converted =
            swr_convert(swr, &data, (int)fits, input, input_frames);
        if (converted < 0) {
          ok = false;
        } else {
          const bool consumed_input = has_frame;
          if (has_frame)
            frame_feedable = false;
          produced = (uint32_t)converted;

          if (produced > 0)
            drain_exhausted = false;
          else if (!consumed_input)
            drain_exhausted = true;

          if (consumed_input || produced > 0)
            progress_count++;
        }
      }
    } else {
      produced = frame_frames;
    }

    *out_samples = produced;
    return ok;
  }

  bool init(int in_rate) {
    AVChannelLayout il{}, ol{};
    av_channel_layout_default(&il, IN_CH);
    av_channel_layout_default(&ol, OUT_CH);
    const int r =
        swr_alloc_set_opts2(&swr, &ol, AV_SAMPLE_FMT_S16, out_sample_rate, &il,
                            AV_SAMPLE_FMT_FLTP, in_rate, 0, nullptr);
    av_channel_layout_uninit(&il);
    av_channel_layout_uninit(&ol);
    if (r < 0 || !swr) {
      swr = nullptr;
      return false;
    }
    return swr_init(swr) >= 0;
  }
  ~Aac() {
    if (swr)
      swr_free(&swr);
  }
};

// The PCM a guest receives, accumulated exactly as the caller would: appended
// at the running offset.
struct Pcm {
  std::vector<int16_t> s;
  void append(const int16_t *p, uint32_t n) { s.insert(s.end(), p, p + n); }
};

// ---------------------------------------------------------------------------------------------------
// One Decode call, mirroring decode_audio_frames() in SceAudiodecUser.cpp,
// including the output pointer advance at line 428 and the `remaining` clamp at
// line 424.
//
// `packets` bounds how many ES packets this call may consume; `slots` is
// nb_frames.
// ---------------------------------------------------------------------------------------------------
struct CallResult {
  int packets_consumed = 0;
  uint32_t bytes_written = 0;
  bool ok = true;
  bool hit_stall_exit = false;
};

static CallResult decode_call(Aac &d, Pcm &pcm, int slots, int max_packets,
                              int *packet_cursor) {
  CallResult res;
  uint32_t pcm_size_given = 0;
  int16_t staging[PCM_MAX / 2];

  auto drain_pending = [&](uint32_t frame_start) -> bool {
    for (bool first = true;; first = false) {
      const uint32_t frame_used = pcm_size_given - frame_start;
      const uint32_t remaining =
          (frame_used < PCM_MAX) ? PCM_MAX - frame_used : 0;
      if (remaining == 0)
        break;
      if (!first && !d.has_drainable_output())
        break;

      const uint32_t progress_before = d.progress_count;
      d.output_capacity = remaining;

      uint32_t samples = 0;
      if (!d.receive((uint8_t *)staging, &samples)) {
        res.ok = false;
        return false;
      }
      if (d.progress_count == progress_before)
        break;

      if (samples > 0) {
        uint32_t bytes = samples * OUT_CH * sizeof(int16_t);
        if (bytes > remaining)
          bytes = remaining; // line 424
        pcm.append(staging, bytes / sizeof(int16_t));
        pcm_size_given += bytes; // line 427
        res.bytes_written += bytes;
      }

      if (!d.has_drainable_output())
        break;
    }
    return true;
  };

  for (int slot = 0; slot < slots; slot++) {
    const uint32_t frame_start = pcm_size_given;

    if (d.has_drainable_output()) {
      const uint32_t given_before = pcm_size_given;
      if (!drain_pending(frame_start))
        return res;
      if (d.has_drainable_output()) {
        if (pcm_size_given != given_before)
          continue;
        res.hit_stall_exit = true; // line 462
        break;
      }
    }

    if (res.packets_consumed >= max_packets)
      break;

    d.send_packet(*packet_cursor);
    (*packet_cursor)++;
    res.packets_consumed++;

    if (!drain_pending(frame_start))
      return res;
  }
  return res;
}

// ---------------------------------------------------------------------------------------------------
// The independent reference: one resampler, same configuration, same input, no
// capacity limit, and no drain logic at all. Whatever the tested path delivers
// has to match this.
// ---------------------------------------------------------------------------------------------------
// The reference, with the two call-pattern choices made explicit rather than
// assumed. They are not cosmetic: swr_convert(NULL, 0) is a drain, and a drain
// feeds silence through the filter, so a stream that is drained between packets
// is NOT the same signal as one that never is. Comparing across different
// patterns would attribute a real difference to rounding.
struct RefOpts {
  bool drain_midstream; // ask again with no frame after every packet, as the
                        // caller does
  bool flush_tail;      // drain once more after the last packet, as EOS does
};

static std::vector<int16_t> reference_pcm(int packets, int in_rate,
                                          int out_rate, RefOpts o,
                                          uint32_t *ref_total = nullptr) {
  Aac ref;
  ref.out_sample_rate = out_rate;
  ref.use_fixed_query = true;
  std::vector<int16_t> out;
  if (!ref.init(in_rate))
    return out;

  std::vector<int16_t> buf(1 << 20);
  ref.output_capacity = UINT32_MAX;
  uint32_t samples = 0;

  for (int i = 0; i < packets; i++) {
    ref.send_packet(i);
    ref.receive((uint8_t *)buf.data(), &samples);
    out.insert(out.end(), buf.begin(), buf.begin() + samples);
    if (o.drain_midstream) {
      for (int k = 0; k < 8; k++) {
        uint32_t more = 0;
        ref.receive((uint8_t *)buf.data(), &more);
        if (more == 0)
          break;
        out.insert(out.end(), buf.begin(), buf.begin() + more);
      }
    }
  }
  if (o.flush_tail) {
    for (int i = 0; i < 64; i++) {
      uint32_t more = 0;
      ref.receive((uint8_t *)buf.data(), &more);
      if (more == 0)
        break;
      out.insert(out.end(), buf.begin(), buf.begin() + more);
    }
  }
  if (ref_total)
    *ref_total = (uint32_t)out.size();
  return out;
}

// Compare two PCM streams. `tolerance` is the largest absolute difference
// allowed per sample; it is passed explicitly at each call site so the reason
// for its value is visible there.
struct Cmp {
  bool size_equal = false;
  uint32_t common = 0;
  uint32_t max_diff = 0;
  uint32_t differing = 0;
  bool identical_prefix = false;
};

static Cmp compare_pcm(const std::vector<int16_t> &a,
                       const std::vector<int16_t> &b, uint32_t tolerance) {
  Cmp r;
  r.size_equal = (a.size() == b.size());
  r.common = (uint32_t)std::min(a.size(), b.size());
  for (uint32_t i = 0; i < r.common; i++) {
    const uint32_t d = (uint32_t)abs((int)a[i] - (int)b[i]);
    if (d > r.max_diff)
      r.max_diff = d;
    if (d > tolerance)
      r.differing++;
  }
  r.identical_prefix = (r.differing == 0);
  return r;
}

// ---------------------------------------------------------------------------------------------------
// A. continuous input, PCM content
// ---------------------------------------------------------------------------------------------------
static void group_A() {
  printf("\n=== A. continuous input, PCM content (%d -> %d Hz) ===\n", IN_RATE,
         OUT_RATE);

  const int packets = 8;

  // The bug, for contrast: the old query stalls after the first packet.
  {
    Aac d;
    if (!d.init(IN_RATE)) {
      failures++;
      return;
    }
    d.use_fixed_query = false;
    Pcm pcm;
    int cursor = 0;
    for (int call = 0; call < packets; call++)
      decode_call(d, pcm, 1, 1, &cursor);
    printf("  old query: %zu samples from %d packets\n", pcm.s.size(),
           d.packets_sent);
    check("A0 the old query loses most of the stream (this is the bug)",
          d.packets_sent < packets);
  }

  // The tested path: one packet and one slot per call, so the guest-facing
  // accounting is exact.
  Aac d;
  if (!d.init(IN_RATE)) {
    failures++;
    return;
  }
  Pcm pcm;
  int cursor = 0;
  int total_packets = 0;
  for (int call = 0; call < packets; call++) {
    const CallResult r = decode_call(d, pcm, 1, 1, &cursor);
    total_packets += r.packets_consumed;
  }
  printf("  tested path: %zu samples from %d packets\n", pcm.s.size(),
         total_packets);
  check("A1 every call consumes its packet", total_packets == packets);

  // Reference: same input, same configuration, no capacity limit, tail flushed.
  uint32_t ref_total = 0;
  const std::vector<int16_t> ref =
      reference_pcm(packets, IN_RATE, OUT_RATE, {true, true}, &ref_total);
  printf("  reference:   %u samples (same input, same drain pattern, tail "
         "flushed)\n",
         ref_total);

  // Tolerance: both paths run the same libswresample on the same samples in the
  // same order, so the arithmetic is bit-identical. The only legitimate
  // difference would be a different partitioning of the same conversion, and
  // swr is stateful, so partitioning does not change the result either. Zero is
  // therefore the honest tolerance; a nonzero one here would hide reordering.
  const Cmp c = compare_pcm(pcm.s, ref, 0);
  printf("  compare: size_equal=%d common=%u max_diff=%u differing=%u\n",
         (int)c.size_equal, c.common, c.max_diff, c.differing);
  // One assertion, not two. A sample-for-sample match on a size-equal stream
  // already implies the counts agree; asserting the count separately only
  // inflated the total.
  check("A2 the delivered PCM matches the reference sample for sample",
        c.size_equal && c.identical_prefix);

  // A self-check that does not go through the reference at all: if the model
  // were somehow feeding the same packet eight times, the reference would
  // repeat it too and the comparison above would still pass.
  //
  // Two properties have to hold, and an earlier version of this check
  // conflated them -- it measured each slice's amplitude span, which proves
  // each slice is non-constant but says nothing about whether the eight slices
  // differ from one another:
  //
  //   (a) every slice carries a real waveform rather than a flat line;
  //   (b) no two slices are the same signal.
  //
  // (b) is the one that catches a duplicated packet, so it is asserted on its
  // own, by comparing slices pairwise.
  const size_t per_packet = pcm.s.size() / packets;
  std::vector<std::vector<int16_t>> slices;
  for (int p = 0; p < packets && per_packet > 0; p++) {
    const size_t from = p * per_packet;
    const size_t to = std::min((p + 1) * per_packet, pcm.s.size());
    slices.emplace_back(pcm.s.begin() + from, pcm.s.begin() + to);
  }

  int non_constant = 0;
  for (const auto &sl : slices) {
    if (sl.empty())
      continue;
    const auto mm = std::minmax_element(sl.begin(), sl.end());
    if ((int)*mm.second - (int)*mm.first > 1000)
      non_constant++;
  }
  check("A3 every packet's slice is a non-constant waveform",
        non_constant == packets);

  // Pairwise inequality. Two slices count as "the same" only if they match
  // sample for sample; a tolerance would let genuinely similar packets pass.
  int identical_pairs = 0;
  int compared_pairs = 0;
  for (size_t i = 0; i < slices.size(); i++) {
    for (size_t j = i + 1; j < slices.size(); j++) {
      compared_pairs++;
      if (slices[i].size() == slices[j].size() &&
          std::equal(slices[i].begin(), slices[i].end(), slices[j].begin()))
        identical_pairs++;
    }
  }
  printf("  slice pairs compared: %d, identical: %d\n", compared_pairs,
         identical_pairs);
  check("A4 no two packets deliver the same PCM", identical_pairs == 0);
}

// ---------------------------------------------------------------------------------------------------
// B. capacity starvation and recovery on the SAME decoder
// ---------------------------------------------------------------------------------------------------
static void group_B() {
  printf(
      "\n=== B. capacity starvation, then recovery on the same decoder ===\n");

  const int packets = 4;

  Aac d;
  if (!d.init(IN_RATE)) {
    failures++;
    return;
  }

  // Build up a backlog: send packets and collect only a little, so the
  // resampler holds audio.
  Pcm pcm;
  int cursor = 0;
  d.output_capacity = UINT32_MAX;
  for (int i = 0; i < packets; i++) {
    d.send_packet(cursor++);
    int16_t buf[PCM_MAX / 2];
    uint32_t samples = 0;
    d.receive((uint8_t *)buf, &samples);
    pcm.append(buf, samples);
  }
  const size_t before_starve = pcm.s.size();
  const bool exhausted_before = d.drain_exhausted;
  {
    // How much is genuinely still owed at the moment of starvation?
    // swr_get_delay() reports a fixed residual on a converting context, so it
    // is an upper bound rather than the answer -- the real answer is what a
    // roomy drain would hand over, so measure that on a copy.
    Aac probe;
    probe.out_sample_rate = OUT_RATE;
    probe.use_fixed_query = true;
    probe.init(IN_RATE);
    int cursor2 = 0;
    Pcm scratch;
    for (int i = 0; i < packets; i++) {
      probe.send_packet(cursor2++);
      int16_t pb[PCM_MAX / 2];
      uint32_t ps = 0;
      probe.receive((uint8_t *)pb, &ps);
      scratch.append(pb, ps);
    }
    probe.output_capacity = UINT32_MAX;
    uint32_t owed = 0;
    for (int k = 0; k < 8; k++) {
      int16_t pb[1 << 16];
      uint32_t ps = 0;
      if (!probe.receive((uint8_t *)pb, &ps))
        break;
      if (ps == 0)
        break;
      scratch.append(pb, ps);
      owed += ps;
    }
    printf("  actually still owed at starvation: %u samples "
           "(swr_get_delay=%lld)\n",
           owed, (long long)swr_get_delay(d.swr, OUT_RATE));
  }
  printf("  delivered before starvation: %zu samples, drain_exhausted=%d\n",
         before_starve, (int)exhausted_before);

  // 1-byte capacity: below one interleaved sample frame, so swr_convert must
  // not be called with a writable buffer and nothing can be produced.
  d.output_capacity = 1;
  int16_t guard[8];
  memset(guard, 0x7f, sizeof(guard));
  uint32_t starved_samples = 0;
  const uint32_t progress_before = d.progress_count;
  const bool starved_ok = d.receive((uint8_t *)guard, &starved_samples);
  printf("  1-byte capacity: ok=%d samples=%u progress %u->%u\n",
         (int)starved_ok, starved_samples, progress_before, d.progress_count);

  check("B1 a 1-byte capacity reports success rather than an API error",
        starved_ok);
  check("B2 a 1-byte capacity produces no samples", starved_samples == 0);
  check("B3 a 1-byte capacity writes nothing into the caller's buffer",
        guard[0] == 0x7f7f && guard[1] == 0x7f7f);
  // The decisive one: no conversion ran, so nothing was observed, so the flag
  // must be untouched.
  check("B4 a starved call does not mark the drain exhausted",
        d.drain_exhausted == exhausted_before);
  check("B5 a starved call does not count as progress",
        d.progress_count == progress_before);

  // Recovery: the same decoder, a real capacity, must still hand out the
  // backlog.
  d.output_capacity = UINT32_MAX;
  int16_t buf[1 << 16];
  uint32_t recovered = 0;
  int rounds = 0;
  for (; rounds < 64; rounds++) {
    if (!d.has_drainable_output() && rounds > 0)
      break;
    uint32_t samples = 0;
    if (!d.receive((uint8_t *)buf, &samples))
      break;
    if (samples == 0)
      break;
    pcm.append(buf, samples);
    recovered += samples;
  }
  printf("  after recovery: %u samples in %d rounds, total %zu\n", recovered,
         rounds, pcm.s.size());
  // What is actually under test here is narrow, and worth stating exactly: of
  // the 4096 samples these four packets produce, 4080 were handed over before
  // the starvation, so only the last 16 were still owed. The assertion is that
  // those 16 survive a 1-byte call and come out afterwards -- not that a large
  // backlog is recovered. Multi-round recovery under a partial capacity is a
  // different test and is not covered here.
  check("B6 the samples still owed at starvation are delivered after recovery",
        recovered > 0);
  check("B7 recovery reaches a stable end rather than looping", rounds < 64);

  // Compare the whole stream against an independent reference.
  uint32_t ref_total = 0;
  const std::vector<int16_t> ref =
      reference_pcm(packets, IN_RATE, OUT_RATE, {false, true}, &ref_total);
  printf("  reference for the same %d packets: %u samples\n", packets,
         ref_total);
  const Cmp c = compare_pcm(pcm.s, ref, 0);
  printf("  compare: size_equal=%d common=%u max_diff=%u differing=%u\n",
         (int)c.size_equal, c.common, c.max_diff, c.differing);
  check("B8 the starved-then-recovered stream matches the reference sample for "
        "sample",
        c.size_equal && c.identical_prefix);

  // The stall the task order warns about. The earlier form of this assertion
  // was a tautology -- `has_drainable_output() || samples == 0` is true either
  // way -- so it could never fail. What it has to show is that a starved
  // decoder still makes forward progress once it is given room, and the only
  // honest way to show that is to send more work and watch the output grow.
  const size_t before_more = pcm.s.size();
  d.output_capacity = UINT32_MAX;
  d.send_packet(cursor++);
  int progressed = 0;
  for (int i = 0; i < 8; i++) {
    uint32_t got = 0;
    if (!d.receive((uint8_t *)buf, &got))
      break;
    if (got == 0)
      break;
    pcm.append(buf, got);
    progressed += (int)got;
  }
  printf("  after starvation, a new packet produced %d samples (total %zu)\n",
         progressed, pcm.s.size());
  check("B9 a decoder that survived starvation still converts new input",
        progressed > 0);
}

// ---------------------------------------------------------------------------------------------------
// C. end of stream, against an independent reference
// ---------------------------------------------------------------------------------------------------
static void group_C() {
  printf("\n=== C. end-of-stream tail, against an independent reference ===\n");

  const int packets = 4;
  Aac d;
  if (!d.init(IN_RATE)) {
    failures++;
    return;
  }

  Pcm pcm;
  int16_t buf[1 << 16];
  uint32_t samples = 0;
  d.output_capacity = UINT32_MAX;

  for (int i = 0; i < packets; i++) {
    d.send_packet(i);
    d.receive((uint8_t *)buf, &samples);
    pcm.append(buf, samples);
  }
  const size_t before_eos = pcm.s.size();
  printf("  after %d packets, before EOS: %zu samples\n", packets, before_eos);

  // True EOS: no frame pending, no more packets. Drain until the resampler
  // stops giving.
  int eos_rounds = 0;
  uint32_t tail = 0;
  for (; eos_rounds < 64; eos_rounds++) {
    if (eos_rounds > 0 && !d.has_drainable_output())
      break;
    if (!d.receive((uint8_t *)buf, &samples))
      break;
    if (samples == 0)
      break;
    pcm.append(buf, samples);
    tail += samples;
  }
  printf("  EOS tail: %u samples in %d rounds\n", tail, eos_rounds);
  check("C1 the EOS drain delivers a tail", tail > 0);
  // The loop is bounded, so "terminated" is only meaningful as "it did not need
  // the whole budget". That still catches the failure mode the task order names
  // -- a nonzero delay keeping the drain alive -- because such a loop runs to
  // the cap rather than stopping at one or two rounds.
  check("C2 the EOS drain settles instead of running to the iteration cap",
        eos_rounds < 8);

  // After EOS, further drains must settle immediately despite a nonzero
  // swr_get_delay().
  int after_rounds = 0;
  uint32_t after_samples = 0;
  for (; after_rounds < 64; after_rounds++) {
    if (!d.has_drainable_output())
      break;
    if (!d.receive((uint8_t *)buf, &samples))
      break;
    if (samples == 0)
      break;
    after_samples += samples;
  }
  const int64_t residual = swr_get_delay(d.swr, OUT_RATE);
  printf("  post-EOS: %u samples in %d rounds, residual delay %lld\n",
         after_samples, after_rounds, (long long)residual);
  check("C3 the post-EOS drain delivers nothing further", after_samples == 0);
  check("C4 the post-EOS drain settles immediately rather than spinning",
        after_rounds <= 1);
  // The whole point: a nonzero residual coexists with a settled drain. That is
  // the state the old query could not express.
  check("C5 a nonzero residual delay does not keep the drain alive",
        residual > 0);

  // Compare against the independent reference, which flushes its own tail the
  // same way.
  uint32_t ref_total = 0;
  const std::vector<int16_t> ref =
      reference_pcm(packets, IN_RATE, OUT_RATE, {false, true}, &ref_total);
  printf("  reference with its tail flushed: %u samples\n", ref_total);
  const Cmp c = compare_pcm(pcm.s, ref, 0);
  printf("  compare: size_equal=%d common=%u max_diff=%u differing=%u\n",
         (int)c.size_equal, c.common, c.max_diff, c.differing);
  check("C6 the complete stream including the tail matches the reference "
        "sample for sample",
        c.size_equal && c.identical_prefix);
}

// ---------------------------------------------------------------------------------------------------
// D. regression: the non-converting pass-through
// ---------------------------------------------------------------------------------------------------
static void group_D() {
  printf("\n=== D. regression, non-converting pass-through ===\n");

  const int packets = 4;
  Aac d;
  d.out_sample_rate = IN_RATE;
  if (!d.init(IN_RATE)) {
    failures++;
    return;
  }

  Pcm pcm;
  int16_t buf[1 << 16];
  uint32_t samples = 0;
  d.output_capacity = UINT32_MAX;
  for (int i = 0; i < packets; i++) {
    d.send_packet(i);
    d.receive((uint8_t *)buf, &samples);
    pcm.append(buf, samples);
  }
  printf("  pass-through: %zu samples for %d x %d frames\n", pcm.s.size(),
         packets, IN_FRAMES);
  // The count is asserted as part of D2's comparison rather than on its own: a
  // sample-for-sample match against a reference that delivers exactly one
  // output frame per input frame already fixes the count, so a separate count
  // assertion would only be the same statement twice.
  check("D1 the pass-through reports no residual delay",
        swr_get_delay(d.swr, IN_RATE) == 0);

  uint32_t ref_total = 0;
  const std::vector<int16_t> ref =
      reference_pcm(packets, IN_RATE, IN_RATE, {false, false}, &ref_total);
  const Cmp c = compare_pcm(pcm.s, ref, 0);
  check("D2 the pass-through matches its reference sample for sample",
        c.size_equal && c.identical_prefix);

  // Both queries must agree here: the bug is specific to a converting context.
  Aac old_d;
  old_d.out_sample_rate = IN_RATE;
  old_d.use_fixed_query = false;
  if (!old_d.init(IN_RATE)) {
    failures++;
    return;
  }
  Pcm old_pcm;
  for (int i = 0; i < packets; i++) {
    old_d.send_packet(i);
    old_d.receive((uint8_t *)buf, &samples);
    old_pcm.append(buf, samples);
  }
  const Cmp oc = compare_pcm(old_pcm.s, pcm.s, 0);
  check("D3 both queries agree on the pass-through",
        oc.size_equal && oc.identical_prefix);
}

int main(void) {
  printf("=== AAC drain semantics, against the project's libswresample ===\n");
  const unsigned rtswr = swresample_version();
  printf("  compile-time libswresample %d.%d.%d\n", LIBSWRESAMPLE_VERSION_MAJOR,
         LIBSWRESAMPLE_VERSION_MINOR, LIBSWRESAMPLE_VERSION_MICRO);
  printf("  runtime    libswresample %d.%d.%d / libavutil %d.%d.%d\n",
         AV_VERSION_MAJOR(rtswr), AV_VERSION_MINOR(rtswr),
         AV_VERSION_MICRO(rtswr), AV_VERSION_MAJOR(avutil_version()),
         AV_VERSION_MINOR(avutil_version()),
         AV_VERSION_MICRO(avutil_version()));

  // The suite is worthless if it silently measured a different resampler.
  // Major, minor AND micro. Comparing only the first two would let a 5.3.101
  // runtime pass a check claiming that 5.3.100 is what runs -- exactly the
  // confusion this suite exists to rule out.
  check("the runtime libswresample matches the compile-time one exactly",
        AV_VERSION_MAJOR(rtswr) == LIBSWRESAMPLE_VERSION_MAJOR &&
            AV_VERSION_MINOR(rtswr) == LIBSWRESAMPLE_VERSION_MINOR &&
            AV_VERSION_MICRO(rtswr) == LIBSWRESAMPLE_VERSION_MICRO);
  check("the runtime libswresample is major 5, as the project links",
        AV_VERSION_MAJOR(rtswr) == 5);

  group_A();
  group_B();
  group_C();
  group_D();

  printf("\n%d assertions, %d failures\n", assertions, failures);
  printf("%s\n", failures ? "FAILED" : "OK");
  return failures ? 1 : 0;
}
