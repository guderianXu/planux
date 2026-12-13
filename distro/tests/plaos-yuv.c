// Optional real-producer smoke test. Never transfer hardware frames to CPU memory.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <drm_fourcc.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext_drm.h>
#include <libavutil/time.h>
#include <wayland-client.h>
#include "linux-dmabuf.h"
#include "xdg-shell.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d failed: %s\n", __LINE__, #x); exit(1); } } while (0)
struct layout {
    uint32_t format, pitch[4], offset[4];
    uint64_t modifier;
    int fd[4], count;
};

// FFmpeg drivers export either one composite layer or two component layers.
static int describe(const AVDRMFrameDescriptor *d, int w, int h, struct layout *out)
{
    if (d->nb_objects < 1 || d->nb_objects > AV_DRM_MAX_PLANES ||
        w <= 0 || h <= 0 || ((w | h) & 1) || w > 16384 || h > 16384 ||
        (int64_t)w*h > 67108864) return 0;
    const AVDRMLayerDescriptor *a = d->layers, *b = a + 1;
    if (d->nb_layers == 1 && a->nb_planes >= 2 && a->nb_planes <= 4 &&
        (a->format == DRM_FORMAT_NV12 || a->format == DRM_FORMAT_P010))
        out->format = a->format;
    else if (d->nb_layers == 2 && a->nb_planes == b->nb_planes &&
             (a->nb_planes == 1 || a->nb_planes == 2)) {
        if (a->format == DRM_FORMAT_R8 && b->format == DRM_FORMAT_GR88) out->format = DRM_FORMAT_NV12;
        else if (a->format == DRM_FORMAT_R16 && b->format == DRM_FORMAT_GR1616) out->format = DRM_FORMAT_P010;
        else return 0;
    } else return 0;
    const int bytes = out->format == DRM_FORMAT_NV12 ? 1 : 2;
    out->count = d->nb_layers * a->nb_planes;
    uint64_t end[2]={0};
    for (int i=0; i<out->count; ++i) {
        // VA_EXPORT_SURFACE_SEPARATE_LAYERS groups each CCS plane with
        // its component. DRM expects Y, UV, Y-CCS, UV-CCS instead.
        const AVDRMPlaneDescriptor *p = d->nb_layers == 2
            ? &d->layers[i%2].planes[i/2] : &a->planes[i];
        if (p->object_index < 0 || p->object_index >= d->nb_objects ||
            p->pitch <= 0 || p->pitch > UINT32_MAX || p->offset < 0 || p->offset > UINT32_MAX) return 0;
        const AVDRMObjectDescriptor *obj = &d->objects[p->object_index];
        if (!i) out->modifier = obj->format_modifier;
        if (d->nb_layers == 2 && out->count == 4 &&
            out->modifier != I915_FORMAT_MOD_Y_TILED_GEN12_MC_CCS
#ifdef I915_FORMAT_MOD_4_TILED_MTL_MC_CCS
            && out->modifier != I915_FORMAT_MOD_4_TILED_MTL_MC_CCS
#endif
            ) return 0;
        if (obj->fd < 0 || obj->format_modifier == DRM_FORMAT_MOD_INVALID ||
            obj->format_modifier != out->modifier || (uint64_t)p->offset >= obj->size) return 0;
        if (out->modifier == DRM_FORMAT_MOD_LINEAR) {
            if (out->count != 2 || p->pitch < w*bytes || (p->pitch | p->offset) % (bytes << i)) return 0;
            end[i] = p->offset + (uint64_t)p->pitch * (h >> i);
            if (end[i] > obj->size || end[i] > UINT32_MAX) return 0;
        } else {
            if (p->object_index != a->planes[0].object_index) return 0;
            for (int j=0; j<i; ++j) if (out->offset[j] == p->offset) return 0;
        }
        out->fd[i] = obj->fd;
        out->pitch[i] = p->pitch;
        out->offset[i] = p->offset;
    }
    return out->modifier || out->fd[0] != out->fd[1] || end[0] <= out->offset[1] || end[1] <= out->offset[0];
}

