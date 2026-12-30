// One process per authenticated connection. FreeRDP channel callbacks run
// on their own threads. Only the peer loop changes dimensions or sends frames.
#include <freerdp/channels/channels.h>
#include <freerdp/server/disp.h>
#include <freerdp/server/rdpgfx.h>
#include <freerdp/server/cliprdr.h>
#include <freerdp/server/rdpsnd.h>
#include <freerdp/server/audin.h>
#include <stdatomic.h>
#include <pthread.h>
#include <poll.h>
#include <endian.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include "avc.h"
#include "intel-avc.h"
#define FRAME_MAX (4096u * 2160u * 4u)

#define TEXT_MAX 1048576u
#define CLIP_MAX (32u*1024*1024)
static struct {
    HANDLE vcm;
    DispServerContext *disp;
    RdpgfxServerContext *gfx;
    CliprdrServerContext *clip;
    RdpsndServerContext *sound;
    audin_server_context *mic;
    BYTE pcm[32768];
    size_t pcmSize;
    unsigned micPackets;
    atomic_uint layout, ack;
    atomic_bool negotiated, audio, suspendAck;
    UINT32 dispId, serial;
    bool dynamic, initialized, surface, audioStarted, avc;
    unsigned sent, blocks, imported, exported, softwareFrames, rgbRestores;
    int fd;
    const BYTE *pixels;
    bool pair,secureScreen;
    unsigned slot,direct;
    BYTE packet[CLIP_MAX + 5];
    size_t count;
    pthread_mutex_t lock;
    BYTE *local, *remote;
    UINT32 localSize, remoteSize;
    bool pending, again;
    UINT32 requestFormat,nextFormat,localFormat,remoteFormat;
    BYTE *files;
    UINT32 fileIndex,fileCount,streamId,chunk,localGeneration;
    UINT64 fileReceived;
    UINT64 clipboardDeadline;
    int fileFd;
} ch = {.fd=-1,.fileFd=-1,.lock=PTHREAD_MUTEX_INITIALIZER};

static UINT layout_changed(DispServerContext *d, const DISPLAY_CONTROL_MONITOR_LAYOUT_PDU *p)
{
    (void)d;
    if (p->NumMonitors!=1 || !p->Monitors) return 0;
    UINT32 w=p->Monitors[0].Width, h=p->Monitors[0].Height;
    if (w>=640 && w<=4096 && !(w&1) && h>=480 && h<=2160) {
        atomic_store(&ch.layout,(w<<16)|h);
        fprintf(stderr,"RDP layout requested %ux%u\n",w,h);
    }
    return 0;
}
static BOOL disp_id(DispServerContext *d, UINT32 id)
{
    (void)d;
    ch.dispId=id;
    return TRUE;
}
static BOOL channel_created(void *unused, UINT32 id, INT32 status)
{
    (void)unused;
    if (!status && ch.disp && ch.dispId==id) {
        UINT rc=ch.disp->DisplayControlCaps(ch.disp);
        fprintf(stderr,"RDP display control caps=%u\n",rc);
    }
    return TRUE;
}
static UINT gfx_caps(RdpgfxServerContext *g, const RDPGFX_CAPS_ADVERTISE_PDU *p)
{
    RDPGFX_CAPSET selected={0};
    for (UINT16 i=0;i<p->capsSetCount;i++) {
        const RDPGFX_CAPSET *s=&p->capsSets[i];
        if ((s->version==RDPGFX_CAPVERSION_8 || s->version==RDPGFX_CAPVERSION_81 ||
             s->version==RDPGFX_CAPVERSION_10) && s->version>selected.version)
            selected=*s;
    }
    if (!selected.version) return 0;
    UINT32 flags=selected.flags;
    selected.flags=selected.version==RDPGFX_CAPVERSION_10 ? RDPGFX_CAPS_FLAG_AVC_DISABLED : 0;
#ifdef PLANUX_RDP_AVC
    ch.avc=(selected.version==RDPGFX_CAPVERSION_10 && !(flags&RDPGFX_CAPS_FLAG_AVC_DISABLED)) ||
           (selected.version==RDPGFX_CAPVERSION_81 && (flags&RDPGFX_CAPS_FLAG_AVC420_ENABLED));
    if (ch.avc) selected.flags=selected.version==RDPGFX_CAPVERSION_81 ? RDPGFX_CAPS_FLAG_AVC420_ENABLED : 0;
#endif
    RDPGFX_CAPS_CONFIRM_PDU confirm={.capsSet=&selected};
    UINT rc=g->CapsConfirm(g,&confirm);
    if (!rc) atomic_store(&ch.negotiated,true);
    fprintf(stderr,"RDP graphics version=%x flags=%x confirm=%u avc=%d\n",selected.version,flags,rc,ch.avc);
    return rc;
}
static UINT acknowledged(RdpgfxServerContext *g, const RDPGFX_FRAME_ACKNOWLEDGE_PDU *p)
{
    (void)g;
    atomic_store(&ch.suspendAck,p->queueDepth==UINT32_MAX);
    atomic_store(&ch.ack,p->frameId);
    return 0;
}
static bool gfx_surface(void)
{
#ifdef PLANUX_RDP_INTEL
    intel_reset();
#endif
#ifdef PLANUX_RDP_AVC
    video_reset();
#endif
    RdpgfxServerContext *g=ch.gfx;
    if (ch.surface) {
        RDPGFX_DELETE_SURFACE_PDU del={.surfaceId=1};
        if (g->DeleteSurface(g,&del)) return false;
    }
    MONITOR_DEF mon={.right=(INT32)session.width-1,.bottom=(INT32)session.height-1,.flags=1};
    RDPGFX_RESET_GRAPHICS_PDU reset={.width=session.width,.height=session.height,
        .monitorCount=1,.monitorDefArray=&mon};
    RDPGFX_CREATE_SURFACE_PDU create={.surfaceId=1,.width=session.width,.height=session.height,
                                     .pixelFormat=GFX_PIXEL_FORMAT_XRGB_8888};
    RDPGFX_MAP_SURFACE_TO_OUTPUT_PDU map={.surfaceId=1};
    if (g->ResetGraphics(g,&reset) || g->CreateSurface(g,&create) || g->MapSurfaceToOutput(g,&map))
        return false;
    ch.surface=session.full=true;
    fprintf(stderr,"RDP graphics surface %ux%u\n",session.width,session.height);
    return true;
}

