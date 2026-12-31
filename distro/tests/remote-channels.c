// Exercise the actual peer callbacks with synthetic payloads and no listener.
#define main peer_entry
#include "../package/planux-remote-desktop/peer.c"
#undef main
#include <assert.h>
#include <freerdp/transport_io.h>

static unsigned writes;
static int count_write(rdpTransport *transport, wStream *s)
{
    (void)transport;
    ++writes;
    size_t n=Stream_GetPosition(s);
    fprintf(stderr,"unexpected server PDU: bytes=%zu subtype=%02x\n",n,
            n>=33 ? Stream_Buffer(s)[29] : 0);
    return (int)n;
}

static void test_suppress_output(void)
{
    assert(winpr_InitializeSSL(WINPR_SSL_INIT_DEFAULT));
    int sockets[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM,0,sockets));
    freerdp_peer *p=freerdp_peer_new(sockets[0]);
    assert(p && freerdp_peer_context_new(p));
    rdpContext *ctx=p->context;
    // Reproduce the server default that selected HYBRID_EX for Windows.
    assert(freerdp_settings_set_bool(ctx->settings, FreeRDP_ExtSecurity, TRUE));
    assert(require_standard_nla(ctx->settings));
    assert(!freerdp_settings_get_bool(ctx->settings, FreeRDP_ExtSecurity));
    assert(!freerdp_settings_get_bool(ctx->settings, FreeRDP_RdpSecurity));
    assert(!freerdp_settings_get_bool(ctx->settings, FreeRDP_TlsSecurity));
    assert(freerdp_settings_get_bool(ctx->settings, FreeRDP_NlaSecurity));
    assert(freerdp_settings_set_bool(ctx->settings,FreeRDP_SuppressOutput,TRUE));
    rdpTransportIo io=*freerdp_get_io_callbacks(ctx);
    io.WritePdu=count_write;
    assert(freerdp_set_io_callbacks(ctx,&io));
    register_output_callbacks(ctx->update);
    RECTANGLE_16 area={.right=959,.bottom=539};
    for (unsigned i=1;i<=3;i++) {
        session.full=false;
        assert(ctx->update->SuppressOutput(ctx,0,NULL));
        assert(ctx->update->SuppressOutput(ctx,0,NULL));
        assert(!writes && session.suppressed && session.pauses==i);
        assert(ctx->update->RefreshRect(ctx,1,&area));
        assert(session.suppressed);
        session.full=false;
        assert(ctx->update->SuppressOutput(ctx,1,&area));
        assert(!writes && !session.suppressed && session.full && session.resumes==i);
    }
    freerdp_peer_context_free(p);
    freerdp_peer_free(p);
    close(sockets[1]);
    puts("RDP minimize/restore without echo passed");
}

static unsigned requests;
static UINT request(CliprdrServerContext *ctx, const CLIPRDR_FORMAT_DATA_REQUEST *req)
{
    (void)ctx;
    assert(req->requestedFormatId==CF_UNICODETEXT);
    requests++;
    return 0;
}
static UINT reply(CliprdrServerContext *ctx, const CLIPRDR_FORMAT_LIST_RESPONSE *r)
{
    (void)ctx;
    assert(r->common.msgFlags==CB_RESPONSE_OK);
    return 0;
}
static UINT samples(RdpsndServerContext *ctx, const void *buf, size_t frames, UINT16 stamp)
{
    (void)ctx; (void)stamp;
    assert(frames==960 && ((const BYTE *)buf)[0]==42);
    return 0;
}
static unsigned strips, lastWidth, lastHeight;
static UINT start_frame(RdpgfxServerContext *ctx, const RDPGFX_START_FRAME_PDU *p)
{
    assert(ctx==ch.gfx && p->frameId==ch.serial);
    return 0;
}
static UINT end_frame(RdpgfxServerContext *ctx, const RDPGFX_END_FRAME_PDU *p)
{
    assert(ctx==ch.gfx && p->frameId==ch.serial);
    return 0;
}
static UINT strip(RdpgfxServerContext *ctx, const RDPGFX_SURFACE_COMMAND *cmd)
{
    assert(ctx==ch.gfx && cmd->length && cmd->data);
    ++strips;
    lastWidth=cmd->width;
    lastHeight=cmd->height;
    return 0;
}

