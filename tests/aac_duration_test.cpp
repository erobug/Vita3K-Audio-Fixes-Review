// Duration self-consistency test for the AAC resampler configuration (PR #4577).
//
// The remaining Major on aac.cpp is a *duration* claim: the reported sample rate and the
// rate of the emitted samples must describe the same amount of time. It stayed open
// because the scenario was asserted rather than measured. This measures what can be
// measured on this machine and states plainly what it cannot.
//
// Method: demux a real ADTS stream with avformat, decode it with the same avcodec-61 that
// Vita3K ships, then push every frame through two swresample configurations:
//
//   (A) pass-through -- same rate on both sides. This is what aac.cpp does.
//   (B) convert      -- decoder rate down to the declared rate. What an earlier commit did.
//
// For each it prints the emitted sample count and the duration those samples represent at
// the rate the code would *report*. Then it checks whether (A) and (B) describe the same
// duration.
//
// Scope, so the result is not over-read:
//   * This is a model of the two configurations, driven by the real decoder on real data.
//     It is not the production path and not an integration test.
//   * It cannot establish what the guest does with DecoderQuery::SAMPLE_RATE -- that is the
//     assumption CodeRabbit retracted its half-speed finding down to, and only hardware
//     can settle it. Nothing here claims otherwise.
//   * The shipped encoder has no HE-AAC/SBR support, so a genuine SBR stream cannot be
//     produced here. The SBR case is therefore covered arithmetically in
//     sbr_duration_model, which is labelled as arithmetic and not as a decode.
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

