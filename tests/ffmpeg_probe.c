#include <stdio.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>

int main(void) {
    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_MP3);
    if (!codec) { printf("no mp3 decoder\n"); return 1; }

    printf("decoder: %s\n", codec->name);
    printf("supported sample_fmts:");
    if (codec->sample_fmts) {
        for (int i = 0; codec->sample_fmts[i] != AV_SAMPLE_FMT_NONE; i++)
            printf(" %s", av_get_sample_fmt_name(codec->sample_fmts[i]));
    }
    printf("\n");

    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    if (!ctx) { printf("no ctx\n"); return 1; }

    av_channel_layout_default(&ctx->ch_layout, 2);

    printf("before open: sample_fmt = %s\n", av_get_sample_fmt_name(ctx->sample_fmt));

    int err = avcodec_open2(ctx, codec, NULL);
    if (err < 0) { printf("open failed %d\n", err); return 1; }

    printf("after  open: sample_fmt = %s  (bytes/sample = %d)\n",
        av_get_sample_fmt_name(ctx->sample_fmt),
        av_get_bytes_per_sample(ctx->sample_fmt));
    printf("planar = %d\n", av_sample_fmt_is_planar(ctx->sample_fmt));

    avcodec_free_context(&ctx);
    return 0;
}