static void test_shared_planar(void)
{
    struct frame_pacing pace={0};
    assert(frame_budget(&pace,0,100)==2);
    pace.sent[1].id=1; pace.sent[1].time=100;
    assert(frame_budget(&pace,1,205)==4);
    pace.sent[2].id=2; pace.sent[2].time=210;
    assert(frame_budget(&pace,2,230)==3);
    pace.sent[3].id=3; pace.sent[3].time=250;
    assert(frame_budget(&pace,3,600)==2);
    assert(idle_deadline(3001,3000,100,100)==3100);
    assert(idle_deadline(3001,3000,100,2999)==3001);
    assert(idle_deadline(3001,3000,2400,100)==3050);

    RdpgfxServerContext gfx={.StartFrame=start_frame,.EndFrame=end_frame,.SurfaceCommand=strip};
    ch.gfx=&gfx; ch.surface=true;
    session.width=1031; session.height=1027;
    session.bytes=4*session.width*session.height;
    BYTE *pixels=calloc(1,session.bytes);
    ch.pixels=pixels;
    session.last=malloc(session.bytes);
    session.codec=freerdp_bitmap_planar_context_new(PLANAR_FORMAT_HEADER_RLE|PLANAR_FORMAT_HEADER_NA,1024,64);
    assert(session.codec && pixels && session.last && borrowed_frame());
    session.full=true;
    assert(present(NULL) && strips==34 && ch.sent==1);
    assert(present(NULL) && strips==34 && ch.sent==1);
    pixels[session.bytes-4]=42;
    assert(present(NULL) && strips==35 && lastWidth==7 && lastHeight==3);
    pixels[0]=pixels[64*4]=1;
    assert(present(NULL) && strips==36 && lastWidth==128 && lastHeight==64);
    assert(!memcmp(pixels,session.last,session.bytes));
    assert(present(NULL) && strips==36 && ch.sent==3);
    ch.pair=true; assert(!borrowed_frame()); ch.pair=false;
    ch.avc=true; assert(borrowed_frame()); ch.avc=false;
    freerdp_bitmap_planar_context_free(session.codec);
    free_planar_helpers();
    free(session.last); free(pixels);
    session.codec=NULL; session.last=NULL; session.frames=session.tiles=0;
    ch.gfx=NULL; ch.surface=false; ch.pixels=NULL; ch.sent=ch.serial=0;
}

#ifdef PLANUX_RDP_AVC
#include <freerdp/primitives.h>
static ISVCDecoder *decoder;
static BITMAP_PLANAR_CONTEXT *reader;
static BYTE *desktop;

// Reconstruct the client surface, including narrow edge fragments. A single
// missed tile leaves a different shade on a previously AVC-encoded background.
static UINT decode_strip(RdpgfxServerContext *ctx,const RDPGFX_SURFACE_COMMAND *cmd)
{
    const UINT32 stride=4*session.width;
    assert(cmd->left+cmd->width<=session.width && cmd->top+cmd->height<=session.height);
    if (cmd->codecId==RDPGFX_CODECID_PLANAR) {
        assert(freerdp_bitmap_decompress_planar(reader,cmd->data,cmd->length,
            cmd->width,cmd->height,desktop,PIXEL_FORMAT_BGRX32,stride,
            cmd->left,cmd->top,cmd->width,cmd->height,FALSE));
    } else {
        assert(cmd->codecId==RDPGFX_CODECID_UNCOMPRESSED && cmd->length==cmd->width*cmd->height*4);
        for (UINT32 row=0;row<cmd->height;row++)
            memcpy(desktop+(cmd->top+row)*stride+4*cmd->left,cmd->data+row*cmd->width*4,cmd->width*4);
    }
    return strip(ctx,cmd);
}

static UINT decode_video(RdpgfxServerContext *ctx,const RDPGFX_SURFACE_COMMAND *cmd,
                         const RDPGFX_START_FRAME_PDU *begin,const RDPGFX_END_FRAME_PDU *end)
{
    assert(ctx==ch.gfx && begin->frameId==ch.serial && end->frameId==ch.serial);
    assert(cmd->codecId==RDPGFX_CODECID_AVC420 && cmd->extra);
    const RDPGFX_AVC420_BITMAP_STREAM *stream=cmd->extra;
    SBufferInfo info={0};
    BYTE *planes[3]={0};
    assert((*decoder)->DecodeFrameNoDelay(decoder,stream->data,stream->length,planes,&info)==0);
    assert(info.iBufferStatus==1 && planes[0]);
    assert(info.UsrData.sSystemBuffer.iWidth==(int)session.width);
    assert(info.UsrData.sSystemBuffer.iHeight==(int)session.height);
    // Use the RDP client's conversion, not the inverse of the encoder's
    // swscale settings. A symmetric but wrong video range hides color shifts.
    const BYTE *yuv[]={planes[0],planes[1],planes[2]};
    const int *step=info.UsrData.sSystemBuffer.iStride;
    const UINT32 strides[]={step[0],step[1],step[1]};
    const prim_size_t size={session.width,session.height};
    assert(primitives_get()->YUV420ToRGB_8u_P3AC4R(yuv,strides,desktop,session.width*4,
        PIXEL_FORMAT_BGRX32,&size)==PRIMITIVES_SUCCESS);
    return 0;
}

