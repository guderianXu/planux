// One unprivileged FreeRDP connection per process. The supervisor owns the
// listener and passes only a connected socket and a private control channel.
#define _GNU_SOURCE
#include <freerdp/peer.h>
#include <freerdp/freerdp.h>
#include <winpr/sysinfo.h>
#include <freerdp/crypto/certificate.h>
#include <freerdp/crypto/privatekey.h>
#include <freerdp/codec/planar.h>
#include <freerdp/codec/color.h>
#include <winpr/ntlm.h>
#include <winpr/sam.h>
#include <winpr/ssl.h>
#include <openssl/crypto.h>
#include <errno.h>
#include <signal.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#ifdef PLANUX_RDP_USER_CONFIG
#define CONFIG PLANUX_RDP_USER_CONFIG
#else
#define CONFIG "/etc/planux-rdp/"
#endif
#define SAM CONFIG "accounts"
#define SYSTEM_SAM CONFIG "system-accounts"
static bool system_login;
static struct {
    int broker, display;
    HANDLE displayReady;
    char user[48];
    UINT32 width, height;
    size_t bytes, filled;
    BYTE *frame, *last;
    BITMAP_PLANAR_CONTEXT *codec;
    bool full, waiting, console, resizing, suppressed;
    unsigned pauses, resumes;
    unsigned frames, tiles, events;
} session = { .display = -1 };
#include "channels.h"

static bool valid_name(const char *user)
{
    size_t n = strlen(user);
    return n && n < sizeof(session.user) && strspn(user, "abcdefghijklmnopqrstuvwxyz0123456789_-") == n;
}

// Enrollment reads a separate RDP password on stdin, never on the command line.
static int enroll(const char *name)
{
    char password[256] = {0};
    BYTE verifier[16];
    if (!valid_name(name) || !fgets(password, sizeof password, stdin)) return 1;
    size_t len = strcspn(password, "\r\n");
    if (len < 16 || len >= sizeof password - 1 || !NTOWFv1A(password, len, verifier)) return 1;
    explicit_bzero(password, sizeof password);
    printf("%s:::", name);
    for (size_t i = 0; i < sizeof verifier; ++i) printf("%02x", verifier[i]);
    puts(":::");
    explicit_bzero(verifier, sizeof verifier);
    return 0;
}

// Only the dedicated PAM child reads this frame. Do not pass the delegated
// password to the broker interpreter or put it in argv, files or logs.
static bool system_auth(const char *name, const char *password)
{
    BYTE length = (BYTE)strlen(password);
    char reply = 0;
    return length && dprintf(session.broker, "P %s\n", name)>0 &&
           send(session.broker, &length, 1, MSG_NOSIGNAL)==1 &&
           send(session.broker, password, length, MSG_NOSIGNAL)==length &&
           recv(session.broker, &reply, 1, 0)==1 && reply=='+';
}

static BOOL logon(freerdp_peer *peer, const SEC_WINNT_AUTH_IDENTITY *id, BOOL nla)
{
    (void)id;
    // FreeRDP 3.30 puts the CredSSP delegation into settings at this point.
    rdpSettings *s = peer->context->settings;
    const char *user=freerdp_settings_get_string(s,FreeRDP_Username);
    const char *password=freerdp_settings_get_string(s,FreeRDP_Password);
    if (!nla || !user || !password || !*password || strlen(password)>255 || strlen(user)>=sizeof session.user)
        return FALSE;
    char name[sizeof session.user] = {0};
    for (size_t i = 0; user[i]; ++i) {
        unsigned c = (unsigned char)user[i];
        if (!c || c > 127) return FALSE;
        name[i] = (c >= 'A' && c <= 'Z') ? c + 32 : c;
    }
    if (!valid_name(name)) return FALSE;
    // Bind the delegated account to its own credential, not an RDP client-info name.
    WINPR_SAM *db = SamOpen(system_login ? SYSTEM_SAM : SAM, TRUE);
    if (!db) return FALSE;
    WINPR_SAM_ENTRY *entry = SamLookupUserA(db, name, strlen(name), "", 0);
    BYTE proof[16] = {0};
    BOOL ok = entry && NTOWFv1A(password, strlen(password), proof)
                    && CRYPTO_memcmp(entry->NtHash, proof, sizeof proof) == 0;
    if (ok && system_login) ok = system_auth(name, password);
    freerdp_settings_set_string(s, FreeRDP_Password, NULL);
    explicit_bzero(proof, sizeof proof);
    if (entry) SamFreeEntry(db, entry);
    SamClose(db);
    if (ok) memcpy(session.user, name, sizeof name);
    fprintf(stderr,"RDP identity verified=%d\n",ok);
    return ok;
}