// A single SHM slot stays owned by the reader until the next F request.
// Both software codecs can read it in place. Paired slots keep their own pipeline.
static bool borrowed_frame(void)
{
    return ch.surface && ch.pixels && !ch.pair;
}

// Limit temporary compressed data to 32 strips. Worker threads never touch
// the transport; the peer writes commands in scan order after joining them.
enum { STRIP_BATCH=32, PLANAR_HELPERS=3 };
static BITMAP_PLANAR_CONTEXT *helper_codec[PLANAR_HELPERS];
struct strip_batch {
    RDPGFX_SURFACE_COMMAND commands[STRIP_BATCH];
    const BYTE *pixels;
    UINT32 stride, count;
    atomic_uint next;
};
struct strip_worker {
    struct strip_batch *batch;
    BITMAP_PLANAR_CONTEXT *codec;
};

static void *compress_strips(void *arg)
{
    struct strip_worker *worker=arg;
    struct strip_batch *b=worker->batch;
    for (;;) {
        unsigned i=atomic_fetch_add(&b->next,1);
        if (i>=b->count) return NULL;
        RDPGFX_SURFACE_COMMAND *cmd=&b->commands[i];
        const BYTE *src=b->pixels+cmd->top*b->stride+cmd->left*4;
        cmd->data=freerdp_bitmap_compress_planar(worker->codec,src,PIXEL_FORMAT_BGRX32,
            cmd->width,cmd->height,b->stride,NULL,&cmd->length);
        // Planar RLE can fail on very narrow right-edge fragments. GFX
        // also accepts tightly packed uncompressed pixels on this surface.
        if (!cmd->data) {
            cmd->codecId=RDPGFX_CODECID_UNCOMPRESSED;
            cmd->length=cmd->width*cmd->height*4;
            cmd->data=malloc(cmd->length);
            if (cmd->data) for (UINT32 row=0;row<cmd->height;row++)
                memcpy(cmd->data+row*cmd->width*4,src+row*b->stride,cmd->width*4);
        }
    }
}

