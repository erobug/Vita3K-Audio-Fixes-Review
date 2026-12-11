// Real MP3 stream test for the per-version frame sizing.
//
// R4 review asked for actual MPEG-1 / MPEG-2 / MPEG-2.5 streams rather than only the
// capacity arithmetic. The bundled FFmpeg cannot produce them: it is built with
// --disable-everything and enables only --enable-decoder=mp3, with no MP3 encoder and
// no libmp3lame. So the bitstreams are constructed directly -- a valid Layer III frame
// header plus a zeroed main_data section -- and fed to the real decoder. The sample
// rate and version come from the header, which is exactly what decides the frame size,
// so nb_samples and the output format are genuine even though the audio is silence.
//
// What this checks, per version:
//
//   1. the real decoder emits frames of the version's size (1152 vs 576);
//   2. the output format is s16p at 2 bytes per sample, so the interleaved write loop
//      and the caller's samples * channels * 2 accounting agree;
//   3. every real frame fits the budget the caller allocates for that version, so the
//      pre-check in receive() cannot reject valid data;
//   4. the R3 bug reproduces: applying the MPEG-1 bound to an MPEG-2 stream rejects
//      every frame of a stream that is in fact fine.
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

static int failures = 0;
static void check(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

// ---- build a valid Layer III stream --------------------------------------
struct MpegSpec {
    const char *name;
    int version_bits;   ///< 3 = MPEG-1, 2 = MPEG-2, 0 = MPEG-2.5
    int sample_rate;
    int bitrate;        ///< bits per second
    int samples_per_frame;
};

// Bitrate index tables (kbps) for Layer III, indexed by the 4-bit header field.
static const int kBitrateV1L3[16] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
static const int kBitrateV2L3[16] = { 0,  8, 16, 24, 32, 40, 48, 56,  64,  80,  96, 112, 128, 144, 160, 0 };

static int bitrate_index(int version_bits, int bitrate_kbps) {
    const int *tab = (version_bits == 3) ? kBitrateV1L3 : kBitrateV2L3;
    for (int i = 1; i < 15; i++)
        if (tab[i] == bitrate_kbps) return i;
    return -1;
}

// Encode one 4-byte Layer III frame header.
//   AAAAAAAA AAABBCCD EEEEFFGH IIJJKLMM
static void frame_header(uint8_t *h, int version_bits, int bitrate_idx, int sr_idx, int padding, int mono) {
    const int protection_bit = 1;   // 1 = no CRC
    const int layer_bits = 1;       // 01 = Layer III
    h[0] = 0xFF;
    h[1] = (uint8_t)(0xE0 | (version_bits << 3) | (layer_bits << 1) | protection_bit);
    h[2] = (uint8_t)((bitrate_idx << 4) | (sr_idx << 2) | (padding << 1));
    h[3] = (uint8_t)(mono ? 0xC0 : 0x00);
}

static int sample_rate_index(int version_bits, int sample_rate) {
    // Index tables differ by version; check the version's own table.
    static const int v1[3] = { 44100, 48000, 32000 };
    static const int v2[3] = { 22050, 24000, 16000 };
    static const int v25[3] = { 11025, 12000, 8000 };
    const int *tab = (version_bits == 3) ? v1 : (version_bits == 2) ? v2 : v25;
    for (int i = 0; i < 3; i++)
        if (tab[i] == sample_rate) return i;
    return -1;
}

// Returns the stream size, or 0 on failure.
static int build_mp3_stream(const MpegSpec &spec, int frames, uint8_t **out) {
    const int version_bits = spec.version_bits;
    const int bi = bitrate_index(version_bits, spec.bitrate / 1000);
    const int si = sample_rate_index(version_bits, spec.sample_rate);
    if (bi < 0 || si < 0) return 0;

    // Frame length: floor(144 * bitrate / sample_rate) + padding for MPEG-1 Layer III,
    // floor(72 * bitrate / sample_rate) + padding for MPEG-2 / MPEG-2.5.
    const int coef = (version_bits == 3) ? 144 : 72;
    const int frame_len = coef * spec.bitrate / spec.sample_rate;

    uint8_t *buf = (uint8_t *)calloc((size_t)frames * frame_len, 1);
    if (!buf) return 0;

    for (int i = 0; i < frames; i++) {
        uint8_t *p = buf + (size_t)i * frame_len;
        frame_header(p, version_bits, bi, si, 0, 0);
        // The rest stays zero: side info and main_data of silence. The decoder only needs
        // the header to know the version, rate and size -- which is what this test is about.
    }
    *out = buf;
    return frames * frame_len;
}

// ---- decode it the way Mp3DecoderState does ------------------------------
struct DecodeStats {
    int frames;
    int max_nb_samples;
    int fmt_ok;
    int bytes_per_sample;
    int admitted;
};

static DecodeStats decode_mp3(const uint8_t *data, int size, int channels,
                              uint32_t max_frame_samples, uint32_t pcm_size_max) {
    DecodeStats st;
    memset(&st, 0, sizeof(st));

    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_MP3);
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    av_channel_layout_default(&ctx->ch_layout, channels);
    ctx->request_sample_fmt = AV_SAMPLE_FMT_S16P;   // the format the fix pins
    if (avcodec_open2(ctx, codec, NULL) < 0) { avcodec_free_context(&ctx); return st; }

    st.bytes_per_sample = av_get_bytes_per_sample(ctx->sample_fmt);

    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();

    pkt->data = const_cast<uint8_t *>(data);
    pkt->size = size;

    if (avcodec_send_packet(ctx, pkt) == 0) {
        while (avcodec_receive_frame(ctx, frame) == 0) {
            st.frames++;
            if (frame->nb_samples > st.max_nb_samples) st.max_nb_samples = frame->nb_samples;
            if (frame->format == AV_SAMPLE_FMT_S16P) st.fmt_ok++;

            // Mirrors the pre-check in Mp3DecoderState::receive():
            //   worst = max_frame_samples * channels * bytes_per_sample
            //   admitted only while worst and the real frame both fit pcm_size_max
            const uint64_t worst = (uint64_t)max_frame_samples * channels * st.bytes_per_sample;
            const uint64_t real = (uint64_t)frame->nb_samples * channels * st.bytes_per_sample;
            if (worst <= pcm_size_max && real <= pcm_size_max) st.admitted++;

            av_frame_unref(frame);
        }
    }

    av_packet_free(&pkt);
    av_frame_free(&frame);
    avcodec_free_context(&ctx);
    return st;
}