static BOOL connected(freerdp_peer *peer)
{
    return peer->authenticated && session.user[0];
}

static BOOL receive_display(void);
static BOOL activate(freerdp_peer *peer)
{
    rdpSettings *s = peer->context->settings;
    UINT32 w = freerdp_settings_get_uint32(s, FreeRDP_DesktopWidth);
    UINT32 h = freerdp_settings_get_uint32(s, FreeRDP_DesktopHeight);
    fprintf(stderr,"RDP negotiated %ux%u depth=%u\n", w,h,freerdp_settings_get_uint32(s,FreeRDP_ColorDepth));
    if (!session.user[0] || w < 640 || h < 480 || w > 4096 || h > 2160 ||
        freerdp_settings_get_uint32(s, FreeRDP_ColorDepth) != 32) return FALSE;
    session.full = true;
    session.resizing=false;
    if (session.display >= 0) return w == session.width && h == session.height;
    session.width = w;
    session.height = h;
    session.bytes = 4u * w * h;
    session.frame = malloc(session.bytes);
    session.last = malloc(session.bytes);
    session.codec = freerdp_bitmap_planar_context_new(PLANAR_FORMAT_HEADER_RLE | PLANAR_FORMAT_HEADER_NA, 1024, 64);
    if (!session.frame || !session.last || !session.codec) return FALSE;
    if (dprintf(session.broker, "%s %u %u\n", session.user, w, h) < 0) return FALSE;
    return receive_display();
}

static BOOL receive_display(void)
{
    char data, control[CMSG_SPACE(sizeof(int))];
    struct iovec iov = {&data, 1};
    struct msghdr msg = {.msg_iov=&iov,.msg_iovlen=1,.msg_control=control,.msg_controllen=sizeof control};
    if (recvmsg(session.broker, &msg, MSG_CMSG_CLOEXEC) != 1) return FALSE;
    struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
    if (!c || c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS ||
        c->cmsg_len != CMSG_LEN(sizeof(int))) return FALSE;
    memcpy(&session.display, CMSG_DATA(c), sizeof(int));
    session.displayReady=CreateFileDescriptorEvent(NULL,TRUE,FALSE,session.display,WINPR_FD_READ);
    if (!session.displayReady) return FALSE;
    session.console = data == 'C';
    session.waiting = false;
    session.full = true;
    alarm(0);
    fprintf(stderr, "RDP active %ux%u\n", session.width, session.height);
    return TRUE;
}

static BOOL handoff(void)
{
    if (!session.console || !session.frames) return FALSE;
    frame_release();
    media_close();
    ch.initialized=false;
    CloseHandle(session.displayReady);
    session.displayReady=NULL;
    close(session.display);
    session.display = -1;
    alarm(18);
    return write(session.broker,"R",1) == 1 && receive_display();
}