static bool send_strips(struct strip_batch *b)
{
    pthread_t threads[PLANAR_HELPERS];
    struct strip_worker workers[PLANAR_HELPERS];
    unsigned launched=0;
    atomic_store(&b->next,0);
    // Avoid thread setup for text, cursors and other small patches.
    if (borrowed_frame() && b->count>=8) {
        long cpus=sysconf(_SC_NPROCESSORS_ONLN);
        while (launched<PLANAR_HELPERS && (long)launched+1<cpus) {
            BITMAP_PLANAR_CONTEXT **codec=&helper_codec[launched];
            if (!*codec) {
                *codec=freerdp_bitmap_planar_context_new(PLANAR_FORMAT_HEADER_RLE|PLANAR_FORMAT_HEADER_NA,1024,64);
                if (!*codec) break;
                freerdp_planar_topdown_image(*codec,TRUE);
            }
            workers[launched]=(struct strip_worker){b,*codec};
            if (pthread_create(&threads[launched],NULL,compress_strips,&workers[launched])) break;
            ++launched;
        }
    }
    struct strip_worker main_worker={b,session.codec};
    compress_strips(&main_worker);
    for (unsigned i=0;i<launched;i++) pthread_join(threads[i],NULL);
    bool ok=true;
    for (unsigned i=0;i<b->count;i++) {
        RDPGFX_SURFACE_COMMAND *cmd=&b->commands[i];
        if (ok) {
            ok=cmd->data && !ch.gfx->SurfaceCommand(ch.gfx,cmd);
            if (ok) ++session.tiles;
        }
        free(cmd->data);
    }
    b->count=0;
    return ok;
}

static void free_planar_helpers(void)
{
    for (unsigned i=0;i<PLANAR_HELPERS;i++) {
        if (helper_codec[i]) freerdp_bitmap_planar_context_free(helper_codec[i]);
        helper_codec[i]=NULL;
    }
}

// Coalesce horizontal runs of changed tiles into strips. The client presents
// all strips together at EndFrame. Do not emit empty frames while idle.
static bool graphics_frame(void)
{
    const UINT32 stride=session.width*4;
    const bool shared=borrowed_frame();
    const BYTE *pixels=shared ? ch.pixels : session.frame;
#ifdef PLANUX_RDP_AVC
    video.skipped=false;
    const UINT64 now=GetTickCount64();
    // The greeter and native lock have no media socket. Their text and
    // still backgrounds should never pass through a lossy 4:2:0 keyframe.
    if (!ch.secureScreen && ch.avc && !video.disabled) {
        RECTANGLE_16 rect={.right=session.width,.bottom=session.height};
        RDPGFX_H264_QUANT_QUALITY quality={.qp=shared ? MOTION_QP : 23,.qualityVal=90};
        RDPGFX_AVC420_BITMAP_STREAM stream={.meta={.numRegionRects=1,.regionRects=&rect,.quantQualityVals=&quality}};
#ifdef PLANUX_RDP_INTEL
        if (ch.pair && !intel.failed &&
            !intel_encode(ch.slot,ch.pixels+FRAME_MAX*ch.slot,&stream)) {
            fprintf(stderr,"RDP Intel unavailable for layout, software fallback\n");
            intel_reset();
            intel.failed=true;
            memcpy(session.frame,ch.pixels+ch.slot*FRAME_MAX,session.bytes);
            session.full=true;
        }
#endif
        // A lossless tile on a decoded 4:2:0 background has a visible color
        // boundary. Keep even small changes in AVC until the RGB handoff,
        // but never let a blinking caret or a spinner postpone that handoff.
        const bool broad=!stream.length && large_update(pixels);
        const bool tail=shared && now<video.refineDue;
        if (tail && !broad && !memcmp(pixels,session.last,session.bytes)) return true;
        const bool software=broad || tail;
        if (stream.length || (software && video_encode(pixels,shared,&stream))) {
            RDPGFX_SURFACE_COMMAND cmd={.surfaceId=1,.format=PIXEL_FORMAT_BGRX32,
                .codecId=RDPGFX_CODECID_AVC420,.right=session.width,.bottom=session.height,
                .width=session.width,.height=session.height,.extra=&stream};
            SYSTEMTIME t;
            GetSystemTime(&t);
            RDPGFX_START_FRAME_PDU begin={.frameId=++ch.serial,
                .timestamp=(UINT32)t.wHour<<22 | (UINT32)t.wMinute<<16 |
                    (UINT32)t.wSecond<<10 | t.wMilliseconds};
            RDPGFX_END_FRAME_PDU end={.frameId=ch.serial};
            if (ch.gfx->SurfaceFrameCommand(ch.gfx,&cmd,&begin,&end)) return false;
            if (software) ++ch.softwareFrames;
            if (shared) {
                // No slot swap in present() for borrowed frames. Advance
                // the RGB comparison baseline only after successful send.
                memcpy(session.last,pixels,session.bytes);
                if (broad) video.refineDue=now+REFINE_DELAY_MS;
            }
            ++ch.sent;
            return true;
        }
        if (video.skipped) return true;
        if (software) {
            video.disabled=true;
            fprintf(stderr,"RDP using lossless fallback for this layout\n");
        }
    }
    // Present the entire latest RGB capture in ONE StartFrame/EndFrame.
    // The peer already enforces the ACK budget. A second, smaller limit
    // here starves the refresh during continuous small updates on a WAN.
    const bool restore=shared && video.refineDue;
    if (restore) session.full=true;
#endif
    struct strip_batch batch={.pixels=shared ? session.last : session.frame,.stride=stride};
    bool started=false;
    for (UINT32 y=0;y<session.height;y+=64) {
        UINT32 h=MIN(64,session.height-y);
        // Most rows of tiles never change on a desktop. Compare them in
        // memory order rather than walking one cache line per scanline.
        if (!session.full && !memcmp(pixels+y*stride,session.last+y*stride,h*stride)) continue;
        for (UINT32 x=0;x<session.width;) {
            UINT32 left=x;
            while (x<session.width && x-left<1024) {
                UINT32 w=MIN(64,session.width-x);
                bool dirty=session.full;
                for (UINT32 row=0;!dirty && row<h;row++) {
                    size_t off=(y+row)*stride+4*x;
                    dirty=memcmp(pixels+off,session.last+off,4*w)!=0;
                }
                if (!dirty) break;
                x+=w;
            }
            if (x==left) { x+=64; continue; }
            if (!started) {
                SYSTEMTIME t;
                GetSystemTime(&t);
                RDPGFX_START_FRAME_PDU begin={.frameId=++ch.serial,
                    .timestamp=(UINT32)t.wHour<<22 | (UINT32)t.wMinute<<16 |
                        (UINT32)t.wSecond<<10 | t.wMilliseconds};
                if (ch.gfx->StartFrame(ch.gfx,&begin)) return false;
                started=true;
            }
            UINT32 w=x-left;
            RDPGFX_SURFACE_COMMAND cmd={.surfaceId=1,.format=PIXEL_FORMAT_BGRX32,
                .codecId=RDPGFX_CODECID_PLANAR,.left=left,.top=y,.right=x,.bottom=y+h,
                .width=w,.height=h};
            const size_t offset=y*stride+left*4;
            if (shared) {
                // Snapshot only dirty strips. Encode the snapshot so the
                // comparison baseline exactly matches the transmitted bytes.
                for (UINT32 row=0;row<h;row++) {
                    size_t off=offset+row*stride;
                    memcpy(session.last+off,pixels+off,4*w);
                }
            }
            batch.commands[batch.count++]=cmd;
            if ((!shared || batch.count==STRIP_BATCH) && !send_strips(&batch)) return false;
        }
    }
    if (batch.count && !send_strips(&batch)) return false;
    if (started) {
        RDPGFX_END_FRAME_PDU end={.frameId=ch.serial};
        if (ch.gfx->EndFrame(ch.gfx,&end)) return false;
#ifdef PLANUX_RDP_AVC
        if (restore) {
            video.refineDue=0;
            ++ch.rgbRestores;
        }
#endif
        ch.sent++;
    }
    return true;
}

