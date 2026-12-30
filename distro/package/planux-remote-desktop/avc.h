// Encode broad desktop changes with low-latency AVC. Small text and
// cursor updates stay lossless on the same graphics surface.
#ifdef PLANUX_RDP_AVC
#include <wels/codec_api.h>
#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>
enum { MOTION_QP=24, REFINE_DELAY_MS=350 };
static struct {
    ISVCEncoder *encoder;
    struct SwsContext *convert;
    SSourcePicture picture;
    BYTE *stream;
    size_t capacity;
    bool disabled, skipped;
    UINT64 start;
    // A video frame replaces the entire remote RGB surface with YUV420.
    // Until the full RGB refresh, do not mix exact RGB tiles into that surface.
    UINT64 refineDue;
} video;

static void video_reset(void)
{
    if (video.encoder) {
        (*video.encoder)->Uninitialize(video.encoder);
        WelsDestroySVCEncoder(video.encoder);
        video.encoder=NULL;
    }
    sws_freeContext(video.convert);
    video.convert=NULL;
    av_freep(&video.picture.pData[0]);
    free(video.stream);
    video.stream=NULL;
    video.capacity=0;
    video.refineDue=0;
    video.disabled=false;
    video.skipped=false;
}

static bool video_init(int w,int h,bool paced)
{
    if ((w|h)&1) return false;
    if (WelsCreateSVCEncoder(&video.encoder)!=0 || !video.encoder) return false;
    ISVCEncoder *e=video.encoder;
    SEncParamExt p={0};
    if ((*e)->GetDefaultParams(e,&p)!=0) return false;
    p.iUsageType=CAMERA_VIDEO_REAL_TIME;
    p.iPicWidth=w; p.iPicHeight=h;
    p.iTargetBitrate=MIN(14000000,MAX(3000000,w*h*3));
    // Single-slot capture is paced by client ACKs and eventually repaired
    // losslessly. Use fixed quality there so rate control can't discard a
    // run of frames. Other pipelines retain their existing bitrate control.
    p.iRCMode=paced ? RC_OFF_MODE : RC_BITRATE_MODE;
    p.fMaxFrameRate=paced ? 30 : 60;
    p.iTemporalLayerNum=p.iSpatialLayerNum=1;
    p.uiIntraPeriod=150;
    p.bEnableFrameSkip=!paced;
    p.iMultipleThreadIdc=4;
    p.bEnableDenoise=false;
    p.bEnableBackgroundDetection=false;
    p.bEnableAdaptiveQuant=!paced;
    p.iComplexityMode=LOW_COMPLEXITY;
    p.iMinQp=16; p.iMaxQp=38;
    SSpatialLayerConfig *layer=&p.sSpatialLayers[0];
    layer->iVideoWidth=w; layer->iVideoHeight=h;
    layer->fFrameRate=p.fMaxFrameRate;
    layer->iSpatialBitrate=p.iTargetBitrate;
    // RDP AVC420 clients reconstruct RGB with full-range BT.709. Signal
    // the same interpretation to decoders which honor the H.264 VUI.
    layer->bVideoSignalTypePresent=true;
    layer->uiVideoFormat=VF_UNDEF;
    layer->bFullRange=true;
    layer->bColorDescriptionPresent=true;
    layer->uiColorPrimaries=CP_BT709;
    layer->uiTransferCharacteristics=TRC_BT709;
    layer->uiColorMatrix=CM_BT709;
    if (paced) layer->iDLayerQp=MOTION_QP;
    layer->sSliceArgument.uiSliceMode=SM_FIXEDSLCNUM_SLICE;
    layer->sSliceArgument.uiSliceNum=4;
    if ((*e)->InitializeExt(e,&p)!=0) return false;
    video.convert=sws_getContext(w,h,AV_PIX_FMT_BGRA,w,h,AV_PIX_FMT_YUV420P,
                                 SWS_FAST_BILINEAR,NULL,NULL,NULL);
    // swscale defaults to limited-range BT.601. Without overriding both
    // range and matrix, RGB 24 becomes 37 next to a lossless caret tile.
    const int *bt709=sws_getCoefficients(SWS_CS_ITU709);
    if (!video.convert || !bt709 ||
        sws_setColorspaceDetails(video.convert,bt709,1,bt709,1,0,1<<16,1<<16)<0)
        return false;
    SSourcePicture *pic=&video.picture;
    video.start=GetTickCount64();
    pic->iColorFormat=videoFormatI420;
    pic->iPicWidth=w; pic->iPicHeight=h;
    return av_image_alloc(pic->pData,pic->iStride,w,h,AV_PIX_FMT_YUV420P,32)>0;
}

static bool large_update(const BYTE *pixels)
{
    if (session.full) return true;
    // Sample rows only to choose the codec. The lossless path still compares
    // every pixel, so a missed sample cannot suppress actual changes.
    const unsigned limit=session.width*session.height/8192u;
    unsigned changed=0;
    for (UINT32 y=0;y<session.height;y+=16)
        for (UINT32 x=0;x<session.width;x+=64) {
            size_t off=((size_t)y*session.width+x)*4;
            if (memcmp(pixels+off,session.last+off,MIN(64,session.width-x)*4) &&
                ++changed>limit) return true;
        }
    return false;
}

static bool video_encode(const BYTE *pixels,bool paced,RDPGFX_AVC420_BITMAP_STREAM *out)
{
    if (!video.encoder && !video_init(session.width,session.height,paced)) return false;
    const BYTE *planes[]={pixels,NULL,NULL,NULL};
    int strides[]={(int)session.width*4,0,0,0};
    ISVCEncoder *e=video.encoder;
    SSourcePicture *pic=&video.picture;
    if (sws_scale(video.convert,planes,strides,0,session.height,pic->pData,pic->iStride)!=(int)session.height)
        return false;
    if (session.full && (*e)->ForceIntraFrame(e,true)!=0) return false;
    pic->uiTimeStamp=GetTickCount64()-video.start;
    SFrameBSInfo info={0};
    if ((*e)->EncodeFrame(e,pic,&info)!=0) return false;
    if (info.eFrameType==videoFrameTypeSkip && !session.full) {
        video.skipped=true;
        return false;
    }
    if (info.iFrameSizeInBytes<=0) return false;
    size_t bytes=info.iFrameSizeInBytes;
    if (bytes>video.capacity) {
        BYTE *tmp=realloc(video.stream,bytes);
        if (!tmp) return false;
        video.stream=tmp; video.capacity=bytes;
    }
    size_t pos=0;
    for (int i=0;i<info.iLayerNum;i++) {
        const SLayerBSInfo *layer=&info.sLayerInfo[i];
        size_t n=0;
        for (int j=0;j<layer->iNalCount;j++) n+=layer->pNalLengthInByte[j];
        if (n>bytes-pos) return false;
        memcpy(video.stream+pos,layer->pBsBuf,n);
        pos+=n;
    }
    if (pos!=bytes) return false;
    out->data=video.stream; out->length=bytes;
    return true;
}
#endif