static BOOL input(char kind, UINT16 flags, UINT16 x, UINT16 y)
{
    if (session.display < 0) return TRUE;
    ++session.events;
    return dprintf(session.display, "%c %u %u %u\n", kind, flags, x, y) > 0 || handoff();
}
static BOOL mouse(rdpInput *in, UINT16 flags, UINT16 x, UINT16 y)
{ (void)in; return input('M', flags, x, y); }
static BOOL key(rdpInput *in, UINT16 flags, UINT8 code)
{ (void)in; return input('K', flags, code, 0); }
static BOOL unicode_key(rdpInput *in, UINT16 flags, UINT16 code)
{ (void)in; return input('U', flags, code, 0); }
static BOOL refresh(rdpContext *ctx, BYTE count, const RECTANGLE_16 *areas)
{ (void)ctx; (void)count; (void)areas; session.full = true; return TRUE; }

// MS-RDPBCGR 3.3.5.11.2: Suppress Output is a client request. FreeRDP
// 3.30 initializes this slot with the sender, even on a server peer. Leaving
// it in place echoes the request to mstsc, which rejects it as a protocol error.
static BOOL suppress_output(rdpContext *ctx, BYTE allow, const RECTANGLE_16 *area)
{
    (void)ctx; (void)area;
    if (!allow) {
        if (!session.suppressed && ++session.pauses==1)
            fprintf(stderr,"RDP output paused by client\n");
        session.suppressed=true;
    } else {
        if (session.suppressed && ++session.resumes==1)
            fprintf(stderr,"RDP output resumed by client\n");
        session.suppressed=false;
        // The client may have discarded its surface while minimized.
        session.full=true;
    }
    return TRUE;
}

static void register_output_callbacks(rdpUpdate *update)
{
    update->RefreshRect = refresh;
    update->SuppressOutput = suppress_output;
}

static BOOL present(rdpContext *ctx)
{
    if (ch.surface) {
        freerdp_planar_topdown_image(session.codec,TRUE);
        if (!graphics_frame()) return FALSE;
#ifdef PLANUX_RDP_AVC
        // The client still has the previous image. Do not advance the
        // comparison baseline until the encoder actually produces output.
        if (video.skipped) return TRUE;
#endif
        if (!borrowed_frame()) {
            BYTE *old=session.last;
            session.last=session.frame; session.frame=old;
        }
        session.full=false;
        ++session.frames;
        return TRUE;
    }
    const UINT32 stride = 4 * session.width;
    BYTE compressed[64 * 64 * 4 + 1024];
    // FreeRDP flushes on every BitmapUpdate. Group small tiles into one
    // message while keeping the compressed data alive until the flush.
    BITMAP_DATA tiles[32];
    BYTE payload[sizeof compressed];
    UINT32 used = 0;
    BITMAP_UPDATE update = {.rectangles=tiles};
    for (UINT32 y = 0; y < session.height; y += 64) {
        for (UINT32 x = 0; x < session.width; x += 64) {
            UINT32 w = MIN(64, session.width - x), h = MIN(64, session.height - y);
            size_t off = y * stride + x * 4;
            bool dirty = session.full;
            for (UINT32 i = 0; !dirty && i < h; i++)
                dirty = memcmp(session.frame + off + i * stride, session.last + off + i * stride, 4 * w) != 0;
            if (!dirty) continue;
            UINT32 bytes = sizeof compressed;
            BYTE *buf = freerdp_bitmap_compress_planar(session.codec, session.frame + off,
                PIXEL_FORMAT_BGRX32, w, h, stride, compressed, &bytes);
            if (!buf || !bytes || bytes > sizeof compressed) return FALSE;
            if (update.number && (update.number == 32 ||
                used + bytes + (update.number + 1) * 26 > 15000)) {
                if (!ctx->update->BitmapUpdate(ctx, &update)) return FALSE;
                update.number = used = 0;
            }
            memcpy(payload + used, buf, bytes);
            tiles[update.number++] = (BITMAP_DATA){.destLeft=x,.destTop=y,.destRight=x+w-1,.destBottom=y+h-1,
                .width=w,.height=h,.bitsPerPixel=32,.compressed=TRUE,.bitmapLength=bytes,
                .bitmapDataStream=payload+used,.cbScanWidth=w*4,.cbUncompressedSize=w*h*4,.cbCompMainBodySize=bytes};
            used += bytes;
            session.tiles++;
        }
    }
    if (update.number && !ctx->update->BitmapUpdate(ctx, &update)) return FALSE;
    BYTE *swap = session.last;
    session.last = session.frame;
    session.frame = swap;
    session.full = false;
    ++session.frames;
    return TRUE;
}

