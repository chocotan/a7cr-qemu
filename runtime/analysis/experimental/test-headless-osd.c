/* SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "headless-osd.c"
#include <assert.h>
static unsigned int frames;
static int fail_frame;
static const char *snapshot_path;
static void quiet(const char *tag,const char *text){(void)tag;(void)text;}
static int frame(struct hosd_frame *f,unsigned char *pixels){
    if(fail_frame)return -1;
    f->physical=0x43a534100;memset(pixels,++frames,HOSD_PIXELS);return 0;
}
static void verify_snapshot(unsigned long sequence,unsigned char pixel){
    FILE *f=fopen(snapshot_path,"rb");assert(f);
    unsigned char *bytes=malloc(HOSD_BYTES);assert(bytes);
    assert(fread(bytes,1,HOSD_BYTES,f)==HOSD_BYTES && fgetc(f)==EOF);assert(!fclose(f));
    unsigned long saved_hash;memcpy(&saved_hash,bytes+40,8);put64(bytes+40,0);
    assert(hosd_hash(bytes,HOSD_BYTES)==saved_hash && !memcmp(bytes,"HOSDAP02",8));
    assert(u32(bytes+8)==sequence && u32(bytes+120)==sequence && u32(bytes+16)==0x402);
    assert(u32(bytes+48)==HOSD_PIXELS && u32(bytes+52)==sizeof(struct hosd_metadata));
    for(unsigned long i=HOSD_HEADER+sizeof(struct hosd_metadata);i<HOSD_BYTES;i++)assert(bytes[i]==pixel);
    free(bytes);
}
/* Synthetic low-address libObj/manager/fb/bitmap; native callbacks never access hardware. */
static unsigned char *lib,*fb,*bitmap;
static unsigned char source_pixels[HOSD_PIXELS];
static unsigned char *captured_pixels;
static unsigned held,waits,reads,rasters;
static int fault;
static char calls[40];static unsigned ncalls;
enum {BAD_PHYSICAL=1,BAD_ROWS,BAD_SIZE,NULL_BITS,RETRY_BUSY};
static void event(char c){assert(ncalls+1<sizeof calls);calls[ncalls++]=c;calls[ncalls]=0;}
static void object(void *p,unsigned locks){assert(p==bitmap && held==locks);}
static int wait_sem(unsigned sid,unsigned timeout){
    assert(sid==0x123456 && !timeout && !held);waits++;
    if(fault==RETRY_BUSY && waits==1)return -1022;
    event('W');held=1;return 0;
}
static int signal_sem(unsigned sid){assert(sid==0x123456 && held==1);event('S');held=0;return 0;}
static int addref(void *p){object(p,1);event('A');held|=2;return 0;}
static int read_lock(void *p,int timeout,const void **bits){
    object(p,3);assert(!timeout);reads++;
    if(fault==RETRY_BUSY && reads==1)return -1;
    event('R');held|=4;*bits=fault==NULL_BITS?0:source_pixels;return 0;
}
static int read_unlock(void *p){object(p,7);event('r');held&=~4U;return 0;}
static int release(void *p){object(p,3);event('a');held&=~2U;return 0;}
static int raster_lock(void){
    assert(held==7);rasters++;
    if(fault==RETRY_BUSY && rasters==1)return 16;
    event('T');held|=8;return 0;
}
static int raster_unlock(void){
    assert(held==15);event('t');
    if(!fault || fault==RETRY_BUSY)assert(!memcmp(captured_pixels,source_pixels,HOSD_PIXELS));
    held&=~8U;return 0;
}
static int physical(void *p,unsigned long *value){object(p,15);event('P');*value=0x43a534100+(fault==BAD_PHYSICAL?2:0);return 0;}
static int row_pixels(void *p,short *value){object(p,15);event('G');*value=fault==BAD_ROWS?639:640;return 0;}
static int bitmap_size(void *p,unsigned long *value){object(p,15);event('Z');*value=HOSD_PIXELS-(fault==BAD_SIZE?2:0);return 0;}
static void capture_case(int expected,const char *order){
    struct hosd_native api={wait_sem,signal_sem,addref,read_lock,read_unlock,release,
        physical,row_pixels,bitmap_size,raster_lock,raster_unlock,quiet};
    struct hosd_frame request={0x402,640,480,1,0};
    held=waits=reads=rasters=ncalls=0;calls[0]=0;memset(captured_pixels,0,HOSD_PIXELS);
    assert(hosd_capture_frame((unsigned long)lib,&api,&request,captured_pixels)==expected);
    if(held || strcmp(calls,order))fprintf(stderr,"fault=%d held=%u calls=%s expected=%s\n",fault,held,calls,order);
    assert(!held && !strcmp(calls,order));
    if(!expected)assert(request.physical==0x43a534100);
    else for(unsigned i=0;i<HOSD_PIXELS;i++)assert(!captured_pixels[i]);
}
static void native_abi_test(void){
    lib=mmap((void *)0x10000000,0x300000,3,0x22,-1,0);
    assert(lib!=(void *)-1 && (unsigned long)lib+0x300000<0x8000000000UL);
    unsigned char *manager=lib+0x2ec000;fb=lib+0x2ed000;bitmap=lib+0x2ee000;
    put64(lib+0x2ebde0,(unsigned long)manager);put64(manager+8,(unsigned long)fb);
    put32(fb+8,640U|(480U<<16));put32(fb+12,1);put32(fb+0x98,0x123456);
    for(unsigned i=0x20;i<=0x40;i+=0x20){
        put64(fb+i,(unsigned long)bitmap);put32(fb+i+0x10,0x402);put64(fb+i+0x18,0x43a534100);
    }
    put64(fb+0x68,(unsigned long)(fb+0x20));put64(fb+0x70,(unsigned long)(fb+0x40));
    put64(bitmap,(unsigned long)lib+0x26d210);
    captured_pixels=malloc(HOSD_PIXELS);assert(captured_pixels);memset(source_pixels,0x5a,HOSD_PIXELS);
    capture_case(0,"WARTPGZtraS");
    fault=RETRY_BUSY;capture_case(0,"WARTPGZtraS");assert(waits==2 && reads==2 && rasters==2);fault=0;
    put64(fb+0x68,(unsigned long)(fb+0x40));put64(fb+0x70,(unsigned long)(fb+0x20));capture_case(0,"WARTPGZtraS");
    put64(bitmap,(unsigned long)lib+0x26d1e8);capture_case(-1,"WS"); /* RTTI is not a vptr. */
    put64(bitmap,(unsigned long)lib+0x254630);capture_case(-1,"WS");
    put64(bitmap,(unsigned long)lib+0x26d210);
    put32(fb+0x50,0x403);capture_case(-1,"WS");put32(fb+0x50,0x402);
    put64(fb+0x70,(unsigned long)(fb+0x40));capture_case(-1,"WS");put64(fb+0x70,(unsigned long)(fb+0x20));
    put32(fb+12,2);capture_case(-1,"WS");put32(fb+12,1);
    put64(fb+0x58,0x400000000);capture_case(-1,"WS");put64(fb+0x58,0x43a534100);
    fault=BAD_PHYSICAL;capture_case(-1,"WARTPGZtraS");
    fault=BAD_ROWS;capture_case(-1,"WARTPGZtraS");
    fault=BAD_SIZE;capture_case(-1,"WARTPGZtraS");
    fault=NULL_BITS;capture_case(-1,"WARraS");fault=0;
    free(captured_pixels);assert(!munmap(lib,0x300000));
    puts("A7CR_OSD_NATIVE_ABI_IDENTITY_AND_LEASE_SELFTEST_PASS");
}
static unsigned char fix[12],descriptor[36],ack[8];
static unsigned received,sent,released;
static int receive(unsigned q,void **message,long timeout){
    assert(received<2 && q==(received?HOSD_UPDATE:HOSD_CONTROL));
    assert(timeout==(received?HOSD_PAIR_MS:HOSD_IDLE_MS));*message=received++?descriptor:fix;return 0;
}
static unsigned message_size(void *p){assert(p==fix || p==descriptor);return p==fix?12:36;}
static unsigned message_source(void *p){(void)p;return HOSD_AP;}
static int free_message(unsigned q,void *p){assert(q==(p==fix?HOSD_CONTROL:HOSD_UPDATE));released++;return 0;}
static int allocate(unsigned q,void **p,unsigned size,unsigned priority){assert(q==HOSD_AP && size==8 && priority==1);*p=ack;return 0;}
static void set_source(void *p,unsigned source){assert(p==ack && source==HOSD_CONTROL);}
static int send(unsigned q,void *p){
    assert(q==HOSD_AP && p==ack && released==2 && u32(ack)==0x6003 && !u32(ack+4));
    verify_snapshot(1,frames);sent++;return 0;
}
int main(void){
    native_abi_test();
    char path[512];const char *tmp=getenv("TMPDIR");
    int n=snprintf(path,sizeof path,"%s/a7cr-osd-test-XXXXXX",tmp?tmp:".");assert(n>0 && n<(int)sizeof path);
    int fd=mkstemp(path);assert(fd>=0);assert(!close(fd));snapshot_path=path;
    struct hosd_state *s=calloc(1,sizeof *s);assert(s);s->have_descriptor=1;s->pending=0x1003;
    unsigned char *d=s->descriptor;d[0]=3;d[1]=0x10;put32(d+8,0x402);d[20]=0x80;d[21]=2;d[22]=0xe0;d[23]=1;
    memcpy(descriptor,d,sizeof descriptor);
    struct hosd_ops ops={receive,message_size,message_source,free_message,allocate,set_source,send,frame,quiet,0};
    assert(!consume(s,&ops,path) && s->sequence==1 && s->pixel_source_seq==1 && s->retained_pixels[0]==1);verify_snapshot(1,1);
    s->pending=0x1005;assert(!consume(s,&ops,path) && frames==2 && s->sequence==2 && s->pixel_source_seq==2 && s->retained_pixels[0]==2);verify_snapshot(2,2);
    fail_frame=1;assert(consume(s,&ops,path)==-1 && s->sequence==2);verify_snapshot(2,2);fail_frame=0;
    memset(s,0,sizeof *s);fix[0]=2;fix[1]=0x10;put32(fix+8,0x1003);
    assert(!hosd_step(s,&ops,path) && !sent);assert(!hosd_step(s,&ops,path) && sent==1 && s->sequence==1 && !s->pending);
    memset(s,0,sizeof *s);received=released=0;fail_frame=1;
    assert(!hosd_step(s,&ops,path));assert(hosd_step(s,&ops,path)==-1 && sent==1 && s->failed && !s->sequence);verify_snapshot(1,3);
    assert(!unlink(path));free(s);puts("A7CR_OSD_CONTENT_READBACK_AND_ACK_ORDER_SELFTEST_PASS");return 0;
}