static void audio_ready(RdpsndServerContext *s)
{
    for (UINT16 i=0;i<s->num_client_formats;i++) {
        AUDIO_FORMAT *f=&s->client_formats[i];
        if (f->wFormatTag==1 && f->nChannels==2 && f->nSamplesPerSec==48000 &&
            f->wBitsPerSample==16 && !s->SelectFormat(s,i)) {
            atomic_store(&ch.audio,true);
            fprintf(stderr,"RDP playback PCM 48000 stereo\n");
            return;
        }
    }
}

static UINT microphone_data(audin_server_context *ctx,const SNDIN_DATA *data)
{
    (void)ctx;
    size_t n=Stream_GetRemainingLength(data->Data);
    if (n && n<=sizeof ch.pcm && !(n%4)) {
        pthread_mutex_lock(&ch.lock);
        if (ch.pcmSize+n>sizeof ch.pcm) ch.pcmSize=0;
        memcpy(ch.pcm+ch.pcmSize,Stream_Pointer(data->Data),n);
        ch.pcmSize+=n;
        ch.micPackets++;
        pthread_mutex_unlock(&ch.lock);
    }
    return 0;
}

#include "file-channel.h"
static UINT request_text(CliprdrServerContext *c)
{
    CLIPRDR_FORMAT_DATA_REQUEST req={.common={.msgType=CB_FORMAT_DATA_REQUEST,.dataLen=4},
                                     .requestedFormatId=ch.requestFormat};
    return c->ServerFormatDataRequest(c,&req);
}
static UINT offered(CliprdrServerContext *c, const CLIPRDR_FORMAT_LIST *list)
{
    CLIPRDR_FORMAT_LIST_RESPONSE reply={.common={.msgType=CB_FORMAT_LIST_RESPONSE,.msgFlags=CB_RESPONSE_OK}};
    UINT rc=c->ServerFormatListResponse(c,&reply);
    if (rc) return rc;
    UINT32 format=0;
    for (UINT32 i=0;i<list->numFormats;i++) {
        CLIPRDR_FORMAT f=list->formats[i];
        if (f.formatName && !strcmp(f.formatName,"FileGroupDescriptorW") && c->streamFileClipEnabled) {
            format=f.formatId;
            break;
        }
        if (f.formatId==CF_DIB || (!format && f.formatId==CF_UNICODETEXT)) format=f.formatId;
    }
    pthread_mutex_lock(&ch.lock);
    bool request=format && !ch.pending;
    ch.again=ch.pending;
    ch.nextFormat=format;
    if (request) {ch.pending=true;ch.requestFormat=format;}
    free(ch.local);ch.local=NULL;
    free(ch.remote); ch.remote=NULL;
    pthread_mutex_unlock(&ch.lock);
    cancel_files();
    return request ? request_text(c) : 0;
}
static UINT received(CliprdrServerContext *c, const CLIPRDR_FORMAT_DATA_RESPONSE *p)
{
    UINT32 n=p->common.dataLen;
    const BYTE *data=p->requestedFormatData;
    pthread_mutex_lock(&ch.lock);
    bool again=ch.again;
    bool fetch=false;
    if (ch.pending && !again && (p->common.msgFlags&CB_RESPONSE_OK) && data && n>=2 && n<=CLIP_MAX) {
        if (ch.requestFormat==CF_UNICODETEXT || ch.requestFormat==CF_DIB) {
            bool dib=ch.requestFormat==CF_DIB;
            if ((dib && n>=40) || (!dib && !(n&1) && n<=TEXT_MAX && !data[n-1] && !data[n-2])) {
                free(ch.remote); ch.remote=malloc(n);
                ch.remoteSize=dib?n:n-2;
                ch.remoteFormat=ch.requestFormat;
                if (ch.remote) memcpy(ch.remote,data,n);
            }
        } else fetch=true;
    }
    ch.pending=again && ch.nextFormat;
    ch.requestFormat=ch.nextFormat;
    ch.again=false;
    pthread_mutex_unlock(&ch.lock);
    if (fetch && begin_files(c,data,n)) return next_file(c);
    return ch.pending ? request_text(c) : 0;
}
static UINT requested(CliprdrServerContext *c, const CLIPRDR_FORMAT_DATA_REQUEST *p)
{
    CLIPRDR_FORMAT_DATA_RESPONSE response={.common={.msgType=CB_FORMAT_DATA_RESPONSE,.msgFlags=CB_RESPONSE_FAIL}};
    pthread_mutex_lock(&ch.lock);
    if (p->requestedFormatId==ch.localFormat && ch.local) {
        response.common.msgFlags=CB_RESPONSE_OK;
        response.common.dataLen=ch.localSize;
        response.requestedFormatData=ch.local;
    }
    UINT rc=c->ServerFormatDataResponse(c,&response);
    pthread_mutex_unlock(&ch.lock);
    return rc;
}
static bool media_send(char tag,const BYTE *buf,UINT32 n)
{
    BYTE header[5]={(BYTE)tag};
    UINT32 le=htole32(n);
    memcpy(header+1,&le,4);
    if (send(ch.fd,header,5,MSG_NOSIGNAL)!=5) return false;
    while (n) {
        ssize_t done=send(ch.fd,buf,n,MSG_NOSIGNAL);
        if (done<=0) return false;
        buf+=done; n-=(UINT32)done;
    }
    return true;
}
static bool media_pump(void)
{
    if (ch.fd<0) return true;
    if (atomic_load(&ch.audio) && !ch.audioStarted) {
        if (!media_send('A',NULL,0)) return false;
        ch.audioStarted=true;
    }
    pthread_mutex_lock(&ch.lock);
    BYTE *text=ch.remote;
    UINT32 len=ch.remoteSize;
    char tag=ch.remoteFormat==CF_DIB?'I':'C';
    BYTE samples[sizeof ch.pcm];
    size_t pcm=ch.pcmSize;
    if (pcm) { memcpy(samples,ch.pcm,pcm);ch.pcmSize=0; }
    ch.remote=NULL;
    pthread_mutex_unlock(&ch.lock);
    if (pcm && !media_send('M',samples,pcm)) {free(text);return false;}
    if (text) {
        bool ok=media_send(tag,text,len);
        free(text);
        if (!ok) return false;
        ch.imported++;
    }
    for (int i=0;i<8;i++) {
        ssize_t got=recv(ch.fd,ch.packet+ch.count,sizeof(ch.packet)-ch.count,MSG_DONTWAIT);
        if (got<0 && (errno==EAGAIN || errno==EINTR)) break;
        if (got<=0) return false;
        ch.count+=got;
        while (ch.count>=5) {
            UINT32 n;
            memcpy(&n,ch.packet+1,4);
            n=le32toh(n);
            if (n>CLIP_MAX) return false;
            if (ch.count<n+5) break;
            if (ch.packet[0]=='A' && n==3840 && ch.audioStarted) {
                if (ch.sound->SendSamples(ch.sound,ch.packet+5,n/4,(UINT16)GetTickCount64())) return false;
                ch.blocks++;
            } else if (ch.clip && ((ch.packet[0]=='C' && n<=TEXT_MAX-2 && !(n&1)) ||
                       ch.packet[0]=='I' || (ch.packet[0]=='L' && ch.clip->streamFileClipEnabled))) {
                UINT32 type=ch.packet[0]=='C'?CF_UNICODETEXT:ch.packet[0]=='I'?CF_DIB:FILE_FORMAT;
                UINT32 skip=type==FILE_FORMAT?4:0;
                if (skip && (n<8 || !validate_files(ch.packet+9,n-4,ch.clip->hasHugeFileSupport))) {
                    ch.count-=5+n;
                    memmove(ch.packet,ch.packet+5+n,ch.count);
                    continue;
                }
                BYTE *buf=calloc(1,n-skip+2);
                if (!buf) return false;
                memcpy(buf,ch.packet+5+skip,n-skip);
                pthread_mutex_lock(&ch.lock);
                free(ch.local); ch.local=buf; ch.localSize=n-skip+(type==CF_UNICODETEXT?2:0);
                ch.localFormat=type; ch.localGeneration=skip?file_word(ch.packet+5):0;
                pthread_mutex_unlock(&ch.lock);
                CLIPRDR_FORMAT f[]={{.formatId=type,.formatName=type==FILE_FORMAT?"FileGroupDescriptorW":NULL},
                                    {.formatId=FILE_FORMAT+1,.formatName="FileContents"}};
                CLIPRDR_FORMAT_LIST l={.common.msgType=CB_FORMAT_LIST,.numFormats=type==FILE_FORMAT?2:1,.formats=f};
                if (ch.clip->ServerFormatList(ch.clip,&l)) return false;
                ch.exported++;
            }
            ch.count-=5+n;
            memmove(ch.packet,ch.packet+5+n,ch.count);
        }
    }
    return true;
}