// Track ACK latency on the peer thread only. Target ~30 Hz on WANs,
// keeping the traditional two-frame window on LANs and during stalls.
struct frame_pacing {
    struct { UINT32 id; UINT64 time; } sent[8];
    UINT32 observed;
    unsigned latency;
};

static unsigned frame_budget(struct frame_pacing *p, UINT32 ack, UINT64 now)
{
    if (ack!=p->observed) {
        p->observed=ack;
        const unsigned i=ack%8;
        if (p->sent[i].id==ack && p->sent[i].time && now>=p->sent[i].time) {
            UINT64 sample=now-p->sent[i].time;
            if (sample>=200) p->latency=0;
            else p->latency=p->latency ? (3*p->latency+sample)/4 : sample;
        }
    }
    return p->latency>=100 ? 4 : p->latency>=67 ? 3 : 2;
}

static UINT64 idle_deadline(UINT64 next, UINT64 now, UINT64 sent, UINT64 inputTime)
{
    if (now-sent<500 || now-inputTime<500) return next;
    return now+(now-sent<2000 ? 50 : 100);
}

static bool request_frame(UINT64 now,UINT64 *next,UINT64 *deadline,UINT64 *started)
{
    if (dprintf(session.display,"F %u %u\n",session.width,session.height)<0) return false;
    session.waiting=true;
    session.filled=0;
    *started=now;
    // Account for scheduler jitter without building a backlog after stalls.
    UINT64 period=ch.surface ? (session.frames%3 ? 17 : 16) : 25;
#ifdef PLANUX_RDP_INTEL
    // Sample slightly ahead of a 60 Hz producer, but only while we have
    // budget for new frames. Sampling and sending have independent clocks.
    if (ch.pair && intel.ready) period=12;
#endif
    *next=(*next && now<*next+period ? *next : now)+period;
    *deadline=now+12000;
    return true;
}

// FreeRDP 3.33.1 selects HYBRID_EX for mstsc but marks only HYBRID
// as NLA in the peer Logon callback. Require standard CredSSP so
// delegated credentials are verified before granting a desktop.
static BOOL require_standard_nla(rdpSettings *s)
{
    return freerdp_settings_set_bool(s, FreeRDP_RdpSecurity, FALSE) &&
           freerdp_settings_set_bool(s, FreeRDP_TlsSecurity, FALSE) &&
           freerdp_settings_set_bool(s, FreeRDP_ExtSecurity, FALSE) &&
           freerdp_settings_set_bool(s, FreeRDP_NlaSecurity, TRUE);
}