static struct wl_display *display;
static struct wl_compositor *compositor;
static struct xdg_wm_base *shell;
static struct zwp_linux_dmabuf_v1 *dmabuf;
static struct wl_surface *surface;
static int configured, closed, ready, submitted, released;
static struct offer { uint32_t format; uint64_t modifier; } *offers;
static size_t offer_count;
static int supported(uint32_t fmt, uint64_t mod)
{
    for (size_t i=0; i<offer_count; ++i)
        if (offers[i].format == fmt && offers[i].modifier == mod) return 1;
    return 0;
}
static void modifier(void *data, struct zwp_linux_dmabuf_v1 *d, uint32_t fmt, uint32_t hi, uint32_t lo)
{
    uint64_t mod = ((uint64_t)hi<<32) | lo;
    if ((fmt!=DRM_FORMAT_NV12 && fmt!=DRM_FORMAT_P010) || mod==DRM_FORMAT_MOD_INVALID ||
        supported(fmt,mod)) return;
    CHECK(offer_count < 65536);
    offers=realloc(offers,(offer_count+1)*sizeof(*offers));
    CHECK(offers);
    offers[offer_count++]=(struct offer){fmt,mod};
}
static void format(void *data, struct zwp_linux_dmabuf_v1 *d, uint32_t fmt) {}
static void ping(void *data, struct xdg_wm_base *wm, uint32_t serial) { xdg_wm_base_pong(wm, serial); }
static void global(void *data, struct wl_registry *r, uint32_t id, const char *type, uint32_t version)
{
    static const struct xdg_wm_base_listener wm = {ping};
    static const struct zwp_linux_dmabuf_v1_listener formats = {format, modifier};
    if (!strcmp(type, "wl_compositor"))
        compositor = wl_registry_bind(r,id,&wl_compositor_interface,1);
    else if (!strcmp(type, "xdg_wm_base")) {
        shell = wl_registry_bind(r,id,&xdg_wm_base_interface,1);
        xdg_wm_base_add_listener(shell,&wm,NULL);
    } else if (!strcmp(type, "zwp_linux_dmabuf_v1") && version >= 3) {
        dmabuf = wl_registry_bind(r,id,&zwp_linux_dmabuf_v1_interface,3);
        zwp_linux_dmabuf_v1_add_listener(dmabuf,&formats,NULL);
    }
}
static void removed(void *data, struct wl_registry *r, uint32_t id) {}
static void configure(void *data, struct xdg_surface *xdg, uint32_t serial)
{
    xdg_surface_ack_configure(xdg,serial);
    configured = 1;
}
static void resize(void *data, struct xdg_toplevel *top, int w, int h, struct wl_array *states) {}
static void stop(void *data, struct xdg_toplevel *top) { closed=1; }
static void frame_done(void *data, struct wl_callback *cb, uint32_t time)
{
    wl_callback_destroy(cb);
    ready=1;
}
static void release(void *data, struct wl_buffer *buffer)
{
    AVFrame *frame=data;
    if (buffer) wl_buffer_destroy(buffer);
    av_frame_free(&frame); // also drops the mapped frame's hardware reference
    ++released;
}
static void open_window(void)
{
    static const struct wl_registry_listener globals = {global, removed};
    static const struct xdg_surface_listener config = {configure};
    static const struct xdg_toplevel_listener events = {.configure=resize, .close=stop};
    display = wl_display_connect(NULL);
    CHECK(display);
    struct wl_registry *reg = wl_display_get_registry(display);
    wl_registry_add_listener(reg,&globals,NULL);
    CHECK(wl_display_roundtrip(display)>=0 && wl_display_roundtrip(display)>=0);
    CHECK(compositor && shell && dmabuf && offer_count);
    surface = wl_compositor_create_surface(compositor);
    struct xdg_surface *xdg = xdg_wm_base_get_xdg_surface(shell,surface);
    xdg_surface_add_listener(xdg,&config,NULL);
    struct xdg_toplevel *top = xdg_surface_get_toplevel(xdg);
    xdg_toplevel_add_listener(top,&events,NULL);
    xdg_toplevel_set_title(top,"Plaos DMA-BUF video test");
    wl_surface_commit(surface);
    while (!configured && !closed) CHECK(wl_display_dispatch(display)>=0);
}

