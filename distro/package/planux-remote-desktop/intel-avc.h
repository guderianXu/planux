// All VA contexts belong to this authenticated connection. One imported
// surface per shared slot, one encoder, no CPU RGB -> NV12 conversion.
#ifdef PLANUX_RDP_INTEL
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext_vaapi.h>
#include <libavutil/opt.h>
#include <va/va_vpp.h>
#include <fcntl.h>
#include <unistd.h>
static struct {
    AVBufferRef *device,*pool;
    AVCodecContext *encoder;
    AVPacket *packet;
    VADisplay display;
    VAConfigID config;
    VAContextID vpp;
    VASurfaceID source[2];
    unsigned frames;
    bool ready,failed;
} intel;

static void intel_reset(void)
{
    if (intel.device) {
        av_packet_free(&intel.packet);
        avcodec_free_context(&intel.encoder);
        if (intel.vpp!=VA_INVALID_ID) vaDestroyContext(intel.display,intel.vpp);
        if (intel.config!=VA_INVALID_ID) vaDestroyConfig(intel.display,intel.config);
        for (int i=0;i<2;i++) if (intel.source[i]!=VA_INVALID_ID)
            vaDestroySurfaces(intel.display,&intel.source[i],1);
        av_buffer_unref(&intel.pool);
        av_buffer_unref(&intel.device);
    }
    intel.failed=intel.ready=false;
}

static bool intel_init(int w,int h)
{
    if ((w|h)&1) return false;
    intel.config=intel.vpp=intel.source[0]=intel.source[1]=VA_INVALID_ID;
    const AVCodec *codec=avcodec_find_encoder_by_name("h264_vaapi");
    if (!codec) return false;
    for (int i=128;i<160;i++) {
        char path[100];
        snprintf(path,sizeof(path),"/sys/class/drm/renderD%d/device/vendor",i);
        FILE *file=fopen(path,"r");
        if (!file) continue;
        unsigned id=0;
        int ok=fscanf(file,"%x",&id);
        fclose(file);
        if (ok!=1 || id!=0x8086) continue;
        snprintf(path,sizeof(path),"/dev/dri/renderD%d",i);
        if (av_hwdevice_ctx_create(&intel.device,AV_HWDEVICE_TYPE_VAAPI,path,NULL,0)>=0) break;
    }
    if (!intel.device) return false;
    AVHWDeviceContext *dev=(AVHWDeviceContext *)intel.device->data;
    intel.display=((AVVAAPIDeviceContext *)dev->hwctx)->display;
    if (vaCreateConfig(intel.display,VAProfileNone,VAEntrypointVideoProc,NULL,0,&intel.config) ||
        vaCreateContext(intel.display,intel.config,w,h,VA_PROGRESSIVE,NULL,0,&intel.vpp)) return false;
    intel.pool=av_hwframe_ctx_alloc(intel.device);
    if (!intel.pool) return false;
    AVHWFramesContext *frames=(AVHWFramesContext *)intel.pool->data;
    frames->format=AV_PIX_FMT_VAAPI; frames->sw_format=AV_PIX_FMT_NV12;
    frames->width=w; frames->height=h; frames->initial_pool_size=5;
    if (av_hwframe_ctx_init(intel.pool)<0) return false;
    AVCodecContext *enc=intel.encoder=avcodec_alloc_context3(codec);
    if (!enc) return false;
    enc->width=w; enc->height=h;
    enc->pix_fmt=AV_PIX_FMT_VAAPI;
    enc->hw_frames_ctx=av_buffer_ref(intel.pool);
    enc->time_base=(AVRational){1,60}; enc->framerate=(AVRational){60,1};
    enc->max_b_frames=0; enc->gop_size=180;
    enc->profile=FF_PROFILE_H264_MAIN;
    av_opt_set(enc->priv_data,"rc_mode","CQP",0);
    av_opt_set_int(enc->priv_data,"qp",22,0);
    av_opt_set_int(enc->priv_data,"async_depth",1,0);
    if (!enc->hw_frames_ctx || avcodec_open2(enc,codec,NULL)<0 || !(intel.packet=av_packet_alloc())) return false;
    fprintf(stderr,"RDP Intel VAAPI %dx%d %s\n",w,h,vaQueryVendorString(intel.display));
    return intel.ready=true;
}

static bool intel_encode(int slot,const BYTE *pixels,RDPGFX_AVC420_BITMAP_STREAM *out)
{
    int w=session.width,h=session.height;
    if (!intel.ready && !intel_init(w,h)) return false;
    if (intel.source[slot]==VA_INVALID_ID) {
        uintptr_t address=(uintptr_t)pixels;
        VASurfaceAttribExternalBuffers external={.pixel_format=VA_FOURCC_BGRA,
            .width=w,.height=h,.data_size=4096u*2160u*4u,.num_planes=1,
            .pitches={w*4},.buffers=&address,.num_buffers=1};
        VASurfaceAttrib attrs[]={
            {.type=VASurfaceAttribPixelFormat,.flags=VA_SURFACE_ATTRIB_SETTABLE,
             .value={.type=VAGenericValueTypeInteger,.value.i=VA_FOURCC_BGRA}},
            {.type=VASurfaceAttribMemoryType,.flags=VA_SURFACE_ATTRIB_SETTABLE,
             .value={.type=VAGenericValueTypeInteger,.value.i=VA_SURFACE_ATTRIB_MEM_TYPE_USER_PTR}},
            {.type=VASurfaceAttribExternalBufferDescriptor,.flags=VA_SURFACE_ATTRIB_SETTABLE,
             .value={.type=VAGenericValueTypePointer,.value.p=&external}}};
        VAStatus status=vaCreateSurfaces(intel.display,VA_RT_FORMAT_RGB32,w,h,&intel.source[slot],1,attrs,3);
        if (status) { fprintf(stderr,"RDP Intel import: %s\n",vaErrorStr(status));return false; }
    }
    AVFrame *frame=av_frame_alloc();
    if (!frame) return false;
    bool ok=false;
    if (av_hwframe_get_buffer(intel.pool,frame,0)<0) goto done;
    VASurfaceID target=(VASurfaceID)(uintptr_t)frame->data[3];
    VAProcPipelineParameterBuffer params={.surface=intel.source[slot],.output_background_color=0xff000000};
    VABufferID pipe=VA_INVALID_ID;
    if (vaCreateBuffer(intel.display,intel.vpp,VAProcPipelineParameterBufferType,sizeof params,1,&params,&pipe)) goto done;
    VAStatus status=vaBeginPicture(intel.display,intel.vpp,target);
    if (!status) {
        status=vaRenderPicture(intel.display,intel.vpp,&pipe,1);
        VAStatus end=vaEndPicture(intel.display,intel.vpp);
        if (!status) status=end;
    }
    vaDestroyBuffer(intel.display,pipe);
    if (status) { fprintf(stderr,"RDP Intel VPP: %s\n",vaErrorStr(status)); goto done; }
    frame->pts=intel.frames;
    if (session.full) frame->pict_type=AV_PICTURE_TYPE_I;
    av_packet_unref(intel.packet);
    if (avcodec_send_frame(intel.encoder,frame)<0 || avcodec_receive_packet(intel.encoder,intel.packet)<0 ||
        intel.packet->size<5) goto done;
    out->data=intel.packet->data;
    out->length=intel.packet->size;
    intel.frames++;
    ok=true;
done:
    av_frame_free(&frame);
    return ok;
}
#endif