static BOOL serve(freerdp_peer *p)
{
    if (!freerdp_peer_context_new(p)) return FALSE;
    ch.vcm=WTSOpenServerA((LPSTR)p->context);
    if (!ch.vcm || ch.vcm==INVALID_HANDLE_VALUE) return FALSE;
    WTSVirtualChannelManagerSetDVCCreationCallback(ch.vcm,channel_created,NULL);
    rdpSettings *s = p->context->settings;
    rdpPrivateKey *keyfile = freerdp_key_new_from_file_enc(CONFIG "server.key", NULL);
    rdpCertificate *cert = freerdp_certificate_new_from_file(CONFIG "server.crt");
    if (!keyfile || !cert ||
        !freerdp_settings_set_pointer_len(s, FreeRDP_RdpServerRsaKey,keyfile,1) ||
        !freerdp_settings_set_pointer_len(s, FreeRDP_RdpServerCertificate,cert,1) ||
        !freerdp_settings_set_string(s, FreeRDP_NtlmSamFile,system_login ? SYSTEM_SAM : SAM) ||
        !require_standard_nla(s) ||
        // The broker hands us one TCP socket. Never invite mstsc to start
        // a UDP transport or negotiate a message channel we don't service.
        !freerdp_settings_set_bool(s, FreeRDP_SupportMultitransport,FALSE) ||
        !freerdp_settings_set_uint32(s, FreeRDP_MultitransportFlags,0) ||
        !freerdp_settings_set_bool(s, FreeRDP_NetworkAutoDetect,FALSE) ||
        !freerdp_settings_set_bool(s, FreeRDP_SupportHeartbeatPdu,FALSE) ||
        !freerdp_settings_set_bool(s, FreeRDP_SupportGraphicsPipeline,TRUE) ||
        !freerdp_settings_set_bool(s, FreeRDP_SupportDynamicChannels,TRUE) ||
        !freerdp_settings_set_bool(s, FreeRDP_GfxPlanar,TRUE) ||
        !freerdp_settings_set_bool(s, FreeRDP_SupportDisplayControl,TRUE) ||
        !freerdp_settings_set_bool(s, FreeRDP_RemoteFxCodec,FALSE) ||
        !freerdp_settings_set_bool(s, FreeRDP_NSCodec,FALSE) ||
        !freerdp_settings_set_uint32(s, FreeRDP_ColorDepth,32)) return FALSE;
    p->Logon = logon;
    p->PostConnect = connected;
    p->Activate = activate;
    p->context->input->KeyboardEvent = key;
    p->context->input->UnicodeKeyboardEvent = unicode_key;
    p->context->input->MouseEvent = mouse;
    register_output_callbacks(p->context->update);
    if (!p->Initialize(p)) return FALSE;
    UINT64 next = 0, deadline = 0, first=0, lastSent=0;
    UINT64 started=0, initial=0, captureMs=0, encodeMs=0, readyMs=0;
    UINT64 sampleStart=0;
    struct frame_pacing pacing={0};
    unsigned sampleAck=0;
    unsigned recentEvents=0;
    UINT64 lastInput=0;
#ifdef PLANUX_RDP_INTEL
    bool retryMotion=false;
    UINT64 sendClock=0;
#endif
    for (;;) {
        HANDLE handles[34];
        DWORD n = p->GetEventHandles(p, handles, 32);
        if (!n || n > 32) break;
        handles[n++]=WTSVirtualChannelManagerGetEventHandle(ch.vcm);
        DWORD displayIndex=n;
        // While flow-controlled, leave the completed readback in its slot.
        // Poll only the transport so a readable frame cannot spin this loop.
        unsigned budget=ch.pair ? 4 : borrowed_frame() ?
            frame_budget(&pacing,atomic_load(&ch.ack),GetTickCount64()) : 2;
        bool canRead=!ch.surface || atomic_load(&ch.suspendAck) ||
                     ch.serial-atomic_load(&ch.ack)<budget;
        if (session.displayReady && (session.suppressed || (session.waiting && canRead)))
            handles[n++]=session.displayReady;
        DWORD timeout=session.display<0 ? 500 : (session.waiting || session.suppressed) ? 10 : 3;
        if (ch.surface && !session.waiting && !session.resizing && !session.suppressed &&
            (atomic_load(&ch.suspendAck) || ch.serial-atomic_load(&ch.ack)<budget)) {
            UINT64 current=GetTickCount64();
            timeout=next>current ? MIN(10u,next-current) : 0;
        }
        DWORD rc=WaitForMultipleObjects(n,handles,FALSE,timeout);
        if (rc==WAIT_FAILED || (rc<displayIndex && !p->CheckFileDescriptor(p))) break;
        if (session.display < 0) continue;
        // Opening drdynvc before activation permanently consumes its single
        // initialization attempt before the client has joined the channel.
        if (!WTSVirtualChannelManagerCheckFileDescriptor(ch.vcm)) break;
        if (session.resizing) continue;
        if (!channel_step(p->context)) break;
        if (session.resizing) continue;
        // Keep input and virtual channels alive. A capture requested before
        // minimization still owns a reply on the display stream. Drain that
        // one reply below, without presenting it or scheduling another one.
        if (session.suppressed && !session.waiting) {
            // With no outstanding capture, readability means the display
            // has closed (for example, on a greeter to desktop handoff).
            if (rc==displayIndex && !handoff()) break;
            next=0;
            continue;
        }
        UINT64 now = GetTickCount64();
        if (!first) first=now;
        if (session.events!=recentEvents) {
            recentEvents=session.events;
            lastInput=now;
        }
        // Wake an idle desktop on input, layout change or explicit refresh.
        if (next>now+17 && (session.full || now==lastInput)) next=now;
        if (readyMs && (!sampleStart || now-sampleStart>=5000)) {
            unsigned ack=atomic_load(&ch.ack);
            if (sampleStart && ack!=sampleAck) {
                fprintf(stderr,"RDP interval ms=%llu acked=%u avc_total=%u rgb_restores=%u\n",
                    (unsigned long long)(now-sampleStart),ack-sampleAck,ch.softwareFrames,ch.rgbRestores);
            }
            sampleStart=now; sampleAck=ack;
        }
        // Leave time for DVC negotiation before committing a large bitmap.
        if (!ch.surface && now-first<(ch.gfx ? 1200u : 350u)) continue;
        if (!session.suppressed && ch.surface && !atomic_load(&ch.suspendAck) &&
            ch.serial-atomic_load(&ch.ack)>=budget && now-lastSent<350) continue;
        if (!session.waiting && now >= next) {
            if (!request_frame(now,&next,&deadline,&started)) {
                if (handoff()) continue;
                break;
            }
        }
        if (session.waiting) {
            if (now > deadline) break;
            for (int i=0;i<64 && session.filled<session.bytes;i++) {
                ssize_t got=recv(session.display,session.frame+session.filled,
                                 ch.pixels ? 1 : session.bytes-session.filled,MSG_DONTWAIT);
                if (got<0 && (errno==EAGAIN || errno==EINTR)) break;
                if (got<=0) {
                    if (handoff()) break;
                    goto finished;
                }
                if (ch.pixels) {
                    BYTE tag=session.frame[0];
                    if (session.bytes>FRAME_MAX) goto finished;
                    if (ch.pair) {
                        if (tag=='D' || tag=='E') ch.direct++;
                        else if (tag!='P' && tag!='Q') goto finished;
                        ch.slot=tag&1;
                    } else if (tag!='B') goto finished;
#ifdef PLANUX_RDP_INTEL
                    if (!ch.pair || !ch.surface || !ch.avc || intel.failed || !intel.ready)
#endif
                    if (!borrowed_frame())
                        memcpy(session.frame,ch.pixels+ch.slot*FRAME_MAX,session.bytes);
                    session.filled=session.bytes;
                } else session.filled+=got;
            }
            if (!session.waiting) continue;
            if (session.filled == session.bytes) {
                session.waiting = false;
                if (session.suppressed) { next=0; continue; }
                UINT64 before=GetTickCount64();
                captureMs+=before-started;
#ifdef PLANUX_RDP_INTEL
                // Compare before asking Vulkan to reuse the previous slot.
                if (ch.pair && intel.ready && !session.full &&
                    !memcmp(ch.pixels,ch.pixels+FRAME_MAX,session.bytes)) {
                    ++session.frames;
                    // A capture can fall just before the client's next swap.
                    // Resample once while moving; don't spin on a static desktop.
                    if (!retryMotion && before-lastSent<30) {
                        next=before;
                        retryMotion=true;
                    } else if (before-lastSent>500 && before-lastInput>500)
                        next=before+80;
                    continue;
                }
                retryMotion=false;
                if (ch.pair && intel.ready) {
                    // Thirds of a millisecond represent 60 Hz exactly. Keep at
                    // most one frame of credit and never burst after a stall.
                    if (session.full || !sendClock || before*3>sendClock+150)
                        sendClock=before*3;
                    else if (before*3>sendClock+50)
                        sendClock=before*3-50;
                    sendClock+=50;
                    // Capture can start while the encoder consumes the other slot.
                    // Allow up to one frame of lead, then pace the next request.
                    const UINT64 due=sendClock/3;
                    if (next+14<due) next=due-14;
                }
#endif
                // Do not release a borrowed software slot until present finishes.
                if (ch.pixels && !borrowed_frame() && ch.surface && before+(ch.pair?7:0)>=next && !session.full &&
                    !atomic_load(&ch.layout) &&
                    !request_frame(before,&next,&deadline,&started)) {
                    if (handoff()) continue;
                    break;
                }
                unsigned previous=ch.sent;
                if (!present(p->context)) break;
                UINT64 after=GetTickCount64();
                encodeMs+=after-before;
                if (!initial) initial=after-first;
                if (!readyMs && atomic_load(&ch.ack)) readyMs=after-first;
                if (ch.sent!=previous) {
                    lastSent=after;
                    unsigned index=ch.serial%8;
                    pacing.sent[index].id=ch.serial;
                    pacing.sent[index].time=after;
                } else if (borrowed_frame() && !session.waiting) {
                    next=idle_deadline(next,after,lastSent,lastInput);
                }
                // A protected screen has no shared buffer. Avoid copying
                // the entire login image at 60 Hz while waiting for input.
                if (ch.secureScreen && after-lastInput>500 && !session.waiting)
                    next=after+80;
            }
        }
    }
finished:
    if (session.pauses)
        fprintf(stderr,"RDP output pauses=%u resumes=%u\n",session.pauses,session.resumes);
    fprintf(stderr,"RDP timings initial=%llu acked=%llu capture=%llu encode=%llu ms\n",
        (unsigned long long)initial,(unsigned long long)readyMs,
        (unsigned long long)captureMs,(unsigned long long)encodeMs);
    fprintf(stderr,"RDP ended ms=%llu captures=%u gfx=%u ack=%u tiles=%u input_events=%u audio_blocks=%u clipboard=%u/%u\n",
            (unsigned long long)(first ? GetTickCount64()-first : 0),session.frames,ch.sent,atomic_load(&ch.ack),
            session.tiles,session.events,ch.blocks,ch.imported,ch.exported);
    return session.frames > 0;
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
    if (!winpr_InitializeSSL(WINPR_SSL_INIT_DEFAULT)) return 1;
    if (argc == 3 && !strcmp(argv[1], "--enroll")) return enroll(argv[2]);
    system_login = argc == 4 && !strcmp(argv[3], "--system");
    if (!system_login && argc != 3) return 2;
    if (!WTSRegisterWtsApiFunctionTable(FreeRDP_InitWtsApi())) return 1;
    // mstsc can hold the connection open while its user checks the
    // certificate and enters credentials. The broker also limits peers.
#ifdef PLANUX_RDP_USER_CONFIG
    // The per-user listener allows two minutes for interactive mstsc prompts.
    alarm(120);
#else
    alarm(system_login ? 125 : 40);
#endif
    session.broker = atoi(argv[2]);
    freerdp_peer *p = freerdp_peer_new(atoi(argv[1]));
    if (!p) return 1;
    BOOL ok = serve(p);
    channels_free();
    free_planar_helpers();
    if (session.displayReady) CloseHandle(session.displayReady);
    if (session.display>=0) close(session.display);
    free(session.frame); free(session.last);
    if (session.codec) freerdp_bitmap_planar_context_free(session.codec);
    if (p->context) {
        if (p->Disconnect) p->Disconnect(p);
        freerdp_peer_context_free(p);
    }
    freerdp_peer_free(p);
    return ok ? 0 : 1;
}