static void frame_release(void)
{
#ifdef PLANUX_RDP_AVC
    video_reset();
#endif
#ifdef PLANUX_RDP_INTEL
    intel_reset();
#endif
    if (ch.pixels) { munmap((void *)ch.pixels,ch.pair?2*FRAME_MAX:FRAME_MAX); ch.pixels=NULL; }
    ch.pair=false; ch.slot=0;
}

static void media_close(void)
{
    if (ch.fd>=0) close(ch.fd);
    ch.fd=-1;
    ch.clipboardDeadline=0;
    if (ch.mic) {
        audin_server_context_free(ch.mic);
        ch.mic=NULL;
    }
    ch.pcmSize=0;
    if (ch.clip) {
        ch.clip->Stop(ch.clip);
        cliprdr_server_context_free(ch.clip);
        ch.clip=NULL;
    }
    free(ch.files);ch.files=NULL;
    if (ch.fileFd>=0) close(ch.fileFd);
    ch.fileFd=-1;
    if (ch.sound) {
        rdpsnd_server_context_free(ch.sound);
        ch.sound=NULL;
    }
    atomic_store(&ch.audio,false);
    ch.audioStarted=ch.pending=ch.again=false;
    free(ch.local); free(ch.remote); ch.local=ch.remote=NULL;
    ch.count=0;
}