static enum AVPixelFormat va_format(AVCodecContext *c, const enum AVPixelFormat *list)
{
    for (; *list != AV_PIX_FMT_NONE; ++list) if (*list == AV_PIX_FMT_VAAPI) return *list;
    return AV_PIX_FMT_NONE;
}
static void present(AVFrame *src)
{
    static const struct wl_buffer_listener ownership = {release};
    static const struct wl_callback_listener next = {frame_done};
    CHECK(src->colorspace == AVCOL_SPC_BT709 && src->color_range == AVCOL_RANGE_MPEG &&
          src->color_trc == AVCOL_TRC_BT709 && src->color_primaries == AVCOL_PRI_BT709 &&
          !src->crop_left && !src->crop_top && !src->crop_right && !src->crop_bottom &&
          !(src->flags & AV_FRAME_FLAG_INTERLACED));
    AVFrame *held = av_frame_alloc();
    CHECK(held);
    if (src->format == AV_PIX_FMT_DRM_PRIME) CHECK(av_frame_ref(held,src)>=0);
    else {
        CHECK(src->format == AV_PIX_FMT_VAAPI);
        held->format = AV_PIX_FMT_DRM_PRIME;
        CHECK(av_hwframe_map(held,src,AV_HWFRAME_MAP_READ | AV_HWFRAME_MAP_DIRECT)>=0);
    }
    struct layout l;
    CHECK(held->data[0] && describe((const AVDRMFrameDescriptor *)held->data[0],src->width,src->height,&l));
    if (submitted == 0 || !supported(l.format,l.modifier))
        fprintf(stderr,"%dx%d %s modifier=0x%016llx planes=%d\n",src->width,src->height,
                l.format == DRM_FORMAT_NV12 ? "NV12" : "P010",(unsigned long long)l.modifier,l.count);
    CHECK(supported(l.format,l.modifier));
    struct zwp_linux_buffer_params_v1 *params = zwp_linux_dmabuf_v1_create_params(dmabuf);
    for (int i=0; i<l.count; ++i)
        zwp_linux_buffer_params_v1_add(params,l.fd[i],i,l.offset[i],l.pitch[i],
                                       (uint32_t)(l.modifier>>32),(uint32_t)l.modifier);
    struct wl_buffer *buf = zwp_linux_buffer_params_v1_create_immed(params,src->width,src->height,l.format,0);
    zwp_linux_buffer_params_v1_destroy(params);
    CHECK(buf && wl_buffer_add_listener(buf,&ownership,held)==0);
    wl_surface_attach(surface,buf,0,0);
    wl_surface_damage(surface,0,0,src->width,src->height);
    ready=0;
    wl_callback_add_listener(wl_surface_frame(surface),&next,NULL);
    wl_surface_commit(surface);
    ++submitted;
    while (!ready && !closed) CHECK(wl_display_dispatch(display)>=0);
}