static void test_motion_video(void)
{
    RdpgfxServerContext gfx={.StartFrame=start_frame,.EndFrame=end_frame,.SurfaceCommand=decode_strip,
                             .SurfaceFrameCommand=decode_video};
    SDecodingParam params={.sVideoProperty={sizeof(SVideoProperty),VIDEO_BITSTREAM_AVC}};
    assert(!WelsCreateDecoder(&decoder) && !(*decoder)->Initialize(decoder,&params));
    ch.gfx=&gfx; ch.surface=ch.avc=true;
    session.width=1090; session.height=482; session.bytes=4*session.width*session.height;
    BYTE *pixels=calloc(1,session.bytes);
    ch.pixels=pixels;
    session.last=malloc(session.bytes);
    desktop=calloc(1,session.bytes);
    reader=freerdp_bitmap_planar_context_new(PLANAR_FORMAT_HEADER_RLE|PLANAR_FORMAT_HEADER_NA,1024,64);
    session.codec=freerdp_bitmap_planar_context_new(PLANAR_FORMAT_HEADER_RLE|PLANAR_FORMAT_HEADER_NA,1024,64);
    assert(session.codec && reader && desktop && pixels && session.last && borrowed_frame());
    session.full=true; strips=0;
    // Sample uniform interiors before any lossless refresh. Black/white
    // expose range errors, saturated colors distinguish BT.601 from BT.709.
    static const BYTE colors[][4]={
        {0,0,0,255},{24,24,24,255},{43,43,43,255},{128,128,128,255},
        {255,255,255,255},{234,123,16,255},{43,76,229,255},{24,24,24,255}
    };
    for (unsigned i=0;i<ARRAYSIZE(colors);i++) {
        for (size_t j=0;j<session.bytes;j+=4) memcpy(pixels+j,colors[i],4);
        assert(present(NULL) && ch.sent==i+1 && !strips && video.refineDue);
        assert(!memcmp(session.last,pixels,session.bytes));
        const size_t center=4*((session.height/2)*session.width+session.width/2);
        for (unsigned c=0;c<3;c++) assert(abs(desktop[center+c]-colors[i][c])<=4);
    }
    // A small change must not punch an RGB tile into the video surface or
    // postpone the deadline. No change must not emit a duplicate video frame.
    video.refineDue=GetTickCount64()+5000;
    const UINT64 due=video.refineDue;
    assert(present(NULL) && ch.sent==8 && !strips);
    pixels[session.bytes-4]^=1;
    assert(present(NULL) && !strips && ch.softwareFrames==9 && video.refineDue==due);
    // Reverse at the deadline. The new video supersedes the old refresh.
    video.refineDue=1;
    for (size_t i=0;i<session.bytes;i+=4) {
        pixels[i]=26; pixels[i+1]=25; pixels[i+2]=24; pixels[i+3]=255;
    }
    assert(present(NULL) && !strips && video.refineDue>1 && ch.softwareFrames==10);
    // Even with two unacknowledged frames, restore the latest pixels in one
    // frame, not one rectangle per ACK. Include a change at the bottom edge.
    atomic_store(&ch.ack,ch.serial-2);
    const UINT32 before=ch.serial;
    pixels[session.bytes-4]=222;
    pixels[session.width*4+2]=150;
    video.refineDue=1;
    assert(present(NULL) && !video.refineDue && strips==16 && ch.serial==before+1 && ch.rgbRestores==1);
    for (size_t i=0;i<session.bytes;i+=4) assert(!memcmp(desktop+i,pixels+i,3));
    assert(present(NULL) && strips==16 && ch.sent==11);
    pixels[session.bytes-4]^=1;
    assert(present(NULL) && strips==17 && lastWidth==2 && lastHeight==34);
    assert(desktop[session.bytes-4]==pixels[session.bytes-4]);
    // A blinking caret crossing a 64-row boundary must repaint only the two
    // adjacent tiles without changing the shade around the glyph.
    for (unsigned blink=0;blink<2;blink++) {
        for (unsigned y=250;y<268;y++) pixels[4*(y*session.width+640)]^=255;
        assert(present(NULL) && strips==19+2*blink && lastWidth==64 && lastHeight==64);
        for (size_t j=0;j<session.bytes;j+=4) assert(!memcmp(desktop+j,pixels+j,3));
    }
    ch.secureScreen=session.full=true;
    assert(present(NULL) && strips==37 && !video.refineDue && ch.rgbRestores==1);
    freerdp_bitmap_planar_context_free(reader);
    free(desktop);
    ch.secureScreen=false;
    video_reset();
    (*decoder)->Uninitialize(decoder);
    WelsDestroyDecoder(decoder);
    freerdp_bitmap_planar_context_free(session.codec);
    free_planar_helpers();
    free(session.last); free(pixels);
    session.codec=NULL; session.last=NULL; session.frames=session.tiles=0;
    ch.gfx=NULL; ch.surface=ch.avc=false; ch.pixels=NULL; ch.sent=ch.serial=0;
    atomic_store(&ch.ack,0);
    puts("RDP AVC color range, reversal, RGB restoration, caret tiles and protected fallback passed");
}
#endif