// Starting CLIPRDR can immediately begin a large import. Let the client
// present its first desktop before competing with graphics negotiation.
static bool clipboard_open(rdpContext *ctx)
{
    const bool files=ch.fileFd>=0;
    if (WTSVirtualChannelManagerIsChannelJoined(ch.vcm,"cliprdr")) {
        ch.clip=cliprdr_server_context_new(ch.vcm);
        if (!ch.clip) return false;
        ch.clip->rdpcontext=ctx;
        ch.clip->useLongFormatNames=TRUE;
        ch.clip->streamFileClipEnabled=files;
        ch.clip->hasHugeFileSupport=files;
        ch.clip->fileClipNoFilePaths=TRUE;
        ch.clip->ClientFileContentsRequest=file_requested;
        ch.clip->ClientFileContentsResponse=file_received;
        ch.clip->ClientFormatList=offered;
        ch.clip->ClientFormatDataResponse=received;
        ch.clip->ClientFormatDataRequest=requested;
        if (ch.clip->Start(ch.clip) || !media_send('E',NULL,0)) return false;
        fprintf(stderr,"RDP clipboard Unicode, DIB, files\n");
    }
    return true;
}

static bool media_open(rdpContext *ctx)
{
    char tag=0;
    int rights[3];
    _Alignas(struct cmsghdr) char control[CMSG_SPACE(sizeof rights)];
    struct iovec io={&tag,1};
    struct msghdr msg={.msg_iov=&io,.msg_iovlen=1,.msg_control=control,.msg_controllen=sizeof control};
    struct pollfd p={session.display,POLLIN,0};
    const char *mode=access("/etc/planux-rdp/legacy-frame",F_OK)==0?"T\n":"S\n";
    if (write(session.display,mode,2)!=2 || poll(&p,1,2500)<=0 ||
        recvmsg(session.display,&msg,MSG_CMSG_CLOEXEC)!=1) return false;
    ch.secureScreen=tag=='N';
    if (ch.secureScreen) {
        fprintf(stderr,"RDP protected screen, lossless graphics\n");
        return true;
    }
    struct cmsghdr *c=CMSG_FIRSTHDR(&msg);
    ch.pair=tag=='P' || tag=='S';
    bool files=tag=='S' || tag=='T';
    size_t bytes=tag=='V' ? sizeof(int) : (files?sizeof rights:2*sizeof(int));
    if ((tag!='V' && tag!='B' && !ch.pair && !files) || !c || c->cmsg_level!=SOL_SOCKET || c->cmsg_type!=SCM_RIGHTS ||
        c->cmsg_len!=CMSG_LEN(bytes) || (msg.msg_flags&MSG_CTRUNC)) return false;
    memcpy(rights,CMSG_DATA(c),bytes);
    ch.fd=rights[0];
    if (files) {
        ch.fileFd=rights[2];
        struct timeval limit={.tv_sec=15};
        setsockopt(ch.fileFd,SOL_SOCKET,SO_SNDTIMEO,&limit,sizeof limit);
        setsockopt(ch.fileFd,SOL_SOCKET,SO_RCVTIMEO,&limit,sizeof limit);
    }
    if (tag!='V') {
        size_t length=ch.pair?2*FRAME_MAX:FRAME_MAX;
        int seals=fcntl(rights[1],F_GET_SEALS);
        struct stat st;
        if (seals<0 || !(seals&F_SEAL_SHRINK) || fstat(rights[1],&st) ||
            !S_ISREG(st.st_mode) || st.st_size!=(off_t)length) { close(rights[1]); return false; }
        void *view=mmap(NULL,length,ch.pair?PROT_READ|PROT_WRITE:PROT_READ,MAP_SHARED,rights[1],0);
        close(rights[1]);
        if (view==MAP_FAILED) return false;
        ch.pixels=view;
        fprintf(stderr,"RDP shared frame buffer\n");
    }
    struct timeval timeout={.tv_sec=1};
    setsockopt(ch.fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof timeout);
    ch.clipboardDeadline=GetTickCount64()+2500;
    if (WTSVirtualChannelManagerIsChannelJoined(ch.vcm,"rdpsnd") &&
        freerdp_settings_get_bool(ctx->settings,FreeRDP_AudioPlayback) &&
        !freerdp_settings_get_bool(ctx->settings,FreeRDP_RemoteConsoleAudio)) {
        ch.sound=rdpsnd_server_context_new(ch.vcm);
        if (!ch.sound) return false;
        AUDIO_FORMAT *format=calloc(1,sizeof(*format));
        if (!format) return false;
        *format=(AUDIO_FORMAT){.wFormatTag=1,.nChannels=2,.nSamplesPerSec=48000,
                .nAvgBytesPerSec=192000,.nBlockAlign=4,.wBitsPerSample=16};
        ch.sound->num_server_formats=1;
        ch.sound->src_format=ch.sound->server_formats=format;
        ch.sound->latency=40;
        ch.sound->Activated=audio_ready;
        if (ch.sound->Initialize(ch.sound,TRUE)) fprintf(stderr,"RDP playback unavailable\n");
    }
    return true;
}

