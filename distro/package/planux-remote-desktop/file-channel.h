// Network callbacks are serialized by the CLIPRDR worker. Bulk data never
// enters the compositor, frame polling loop or the audio socket.
#define FILE_FORMAT 0xc101u
#define DESCRIPTOR 592u
#define FILE_CHUNK (1024u*1024u)
#define FILE_ENTRIES 16384u
static UINT32 file_word(const BYTE *p)
{
    UINT32 value;
    memcpy(&value,p,4);
    return le32toh(value);
}
static UINT64 file_size(const BYTE *list,UINT32 index)
{
    const BYTE *f=list+4+index*DESCRIPTOR;
    if (file_word(f+36)&0x10) return 0;
    return ((UINT64)file_word(f+64)<<32)|file_word(f+68);
}
static bool validate_files(const BYTE *list,UINT32 n,bool huge)
{
    if (n<4) return false;
    UINT32 count=file_word(list);
    if (!count || count>FILE_ENTRIES || n!=4+count*DESCRIPTOR) return false;
    for (UINT32 i=0;i<count;i++) {
        const BYTE *f=list+4+i*DESCRIPTOR;
        UINT32 attr=file_word(f+36);
        if ((attr&0x400) || (!(attr&0x10) && (!(file_word(f)&4) ||
            (!huge && file_word(f+64)) || file_size(list,i)>INT64_MAX))) return false;
        unsigned j=72,part=72;
        for (;j<DESCRIPTOR;j+=2) {
            if (f[j+1]) continue;
            if (f[j]=='\\' || !f[j]) {
                if (j==part || (!f[j-1] && (f[j-2]=='.' || f[j-2]==' '))) return false;
                if (!f[j]) break;
                part=j+2;
            } else if (f[j]=='/' || f[j]==':' || f[j]<32) return false;
        }
        if (j==DESCRIPTOR) return false;
    }
    return true;
}

static bool file_io(void *buf,UINT32 size,bool sending)
{
    BYTE *p=buf;
    while (size) {
        ssize_t n=sending ? send(ch.fileFd,p,size,MSG_NOSIGNAL) : recv(ch.fileFd,p,size,0);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) return false;
        p+=n;
        size-=(UINT32)n;
    }
    return true;
}
static bool file_call(char tag,const BYTE *data,UINT32 n,BYTE *out,UINT32 expected)
{
    if (ch.fileFd<0) return false;
    BYTE header[5]={(BYTE)tag};
    UINT32 le=htole32(n);
    memcpy(header+1,&le,4);
    if (!file_io(header,5,true) || !file_io((void *)data,n,true) || !file_io(&le,4,false))
        goto broken;
    if (le32toh(le)==UINT32_MAX) return false;
    if (le32toh(le)==expected && file_io(out,expected,false)) return true;
broken:
    // A partial request cannot be retried on the same byte stream.
    shutdown(ch.fileFd,SHUT_RDWR);
    return false;
}
static void cancel_files(void)
{
    if (ch.files) file_call('X',NULL,0,NULL,0);
    free(ch.files);ch.files=NULL;
}
static bool begin_files(CliprdrServerContext *c,const BYTE *list,UINT32 n)
{
    if (!validate_files(list,n,c->hasHugeFileSupport)) {
        fprintf(stderr,"RDP unsupported file manifest (%u bytes)\n",n);
        return false;
    }
    cancel_files();
    ch.files=malloc(n);
    if (!ch.files) return false;
    memcpy(ch.files,list,n);
    ch.fileCount=file_word(list);
    ch.fileReceived=ch.fileIndex=0;
    if (!file_call('B',list,n,NULL,0)) {
        fprintf(stderr,"RDP file staging refused\n");
        cancel_files();
        return false;
    }
    return true;
}
static UINT next_file(CliprdrServerContext *c)
{
    while (ch.files && ch.fileIndex<ch.fileCount) {
        UINT64 remaining=file_size(ch.files,ch.fileIndex)-ch.fileReceived;
        if (!remaining) {ch.fileIndex++;ch.fileReceived=0;continue;}
        ch.chunk=(UINT32)MIN(remaining,FILE_CHUNK);
        CLIPRDR_FILE_CONTENTS_REQUEST req={.common.msgType=CB_FILECONTENTS_REQUEST,
            .streamId=++ch.streamId,.listIndex=ch.fileIndex,.dwFlags=FILECONTENTS_RANGE,
            .nPositionLow=(UINT32)ch.fileReceived,.nPositionHigh=(UINT32)(ch.fileReceived>>32),
            .cbRequested=ch.chunk};
        return c->ServerFileContentsRequest(c,&req);
    }
    if (ch.files) {
        bool ok=file_call('D',NULL,0,NULL,0);
        fprintf(stderr,"RDP file import entries=%u complete=%d\n",ch.fileCount,ok);
        free(ch.files);ch.files=NULL;
    }
    return 0;
}
static UINT file_received(CliprdrServerContext *c,const CLIPRDR_FILE_CONTENTS_RESPONSE *r)
{
    if (!ch.files || r->streamId!=ch.streamId) return 0;
    if (!(r->common.msgFlags&CB_RESPONSE_OK) || !r->requestedData || !r->cbRequested ||
        r->cbRequested>ch.chunk || !file_call('W',r->requestedData,r->cbRequested,NULL,0)) {
        fprintf(stderr,"RDP file import cancelled\n");
        cancel_files();return 0;
    }
    ch.fileReceived+=r->cbRequested;
    return next_file(c);
}
static UINT file_requested(CliprdrServerContext *c,const CLIPRDR_FILE_CONTENTS_REQUEST *r)
{
    CLIPRDR_FILE_CONTENTS_RESPONSE p={.common={.msgType=CB_FILECONTENTS_RESPONSE,.msgFlags=CB_RESPONSE_FAIL},
        .streamId=r->streamId};
    pthread_mutex_lock(&ch.lock);
    bool valid=ch.local && ch.localFormat==FILE_FORMAT && r->listIndex<file_word(ch.local);
    UINT64 size=valid ? file_size(ch.local,r->listIndex) : 0;
    UINT32 generation=ch.localGeneration;
    pthread_mutex_unlock(&ch.lock);
    UINT64 sizeLE=htole64(size);
    BYTE *buf=NULL;
    UINT64 offset=((UINT64)r->nPositionHigh<<32)|r->nPositionLow;
    if (valid && r->dwFlags==FILECONTENTS_SIZE) {
        p.requestedData=(const BYTE *)&sizeLE;
        p.cbRequested=8;p.common.msgFlags=CB_RESPONSE_OK;
    } else if (valid && r->dwFlags==FILECONTENTS_RANGE && offset<=size) {
        UINT32 n=(UINT32)MIN(size-offset,MIN(FILE_CHUNK,r->cbRequested));
        UINT32 req[]={htole32(generation),htole32(r->listIndex),htole32(r->nPositionLow),
                      htole32(r->nPositionHigh),htole32(n)};
        buf=malloc(n?n:1);
        if (buf && (!n || file_call('R',(const BYTE *)req,sizeof req,buf,n))) {
            p.requestedData=buf;
            p.cbRequested=n;
            p.common.msgFlags=CB_RESPONSE_OK;
        }
    }
    UINT rc=c->ServerFileContentsResponse(c,&p);
    free(buf);
    return rc;
}