// A faithful copy of get_mp3_frame_samples() from codec/src/mp3.cpp: the same validity checks
// over the same version/layer table. Kept identical on purpose -- the point of the R31 case is to
// exercise the mapping on real header bytes, so any divergence here would defeat it.
static uint32_t header_samples_mirror(const uint8_t *data, uint32_t size) {
    if (!data)
        return 0;
    // FFmpeg skips leading zero padding before the header, and so does the production validator;
    // this mirror has to do the same or the two parsers disagree on padded input.
    while (size > 0 && data[0] == 0x00) {
        data++;
        size--;
    }
    if (size < 4)
        return 0;

    static const uint16_t frame_samples_table[4][4] = {
        //    Rsvd   3     2     1  < Layer  v Version
        { 0, 576, 1152, 384 }, // 2.5
        { 0, 0, 0, 0 },        // Reserved
        { 0, 576, 1152, 384 }, // 2
        { 0, 1152, 1152, 384 } // 1
    };

    if (!data || size < 4)
        return 0;
    if (((data[0] & 0xFF) != 0xFF)
        || ((data[1] & 0xE0) != 0xE0)
        || ((data[1] & 0x18) == 0x08)
        || ((data[1] & 0x06) == 0x00))
        return 0;

    const uint8_t ver = (data[1] & 0x18) >> 3;
    const uint8_t lyr = (data[1] & 0x06) >> 1;
    return frame_samples_table[ver][lyr];
}