static bool channel_step(rdpContext *ctx)
{
    if (!ch.initialized) {
        fprintf(stderr,"RDP offered gfx=%d dvc=%d sound=%d clip=%d\n",
                freerdp_settings_get_bool(ctx->settings,FreeRDP_SupportGraphicsPipeline),
                WTSVirtualChannelManagerIsChannelJoined(ch.vcm,"drdynvc"),
                WTSVirtualChannelManagerIsChannelJoined(ch.vcm,"rdpsnd"),
                WTSVirtualChannelManagerIsChannelJoined(ch.vcm,"cliprdr"));
        ch.initialized=true;
        if (!media_open(ctx)) return false;
    }
    if (ch.clipboardDeadline && ((session.frames && (!ch.surface || atomic_load(&ch.ack) ||
            atomic_load(&ch.suspendAck))) || GetTickCount64()>=ch.clipboardDeadline)) {
        ch.clipboardDeadline=0;
        if (!clipboard_open(ctx)) return false;
    }
    if (!media_pump()) media_close();
    if (ch.fd>=0 && !ch.mic && freerdp_settings_get_bool(ctx->settings,FreeRDP_AudioCapture) &&
        WTSVirtualChannelManagerGetDrdynvcState(ch.vcm)==DRDYNVC_STATE_READY) {
        ch.mic=audin_server_context_new(ch.vcm);
        if (ch.mic) {
            AUDIO_FORMAT format={.wFormatTag=1,.nChannels=2,.nSamplesPerSec=44100,
                .nAvgBytesPerSec=176400,.nBlockAlign=4,.wBitsPerSample=16};
            ch.mic->rdpcontext=ctx; ch.mic->Data=microphone_data;
            if (!audin_server_set_formats(ch.mic,1,&format) || !ch.mic->Open(ch.mic))
                fprintf(stderr,"RDP microphone channel unavailable\n");
            else fprintf(stderr,"RDP microphone requested\n");
        }
    }
    if (!ch.dynamic && WTSVirtualChannelManagerGetDrdynvcState(ch.vcm)==DRDYNVC_STATE_READY) {
        ch.dynamic=true;
        ch.disp=disp_server_context_new(ch.vcm);
        if (ch.disp) {
            ch.disp->rdpcontext=ctx;
            ch.disp->MaxNumMonitors=1;
            ch.disp->MaxMonitorAreaFactorA=4096;
            ch.disp->MaxMonitorAreaFactorB=2160;
            ch.disp->ChannelIdAssigned=disp_id;
            ch.disp->DispMonitorLayout=layout_changed;
            if (ch.disp->Open(ch.disp)) fprintf(stderr,"RDP display control unavailable\n");
        }
        if (freerdp_settings_get_bool(ctx->settings,FreeRDP_SupportGraphicsPipeline)) {
            ch.gfx=rdpgfx_server_context_new(ch.vcm);
            if (ch.gfx) {
                ch.gfx->rdpcontext=ctx;
                ch.gfx->CapsAdvertise=gfx_caps;
                ch.gfx->FrameAcknowledge=acknowledged;
                if (!ch.gfx->Open(ch.gfx)) fprintf(stderr,"RDP graphics unavailable\n");
            }
        }
    }
    if (session.waiting || session.suppressed) return true;
    UINT32 layout=atomic_exchange(&ch.layout,0);
    if (layout && layout!=((session.width<<16)|session.height)) {
        session.width=layout>>16; session.height=layout&65535;
        session.bytes=4*session.width*session.height;
        free(session.frame); free(session.last);
        session.frame=malloc(session.bytes); session.last=malloc(session.bytes);
        if (!session.frame || !session.last ||
            !freerdp_settings_set_uint32(ctx->settings,FreeRDP_DesktopWidth,session.width) ||
            !freerdp_settings_set_uint32(ctx->settings,FreeRDP_DesktopHeight,session.height)) return false;
        session.full=true;
        if (atomic_load(&ch.negotiated)) return gfx_surface();
        session.resizing=true;
        return ctx->update->DesktopResize(ctx);
    }
    if (!ch.surface && atomic_load(&ch.negotiated)) return gfx_surface();
    return true;
}

static void channels_free(void)
{
#ifdef PLANUX_RDP_INTEL
    fprintf(stderr,"RDP Intel frames=%u direct=%u\n",intel.frames,ch.direct);
#endif
#ifdef PLANUX_RDP_AVC
    fprintf(stderr,"RDP AVC frames=%u\n",ch.softwareFrames);
#endif
    frame_release();
    media_close();
    fprintf(stderr,"RDP microphone packets=%u\n",ch.micPackets);
    if (ch.disp) {
        disp_server_context_free(ch.disp);
    }
    if (ch.gfx) rdpgfx_server_context_free(ch.gfx);
    if (ch.vcm && ch.vcm!=INVALID_HANDLE_VALUE) WTSCloseServer(ch.vcm);
}