static void self_test(void)
{
    AVDRMFrameDescriptor d = {.nb_objects=1, .objects={{.fd=7,.size=48}}, .nb_layers=1,
        .layers={{.format=DRM_FORMAT_NV12,.nb_planes=2,.planes={{0,0,8},{0,32,8}}}}};
    struct layout l;
    CHECK(describe(&d,8,4,&l) && l.format==DRM_FORMAT_NV12 && l.offset[1]==32 && l.fd[1]==7);
    d.layers[0].planes[1].offset=16;
    CHECK(!describe(&d,8,4,&l));
    d.nb_objects=d.nb_layers=2;
    d.objects[0].size=64;
    d.objects[1]=(AVDRMObjectDescriptor){.fd=8,.size=32};
    d.layers[0]=(AVDRMLayerDescriptor){.format=DRM_FORMAT_R16,.nb_planes=1,.planes={{0,0,16}}};
    d.layers[1]=(AVDRMLayerDescriptor){.format=DRM_FORMAT_GR1616,.nb_planes=1,.planes={{1,0,16}}};
    CHECK(describe(&d,8,4,&l) && l.format==DRM_FORMAT_P010 && l.fd[1]==8 && l.pitch[1]==16);
    d.objects[1].format_modifier=DRM_FORMAT_MOD_INVALID;
    CHECK(!describe(&d,8,4,&l));
    const uint64_t ccs=I915_FORMAT_MOD_Y_TILED_GEN12_MC_CCS;
    d.nb_objects=d.nb_layers=1;
    d.objects[0]=(AVDRMObjectDescriptor){.fd=7,.size=24576,.format_modifier=ccs};
    d.layers[0]=(AVDRMLayerDescriptor){.format=DRM_FORMAT_P010,.nb_planes=4,
        .planes={{0,0,512},{0,8192,512},{0,16384,64},{0,20480,64}}};
    CHECK(describe(&d,64,16,&l) && l.count==4 && l.offset[3]==20480 && l.modifier==ccs);
    modifier(NULL,NULL,DRM_FORMAT_NV12,ccs>>32,(uint32_t)ccs);
    CHECK(!supported(l.format,l.modifier));
    modifier(NULL,NULL,l.format,ccs>>32,(uint32_t)ccs);
    CHECK(supported(l.format,l.modifier) && !supported(l.format,(uint32_t)ccs));
    d.layers[0].planes[3].offset=16384;
    CHECK(!describe(&d,64,16,&l));
    d.layers[0].nb_planes=2;
    d.objects[0].format_modifier=I915_FORMAT_MOD_Y_TILED;
    CHECK(describe(&d,64,16,&l) && l.count==2 && !supported(l.format,l.modifier));
    d.nb_layers=2;
    d.layers[0]=(AVDRMLayerDescriptor){.format=DRM_FORMAT_R16,.nb_planes=2,
        .planes={{0,0,512},{0,16384,64}}};
    d.layers[1]=(AVDRMLayerDescriptor){.format=DRM_FORMAT_GR1616,.nb_planes=2,
        .planes={{0,8192,512},{0,20480,64}}};
    CHECK(!describe(&d,64,16,&l));
    d.objects[0].format_modifier=ccs;
    CHECK(describe(&d,64,16,&l) && l.count==4 && l.offset[1]==8192 && l.offset[2]==16384
          && l.offset[3]==20480 && l.pitch[1]==512 && l.pitch[2]==64);
    free(offers);
    AVFrame *src=av_frame_alloc();
    CHECK(src);
    src->buf[0]=av_buffer_alloc(1);
    CHECK(src->buf[0]);
    src->format=AV_PIX_FMT_DRM_PRIME;
    src->width=8; src->height=4;
    AVFrame *held=av_frame_clone(src);
    CHECK(held && av_buffer_get_ref_count(src->buf[0])==2);
    release(held,NULL);
    CHECK(released==1 && av_buffer_get_ref_count(src->buf[0])==1);
    av_frame_free(&src);
    puts("FFmpeg DRM PRIME LINEAR, tiled, CCS, 64-bit modifier matching and release lifetime passed");
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1],"--self-test")) { self_test(); return 0; }
    if (argc < 2 || argc > 3) {
        fprintf(stderr,"usage: %s VIDEO [/dev/dri/renderD128 | DRM_PRIME_DECODER]\n",argv[0]);
        return 2;
    }
    AVFormatContext *input=NULL;
    CHECK(avformat_open_input(&input,argv[1],NULL,NULL)>=0 && avformat_find_stream_info(input,NULL)>=0);
    const AVCodec *decoder=NULL;
    const int stream=av_find_best_stream(input,AVMEDIA_TYPE_VIDEO,-1,-1,&decoder,0);
    CHECK(stream>=0);
    const int vaapi=argc==2 || argv[2][0]=='/';
    if (!vaapi) decoder=avcodec_find_decoder_by_name(argv[2]);
    CHECK(decoder && decoder->id==input->streams[stream]->codecpar->codec_id);
    AVCodecContext *codec=avcodec_alloc_context3(decoder);
    CHECK(codec && avcodec_parameters_to_context(codec,input->streams[stream]->codecpar)>=0);
    if (vaapi) {
        CHECK(av_hwdevice_ctx_create(&codec->hw_device_ctx,AV_HWDEVICE_TYPE_VAAPI,
                                     argc==3 ? argv[2] : NULL,NULL,0)>=0);
        codec->get_format=va_format;
    }
    codec->extra_hw_frames=8;
    CHECK(avcodec_open2(codec,decoder,NULL)>=0);
    open_window();
    AVFrame *frame=av_frame_alloc();
    AVPacket *pkt=av_packet_alloc();
    CHECK(frame && pkt);
    int64_t start=0, first=AV_NOPTS_VALUE;
    while (!closed) {
        int ret=av_read_frame(input,pkt);
        CHECK(ret>=0 || ret==AVERROR_EOF);
        if (ret>=0 && pkt->stream_index!=stream) { av_packet_unref(pkt); continue; }
        CHECK(avcodec_send_packet(codec,ret<0 ? NULL : pkt)>=0);
        av_packet_unref(pkt);
        while (!closed) {
            int got=avcodec_receive_frame(codec,frame);
            if (got==AVERROR(EAGAIN) || got==AVERROR_EOF) break;
            CHECK(got>=0);
            const int64_t pts=frame->best_effort_timestamp;
            if (pts!=AV_NOPTS_VALUE) {
                if (first==AV_NOPTS_VALUE) { first=pts; start=av_gettime_relative(); }
                const int64_t delay=av_rescale_q(pts-first,input->streams[stream]->time_base,
                                                  AV_TIME_BASE_Q) - (av_gettime_relative()-start);
                if (delay>0 && delay<1000000) av_usleep(delay);
            }
            present(frame);
            av_frame_unref(frame);
        }
        if (ret<0) break;
    }
    wl_surface_attach(surface,NULL,0,0);
    wl_surface_commit(surface);
    CHECK(wl_display_roundtrip(display)>=0);
    for (int i=0; i<200 && released<submitted; ++i) {
        av_usleep(10000);
        CHECK(wl_display_roundtrip(display)>=0);
    }
    fprintf(stderr,"submitted=%d released=%d\n",submitted,released);
    CHECK(submitted && submitted==released);
    wl_display_disconnect(display);
    free(offers);
    av_packet_free(&pkt);
    av_frame_free(&frame);
    avcodec_free_context(&codec);
    avformat_close_input(&input);
    return 0;
}