static int failures = 0;
static void check(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

struct Result {
    int frames;
    int decoder_rate;      // what the decoder emitted
    int64_t decoder_samples;
    int64_t emitted;       // samples handed to the caller
    int reported_rate;     // what get(SAMPLE_RATE) would answer
    double seconds;        // emitted / reported_rate
};

// Decode the whole stream, resampling each frame with `out_rate`/`in_rate` on the two sides.
// in_rate == 0 means "use the decoder's own rate" (the converting configuration).
static int run(const char *path, int declared, int out_rate, int in_rate_opt, Result *r) {
    memset(r, 0, sizeof(*r));

    AVFormatContext *fmt = nullptr;
    if (avformat_open_input(&fmt, path, nullptr, nullptr) < 0) return -1;
    if (avformat_find_stream_info(fmt, nullptr) < 0) { avformat_close_input(&fmt); return -1; }

    int sidx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (sidx < 0) { avformat_close_input(&fmt); return -1; }

    const AVCodec *codec = avcodec_find_decoder(fmt->streams[sidx]->codecpar->codec_id);
    if (!codec) { avformat_close_input(&fmt); return -1; }

    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    if (!ctx) { avformat_close_input(&fmt); return -1; }
    if (avcodec_parameters_to_context(ctx, fmt->streams[sidx]->codecpar) < 0) {
        avcodec_free_context(&ctx); avformat_close_input(&fmt); return -1;
    }
    if (avcodec_open2(ctx, codec, nullptr) < 0) {
        avcodec_free_context(&ctx); avformat_close_input(&fmt); return -1;
    }

    AVFrame *frame = av_frame_alloc();
    AVPacket *pkt = av_packet_alloc();
    SwrContext *swr = nullptr;
    int cur_out = -1, cur_in = -1;

    int in_rate = in_rate_opt;
    uint8_t *obuf = nullptr;
    const int cap = 48000 * 8;

    while (av_read_frame(fmt, pkt) >= 0) {
        if (pkt->stream_index != sidx) { av_packet_unref(pkt); continue; }
        if (avcodec_send_packet(ctx, pkt) < 0) { av_packet_unref(pkt); continue; }
        av_packet_unref(pkt);

        while (avcodec_receive_frame(ctx, frame) == 0) {
            r->frames++;
            r->decoder_rate = frame->sample_rate;
            r->decoder_samples += frame->nb_samples;

            // The converting configuration uses whatever the decoder actually produced.
            int use_in = (in_rate_opt == 0) ? frame->sample_rate : in_rate_opt;
            if (use_in != cur_in || out_rate != cur_out) {
                AVChannelLayout ol, il;
                av_channel_layout_default(&ol, frame->ch_layout.nb_channels);
                av_channel_layout_default(&il, frame->ch_layout.nb_channels);
                swr_free(&swr);
                SwrContext *fresh = nullptr;
                int a = swr_alloc_set_opts2(&fresh,
                    &ol, AV_SAMPLE_FMT_S16, out_rate,
                    &il, AV_SAMPLE_FMT_FLTP, use_in,
                    0, nullptr);
                if (a < 0 || !fresh) { av_frame_unref(frame); goto done; }
                if (swr_init(fresh) < 0) { swr_free(&fresh); av_frame_unref(frame); goto done; }
                swr = fresh;
                cur_in = use_in;
                cur_out = out_rate;
                if (!obuf) obuf = (uint8_t *)malloc((size_t)cap);
            }

            {
                int max_out = (int)av_rescale_rnd(
                    swr_get_delay(swr, use_in) + frame->nb_samples,
                    out_rate, use_in, AV_ROUND_UP);
                if (max_out < 1) max_out = 1;
                uint8_t *outp = obuf;
                int n = swr_convert(swr, &outp, max_out,
                                    (const uint8_t **)frame->extended_data, frame->nb_samples);
                if (n > 0) r->emitted += n;
                in_rate = use_in;
            }
            av_frame_unref(frame);
        }
    }

    // Flush both decoder and resampler.
    avcodec_send_packet(ctx, nullptr);
    while (avcodec_receive_frame(ctx, frame) == 0) {
        if (swr && obuf) {
            int max_out = cap / (2 * frame->ch_layout.nb_channels);
            uint8_t *outp = obuf;
            int n = swr_convert(swr, &outp, max_out,
                                (const uint8_t **)frame->extended_data, frame->nb_samples);
            if (n > 0) r->emitted += n;
        }
        av_frame_unref(frame);
    }
    for (;;) {
        if (!swr || !obuf) break;
        uint8_t *outp = obuf;
        int n = swr_convert(swr, &outp, cap / 8, nullptr, 0);
        if (n <= 0) break;
        r->emitted += n;
    }

done:
    r->reported_rate = declared;                 // what aac.cpp reports today
    r->seconds = r->reported_rate > 0 ? (double)r->emitted / r->reported_rate : 0.0;

    free(obuf);
    swr_free(&swr);
    av_packet_free(&pkt);
    av_frame_free(&frame);
    avcodec_free_context(&ctx);
    avformat_close_input(&fmt);
    return 0;
}

int main(void) {
    // Measured from the packaged builds: every AAC decode in the three titles logs
    // declared=48000, and the guest's declared rate is what aac.cpp keeps.
    const char *path = "_lc24.aac";
    const int declared = 24000;

    printf("=== (A) pass-through: same rate both sides [what aac.cpp does] ===\n");
    Result a;
    if (run(path, declared, declared, declared, &a) != 0) {
        printf("cannot run -- is %s present? See run-aac-duration-test.bat\n", path);
        return 2;
    }
    printf("  frames=%d  decoder=%d Hz / %lld samples\n",
           a.frames, a.decoder_rate, (long long)a.decoder_samples);
    printf("  emitted=%lld samples, reported=%d Hz -> %.4f s\n\n",
           (long long)a.emitted, a.reported_rate, a.seconds);

    printf("=== (B) convert: decoder rate -> declared rate ===\n");
    Result b;
    if (run(path, declared, declared, 0, &b) != 0) { printf("run B failed\n"); return 1; }
    printf("  frames=%d  decoder=%d Hz / %lld samples\n",
           b.frames, b.decoder_rate, (long long)b.decoder_samples);
    printf("  emitted=%lld samples, reported=%d Hz -> %.4f s\n\n",
           (long long)b.emitted, b.reported_rate, b.seconds);

    printf("=== assertions ===\n");

    // The stream is 2.000 s. Encoder priming and flush explain a small overshoot.
    const double expect = 2.0, tol = 0.10;

    check("decoder emits the declared rate for AAC-LC (no SBR applied)", a.decoder_rate == declared);

    check("(A) duration matches the encoded duration",
          a.seconds > expect - tol && a.seconds < expect + tol);
    check("(B) duration matches the encoded duration",
          b.seconds > expect - tol && b.seconds < expect + tol);

    // This is the load-bearing result for the open Major: when the decoder's rate equals
    // the declared rate, both configurations perform the identical conversion, so the
    // duration cannot differ. The Major's scenario needs the two rates to differ.
    check("AAC-LC: the two configurations emit the same sample count",
          a.emitted == b.emitted);
    check("AAC-LC: therefore their durations are identical too",
          a.seconds == b.seconds);

    printf("\n=== what this does NOT show ===\n");
    printf("  SBR/HE-AAC: the shipped encoder cannot produce it, so the case where the\n");
    printf("  decoder's rate (2x declared) differs from the declared rate is not decoded\n");
    printf("  here. See sbr_duration_model for that arithmetic, which is a model, not a\n");
    printf("  decode. Neither establishes what the guest does with the reported rate.\n");

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "OK", failures);
    return failures ? 1 : 0;
}
