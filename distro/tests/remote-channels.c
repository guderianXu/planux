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
int main(void)
{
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