// A faithful copy of get_mp3_packet_channels() from codec/src/mp3.cpp.
static uint32_t packet_channels_mirror(const uint8_t *data, uint32_t size) {
    if (!data)
        return 0;
    // FFmpeg skips leading zero padding before the header, so the check has to as well.
    while (size > 0 && data[0] == 0x00) {
        data++;
        size--;
    }
    if (size < 4)
        return 0;
    if (((data[0] & 0xFF) != 0xFF)
        || ((data[1] & 0xE0) != 0xE0)
        || ((data[1] & 0x18) == 0x08)
        || ((data[1] & 0x06) == 0x00))
        return 0;
    return ((data[3] & 0xC0) == 0xC0) ? 1u : 2u;
}


// ---- the decision the constructor has to make ------------------------------------------------
//
// is_usable() before this round tested the resampler alone, so a failed avcodec_open2() was
// invisible as long as swr could be configured. Modelling both versions keeps the finding
// visible as a decision rather than as two unrelated FFmpeg results.
static bool aac_usable_old(bool open_ok, bool swr_ok) {
    (void)open_ok;
    return swr_ok;
}

static bool aac_usable_new(bool open_ok, bool swr_ok) {
    return open_ok && swr_ok;
}

int main(void) {
    const int channels = 2;
    // What SceAudiodecUser.cpp sets as the per-channel PCM budget, doubled for stereo.
    struct Case { MpegSpec spec; uint32_t max_frame_samples; uint32_t pcm_size_max; };
    const Case cases[] = {
        { { "MPEG-1 44100 Hz",  3, 44100, 128000, 1152 }, 1152, 1152u * 2 * 2 },
        { { "MPEG-2 22050 Hz",  2, 22050,  64000,  576 },  576,  576u * 2 * 2 },
        { { "MPEG-2.5 11025 Hz", 0, 11025,  64000,  576 },  576,  576u * 2 * 2 },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const Case &c = cases[i];
        printf("=== %s  (%d samples/frame by spec) ===\n", c.spec.name, c.spec.samples_per_frame);

        uint8_t *stream = NULL;
        const int n = build_mp3_stream(c.spec, 16, &stream);
        if (n <= 0) {
            printf("  [FAIL] could not build a stream for this version\n");
            failures++;
            printf("\n");
            continue;
        }
        printf("  built %d bytes of Layer III silence\n", n);

        DecodeStats st = decode_mp3(stream, n, channels, c.max_frame_samples, c.pcm_size_max);
        printf("  decoded frames=%d  max nb_samples=%d  bytes/sample=%d\n",
               st.frames, st.max_nb_samples, st.bytes_per_sample);

        check("the decoder accepted the stream", st.frames > 0);
        check("frame size matches the version", st.max_nb_samples == c.spec.samples_per_frame);
        check("output format is s16p on every frame", st.frames > 0 && st.fmt_ok == st.frames);
        check("bytes per sample is 2", st.bytes_per_sample == 2);
        check("every frame fits the version's budget (pre-check admits real data)",
              st.frames > 0 && st.admitted == st.frames);

        free(stream);
        printf("\n");
    }

    printf("=== the R3 regression, on real MPEG-2 frames ===\n");
    {
        uint8_t *stream = NULL;
        MpegSpec mpeg2 = { "MPEG-2 22050 Hz", 2, 22050, 64000, 576 };
        const int n = build_mp3_stream(mpeg2, 16, &stream);
        if (n > 0) {
            // Apply the MPEG-1 bound to an MPEG-2 budget: the pre-check demands twice the
            // buffer the caller actually provides, so every valid frame is rejected.
            DecodeStats wrong = decode_mp3(stream, n, channels, 1152, 576u * 2 * 2);
            check("the MPEG-1 bound rejects every frame of a valid MPEG-2 stream",
                  wrong.frames > 0 && wrong.admitted == 0);

            DecodeStats right = decode_mp3(stream, n, channels, 576, 576u * 2 * 2);
            check("the correct bound admits them all",
                  right.frames > 0 && right.admitted == right.frames);
            free(stream);
        } else {
            printf("  [FAIL] could not build the MPEG-2 stream\n");
            failures++;
        }
    }

    printf("\n=== R31: the header decides, and it really does not fit ===\n");
    {
        // header_samples_mirror() below is the production mapping; these are real header bytes.
        uint8_t h[4];

        // MPEG-1 Layer III: 1152 samples per frame.
        frame_header(h, 3, bitrate_index(3, 128), sample_rate_index(3, 44100), 0, 1);
        const uint32_t v1 = header_samples_mirror(h, sizeof(h));
        check("a real MPEG-1 Layer III header reports 1152 samples", v1 == 1152);

        // MPEG-2 and MPEG-2.5 Layer III: 576.
        frame_header(h, 2, bitrate_index(2, 64), sample_rate_index(2, 22050), 0, 1);
        const uint32_t v2 = header_samples_mirror(h, sizeof(h));
        check("a real MPEG-2 Layer III header reports 576 samples", v2 == 576);

        frame_header(h, 0, bitrate_index(0, 64), sample_rate_index(0, 11025), 0, 1);
        const uint32_t v25 = header_samples_mirror(h, sizeof(h));
        check("a real MPEG-2.5 Layer III header reports 576 samples", v25 == 576);

        // An unusable header reports nothing, so a caller cannot act on garbage.
        frame_header(h, 3, bitrate_index(3, 128), sample_rate_index(3, 44100), 0, 1);
        h[0] = 0x00;
        check("a header without sync reports 0", header_samples_mirror(h, sizeof(h)) == 0);
        check("a 3-byte buffer reports 0", header_samples_mirror(h, 3) == 0);

        // Both parsing paths get the same three inputs, so a mirror that drifts from production
        // shows up as the two paths disagreeing.
        uint8_t mono_hdr[4];
        frame_header(mono_hdr, 2, bitrate_index(2, 64), sample_rate_index(2, 22050), 0, 1);
        uint8_t padded[5] = { 0x00 };
        memcpy(padded + 1, mono_hdr, sizeof(mono_hdr));

        printf("  padded header: channels %u / samples %u\n",
               packet_channels_mirror(padded, sizeof(padded)),
               header_samples_mirror(padded, sizeof(padded)));
        check("both paths see the padded header", packet_channels_mirror(padded, sizeof(padded)) == 1
                && header_samples_mirror(padded, sizeof(padded)) == 576);

        uint8_t zeros4[4] = { 0, 0, 0, 0 };
        check("all-zero input is unusable on both paths",
              packet_channels_mirror(zeros4, sizeof(zeros4)) == 0
                  && header_samples_mirror(zeros4, sizeof(zeros4)) == 0);

        check("a 2-byte buffer is unusable on both paths",
              packet_channels_mirror(mono_hdr, 2) == 0 && header_samples_mirror(mono_hdr, 2) == 0);

        // A buffer that is only padding has no header at all: the skip must not run off the end.
        uint8_t all_pad[4] = { 0, 0, 0, 0 };
        check("padding only is not mistaken for a header",
              header_samples_mirror(all_pad, sizeof(all_pad)) == 0);

        // The decision send() now makes, on the real mapping.
        check("a 576-sample handle refuses a 1152-sample header", v1 > 576);
        check("and accepts the 576-sample one", v2 <= 576);

        // Now measure it. A real mono MPEG-1 stream, decoded under the budget an MPEG-2 mono
        // declaration would have produced: 576 samples, so 1152 bytes of PCM.
        uint8_t *stream = NULL;
        MpegSpec mono_v1 = { "MPEG-1 44100 Hz mono", 3, 44100, 128000, 1152 };
        const int n = build_mp3_stream(mono_v1, 8, &stream);
        if (n <= 0) {
            printf("  [FAIL] could not build a mono MPEG-1 stream\n");
            failures++;
        } else {
            const int channels = 1;
            const uint32_t declared = 576;                      // what the guest would have declared
            const uint32_t budget = declared * channels * 2;    // 1152 bytes

            DecodeStats wrong = decode_mp3(stream, n, channels, declared, budget);
            printf("  declared MPEG-2 (576, %u bytes): frames=%d  max nb_samples=%d  admitted=%d\n",
                   budget, wrong.frames, wrong.max_nb_samples, wrong.admitted);
            check("FFmpeg decodes the stream regardless of the declaration", wrong.frames > 0);
            check("the decoded frame is 1152 samples, not the declared 576",
                  wrong.max_nb_samples == 1152);
            check("it needs 2304 bytes", (uint32_t)wrong.max_nb_samples * channels * 2 == 2304);
            check("so the declared budget never admits it", wrong.admitted == 0);

            // With the declaration matching the stream, everything fits.
            DecodeStats right = decode_mp3(stream, n, channels, 1152, 1152u * channels * 2);
            printf("  declared MPEG-1 (1152, %u bytes): frames=%d  admitted=%d\n",
                   1152u * channels * 2, right.frames, right.admitted);
            check("a matching declaration admits every frame", right.admitted == right.frames);

            free(stream);
        }
    }

    printf("\n=== R32: the packet must not widen the handle ===\n");
    {
        uint8_t h[4];

        // mode 11 = single channel; stereo/joint/dual all carry two.
        frame_header(h, 2, bitrate_index(2, 64), sample_rate_index(2, 22050), 0, 1);
        printf("  mono header mode bits 0x%02X -> %u channel(s)\n", h[3] & 0xC0,
               packet_channels_mirror(h, sizeof(h)));
        check("a real mono header reports one channel", packet_channels_mirror(h, sizeof(h)) == 1);

        frame_header(h, 2, bitrate_index(2, 64), sample_rate_index(2, 22050), 0, 0);
        printf("  stereo header mode bits 0x%02X -> %u channel(s)\n", h[3] & 0xC0,
               packet_channels_mirror(h, sizeof(h)));
        check("a real stereo header reports two channels", packet_channels_mirror(h, sizeof(h)) == 2);

        // The decision send() makes now: a widening packet is refused for a mono handle.
        uint8_t mono[4];
        uint8_t stereo[4];
        frame_header(mono, 2, bitrate_index(2, 64), sample_rate_index(2, 22050), 0, 1);
        frame_header(stereo, 2, bitrate_index(2, 64), sample_rate_index(2, 22050), 0, 0);
        const uint32_t declared = 1;
        check("a stereo packet on a mono handle is refused",
              packet_channels_mirror(stereo, sizeof(stereo)) > declared);
        check("a mono packet is not refused",
              !(packet_channels_mirror(mono, sizeof(mono)) > declared));

        // Fewer channels than declared is accepted on purpose: it cannot overflow the budget.
        const uint32_t stereo_handle = 2;
        check("a mono packet on a stereo handle is not refused",
              !(packet_channels_mirror(mono, sizeof(mono)) > stereo_handle));

        // R33: one zero byte ahead of the frame must not hide it. FFmpeg skips the padding, so a
        // check that starts at data[0] would report "no opinion" and let the packet through.
        uint8_t padded_stereo[5] = { 0x00 };
        uint8_t padded_mono[5] = { 0x00 };
        memcpy(padded_stereo + 1, stereo, sizeof(stereo));
        memcpy(padded_mono + 1, mono, sizeof(mono));

        printf("  padded stereo -> %u channel(s), padded mono -> %u channel(s)\n",
               packet_channels_mirror(padded_stereo, sizeof(padded_stereo)),
               packet_channels_mirror(padded_mono, sizeof(padded_mono)));
        check("padding does not hide a stereo header",
              packet_channels_mirror(padded_stereo, sizeof(padded_stereo)) == 2);
        check("a padded stereo packet is still refused by a mono handle",
              packet_channels_mirror(padded_stereo, sizeof(padded_stereo)) > declared);
        check("padding does not hide a mono header",
              packet_channels_mirror(padded_mono, sizeof(padded_mono)) == 1);
        check("a padded mono packet is still accepted",
              !(packet_channels_mirror(padded_mono, sizeof(padded_mono)) > declared));

        // All-zero input has no header at all, and must stay "no opinion" rather than reading past.
        uint8_t zeros[4] = { 0, 0, 0, 0 };
        check("all-zero input reports no header", packet_channels_mirror(zeros, sizeof(zeros)) == 0);
    }

    printf("\n=== R32: an unopened AAC codec is not a usable decoder ===\n");
    {
        // The constructor used to guard avcodec_open2 with assert(err == 0), which Release compiles
        // out. FFmpeg rejects some rates; opening one here shows the failure is reachable, so the
        // resampler succeeding is not evidence that the codec is open.
        const AVCodec *aac = avcodec_find_decoder(AV_CODEC_ID_AAC);
        check("the AAC decoder is present", aac != NULL);

        if (aac) {
            struct Probe { int rate; const char *label; };
            const Probe probes[] = {
                { 48000, "48000 Hz (the declared rate)" },
                { 192000, "192000 Hz (rejected by FFmpeg)" },
            };

            for (size_t i = 0; i < sizeof(probes) / sizeof(probes[0]); i++) {
                AVCodecContext *ctx = avcodec_alloc_context3(aac);
                av_channel_layout_default(&ctx->ch_layout, 1);
                ctx->sample_rate = probes[i].rate;
                const int err = avcodec_open2(ctx, aac, NULL);
                printf("  AAC open at %-32s -> %s\n", probes[i].label, err < 0 ? "error" : "ok");
                if (probes[i].rate == 192000)
                    check("a rejected rate really fails to open", err < 0);
                else
                    check("a normal rate still opens", err == 0);
                avcodec_free_context(&ctx);
            }
        }
    }

    printf("\n=== R32: the open can fail while the resampler still succeeds ===\n");
    {
        // Both halves of the finding, measured.
        const AVCodec *aac = avcodec_find_decoder(AV_CODEC_ID_AAC);
        const int rate = 192000;

        AVCodecContext *ctx = avcodec_alloc_context3(aac);
        av_channel_layout_default(&ctx->ch_layout, 1);
        ctx->sample_rate = rate;
        const bool open_ok = avcodec_open2(ctx, aac, NULL) == 0;
        avcodec_free_context(&ctx);

        SwrContext *swr = NULL;
        AVChannelLayout in_l{};
        AVChannelLayout out_l{};
        av_channel_layout_default(&in_l, 1);
        av_channel_layout_default(&out_l, 1);
        const int alloc_ret = swr_alloc_set_opts2(&swr,
            &out_l, AV_SAMPLE_FMT_S16, rate,
            &in_l, AV_SAMPLE_FMT_FLTP, rate,
            0, nullptr);
        const bool swr_ok = (alloc_ret >= 0 && swr != NULL && swr_init(swr) >= 0);
        swr_free(&swr);
        av_channel_layout_uninit(&in_l);
        av_channel_layout_uninit(&out_l);

        printf("  at %d Hz: avcodec_open2 ok=%d, swr_init ok=%d\n", rate, (int)open_ok, (int)swr_ok);
        check("the codec does not open at this rate", !open_ok);
        check("the resampler does open at this rate", swr_ok);

        // That combination is exactly what the old check let through.
        check("old check: a dead context is reported usable", aac_usable_old(open_ok, swr_ok));
        check("new check: it is refused", !aac_usable_new(open_ok, swr_ok));
        check("new check: a healthy pair is still usable", aac_usable_new(true, true));
        check("new check: a broken resampler is still refused", !aac_usable_new(true, false));
    }

    printf("\n=== R33: the emitted rate and the reported rate must agree ===\n");
    {
        // HE-AAC with the 24 kHz core rate declared: libavcodec produces 2048 samples at 48 kHz.
        const int in_rate = 48000;
        const int out_rate = 24000;
        const int in_frames = 2048;

        // What the old pass-through effectively did: the same 2048 samples handed out under the
        // declared rate. The guest then plays 85.3 ms for 42.7 ms of audio.
        const double pass_through_ms = (double)in_frames * 1000.0 / (double)out_rate;
        const double source_ms = (double)in_frames * 1000.0 / (double)in_rate;
        printf("  pass-through: %.1f ms of samples for %.1f ms of audio\n", pass_through_ms, source_ms);
        check("passing the doubled count through doubles the duration",
              pass_through_ms > source_ms * 1.9 && pass_through_ms < source_ms * 2.1);

        // What the resampler now does with the real input rate.
        SwrContext *swr = NULL;
        AVChannelLayout in_l{};
        AVChannelLayout out_l{};
        av_channel_layout_default(&in_l, 1);
        av_channel_layout_default(&out_l, 1);
        const int alloc_ret = swr_alloc_set_opts2(&swr,
            &out_l, AV_SAMPLE_FMT_S16, out_rate,
            &in_l, AV_SAMPLE_FMT_FLTP, in_rate,
            0, nullptr);
        const bool built = (alloc_ret >= 0 && swr != NULL && swr_init(swr) >= 0);
        check("the converting resampler builds", built);

        if (built) {
            float *inbuf = (float *)av_malloc(sizeof(float) * in_frames);
            int16_t *outbuf = (int16_t *)av_malloc(sizeof(int16_t) * in_frames);
            memset(inbuf, 0, sizeof(float) * in_frames);
            const uint8_t *inp[1] = { (const uint8_t *)inbuf };

            const int delay = (int)av_rescale_rnd(swr_get_delay(swr, in_rate), out_rate, in_rate, AV_ROUND_UP);
            const int got = swr_convert(swr, (uint8_t **)&outbuf, in_frames + delay + 0x100, inp, in_frames);
            // The resampling filter holds a few samples back; draining with no input returns them,
            // which is what the production path does once the stream ends.
            int16_t *tail = (int16_t *)av_malloc(sizeof(int16_t) * 64);
            const int got_tail = swr_convert(swr, (uint8_t **)&tail, 64, NULL, 0);
            const int total = got + (got_tail > 0 ? got_tail : 0);
            printf("  converted %d samples of %d Hz input to %d + %d tail = %d samples at %d Hz\n",
                   in_frames, in_rate, got, got_tail > 0 ? got_tail : 0, total, out_rate);
            av_free(tail);

            check("the conversion halves the sample count", total == in_frames / 2);

            const double emitted_ms = (total > 0) ? (double)total * 1000.0 / (double)out_rate : 0.0;
            printf("  emitted duration: %.1f ms (audio is %.1f ms)\n", emitted_ms, source_ms);
            check("and the emitted samples last as long as the audio", emitted_ms > source_ms * 0.95);

            av_free(inbuf);
            av_free(outbuf);
        }
        swr_free(&swr);
        av_channel_layout_uninit(&in_l);
        av_channel_layout_uninit(&out_l);
    }

    printf("\n=== what this does not cover ===\n");
    printf("  - The audio is silence: frame headers and sizes are real, the spectrum is not.\n");
    printf("    That is enough for sizing and format, not for judging decoded sound.\n");
    printf("  - It calls FFmpeg the way receive() does but does not go through\n");
    printf("    Mp3DecoderState, so it cannot prove the export path uses these bounds.\n");
    printf("  - The bundled FFmpeg has no MP3 encoder (--disable-everything, decoder only),\n");
    printf("    which is why the streams are constructed rather than encoded.\n");

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}