int main(void)
{
    test_shared_planar();
#ifdef PLANUX_RDP_AVC
    test_motion_video();
#endif
    test_suppress_output();
    DISPLAY_CONTROL_MONITOR_LAYOUT monitor={.Width=960,.Height=540};
    DISPLAY_CONTROL_MONITOR_LAYOUT_PDU layout={.NumMonitors=1,.Monitors=&monitor};
    layout_changed(NULL,&layout);
    assert(atomic_exchange(&ch.layout,0)==((960u<<16)|540u));
    monitor.Width=4097;
    layout_changed(NULL,&layout);
    monitor.Width=640;
    layout.NumMonitors=2;
    layout_changed(NULL,&layout);
    assert(!atomic_load(&ch.layout));

    CliprdrServerContext clip={.ServerFormatListResponse=reply,.ServerFormatDataRequest=request};
    CLIPRDR_FORMAT f={.formatId=CF_UNICODETEXT};
    CLIPRDR_FORMAT_LIST list={.numFormats=1,.formats=&f};
    assert(!offered(&clip,&list) && !offered(&clip,&list) && requests==1);
    BYTE input[]={0x2d,0x4e,0x87,0x65,0,0};
    CLIPRDR_FORMAT_DATA_RESPONSE resp={.common={.msgFlags=CB_RESPONSE_OK,.dataLen=sizeof input},
                                       .requestedFormatData=input};
    assert(!received(&clip,&resp) && !ch.remote && requests==2);
    assert(!received(&clip,&resp) && ch.remoteSize==4 && !memcmp(ch.remote,input,4));
    int sockets[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM,0,sockets));
    ch.fd=sockets[0];
    assert(media_pump());
    BYTE text[9];
    assert(read(sockets[1],text,sizeof text)==9 && text[0]=='C' && text[1]==4 && !memcmp(text+5,input,4));
    assert(!offered(&clip,&list));
    resp.common.dataLen=5;
    assert(!received(&clip,&resp) && !ch.remote);

    BYTE files[4+DESCRIPTOR]={1};
    files[4]=4; files[4+68]=3; files[4+72]='x';
    assert(validate_files(files,sizeof files,true));
    assert(!validate_files(files,sizeof files-1,true));
    files[4+72]='/';
    assert(!validate_files(files,sizeof files,true));
    files[4+72]='x'; files[4+64]=1;
    assert(!validate_files(files,sizeof files,false));
    assert(validate_files(files,sizeof files,true) && file_size(files,0)==4294967299ULL);
    files[4+64]=0; files[4+36]=0x10;
    assert(validate_files(files,sizeof files,true) && !file_size(files,0));
    files[4+74]='\\'; files[4+76]='.';files[4+78]='.';
    assert(!validate_files(files,sizeof files,true));

    BYTE pcm[]={1,2,3,4};
    wStream *sample=Stream_New(pcm,sizeof pcm);
    SNDIN_DATA mic={.Data=sample};
    assert(sample && !microphone_data(NULL,&mic) && media_pump());
    BYTE packet[9];
    assert(read(sockets[1],packet,sizeof packet)==9 && packet[0]=='M' &&
           packet[1]==4 && !memcmp(packet+5,pcm,4));
    Stream_Free(sample,FALSE);

    RdpsndServerContext sound={.SendSamples=samples};
    ch.sound=&sound;
    ch.audioStarted=true;
    BYTE block[3845]={'A',0,15,0,0,42};
    assert(write(sockets[1],block,7)==7 && media_pump() && ch.blocks==0);
    assert(write(sockets[1],block+7,sizeof block-7)==sizeof block-7 && media_pump() && ch.blocks==1);
    ch.sound=NULL;
    close(sockets[1]);
    media_close();
    puts("RDP resize, clipboard sequencing, UTF-16, file bounds, microphone and playback passed");
    return 0;
}
