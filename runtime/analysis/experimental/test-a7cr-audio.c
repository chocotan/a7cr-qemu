/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "device-models/audio-device.h"
#include "dmm-service.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct message {unsigned int size,source;unsigned char data[];};
static void *queued;
static const unsigned int caller=0x81cf61c8;
static struct message *meta(void *p){return (struct message *)((unsigned char *)p-sizeof(struct message));}
static int allocate(unsigned int owner,void **p,unsigned int n,unsigned int count){(void)owner;assert(count==1);struct message *m=calloc(1,sizeof *m+n);assert(m);m->size=n;*p=m->data;return 0;}
static int release(unsigned int owner,void *p){(void)owner;free(meta(p));return 0;}
static void set_source(void *p,unsigned int source){meta(p)->source=source;}
static unsigned int source(void *p){return meta(p)->source;}
static unsigned int size(void *p){return meta(p)->size;}
static int send(unsigned int destination,void *p){assert(destination==caller && !queued);queued=p;return 0;}
static void put16(unsigned char *p,unsigned int v){p[0]=v;p[1]=v>>8;}
static void put32(unsigned char *p,unsigned int v){for(unsigned int i=0;i<4;i++)p[i]=v>>(8*i);}
static unsigned int u32(const unsigned char *p){return p[0]|(unsigned int)p[1]<<8|(unsigned int)p[2]<<16|(unsigned int)p[3]<<24;}
static const struct full_imaging_io io={allocate,release,set_source,send,size,source,0};
static void *message(unsigned int command,unsigned int n,const unsigned char *body){
    void *q=0;assert(n>=8 && !allocate(FULL_AUDIO_INPUT,&q,n,1));unsigned char *p=q;
    put16(p,0x200d);put16(p+2,command);put16(p+4,n);put16(p+6,0x8001);
    if(n>8)memcpy(p+8,body,n-8);
    set_source(q,caller);return q;
}
static void request(unsigned int command,unsigned int n,const unsigned char *body,unsigned int reply_bytes){
    void *q=message(command,n,body);int result=999;
    assert(full_audio_dispatch_capabilities(FULL_AUDIO_INPUT,q,&io,FULL_AUDIO_BOOT,FULL_AUDIO_CAPS_INPUTLESS,&result));
    assert(!result && queued && size(queued)==reply_bytes && source(queued)==FULL_AUDIO_INPUT);
    unsigned char *p=queued;
    assert(((unsigned)p[0]|(unsigned)p[1]<<8)==0x200d);
    assert(((unsigned)p[2]|(unsigned)p[3]<<8)==(command|0x1000));
    assert(((unsigned)p[4]|(unsigned)p[5]<<8)==reply_bytes && p[6]==1 && p[7]==0x80 && u32(p+8)==0x580000);
}
static void finish(void){int rc=999;assert(full_audio_release_reply(caller,queued,release,0,&rc) && !rc);queued=0;}
static void rejected(unsigned int command,unsigned int n,const unsigned char *body){
    void *q=message(command,n,body);int result=999;
    struct full_audio_snapshot before,after;full_audio_snapshot(&before);
    assert(full_audio_dispatch_capabilities(FULL_AUDIO_INPUT,q,&io,FULL_AUDIO_BOOT,FULL_AUDIO_CAPS_INPUTLESS,&result));
    assert(result==-1021 && !queued);full_audio_snapshot(&after);
    assert(!memcmp(&before,&after,sizeof before));assert(!release(FULL_AUDIO_INPUT,q));
}
static void descriptor(unsigned char *body,unsigned long long address,unsigned int bytes,unsigned int kind){
    memset(body,0,32);put32(body,(unsigned int)address);put32(body+4,address>>32);
    put32(body+8,bytes);body[12]=kind;body[14]=1;
}
static void owner_checks(unsigned char *memory,unsigned char *original){
    assert(SYSTEM_SOUND_AUDIO_PHYS64-0x800000000ULL==SYSTEM_SOUND_BUS);
    assert(SYSTEM_SOUND_BYTES+0x40<=SYSTEM_SOUND_CAPACITY);
    memset(memory,0xa5,SYSTEM_SOUND_CAPACITY);
    assert(system_sound_load(memory,SYSTEM_SOUND_CAPACITY,original,SYSTEM_SOUND_BYTES-1));
    assert(system_sound_load(memory,SYSTEM_SOUND_CAPACITY,original,SYSTEM_SOUND_BYTES+1));
    assert(system_sound_load(memory,SYSTEM_SOUND_CAPACITY-1,original,SYSTEM_SOUND_BYTES));
    assert(system_sound_load(memory,SYSTEM_SOUND_CAPACITY+1,original,SYSTEM_SOUND_BYTES));
    assert(system_sound_load(0,SYSTEM_SOUND_CAPACITY,original,SYSTEM_SOUND_BYTES));
    assert(system_sound_load(memory,SYSTEM_SOUND_CAPACITY,0,SYSTEM_SOUND_BYTES));
    original[SYSTEM_SOUND_BYTES-1]^=1;
    assert(system_sound_load(memory,SYSTEM_SOUND_CAPACITY,original,SYSTEM_SOUND_BYTES));
    original[SYSTEM_SOUND_BYTES-1]^=1;
    for(unsigned long i=0;i<SYSTEM_SOUND_CAPACITY;i++)assert(memory[i]==0xa5);
    assert(!system_sound_load(memory,SYSTEM_SOUND_CAPACITY,original,SYSTEM_SOUND_BYTES));
    assert(!memcmp(memory,original,SYSTEM_SOUND_BYTES));
    for(unsigned long i=SYSTEM_SOUND_BYTES;i<SYSTEM_SOUND_CAPACITY;i++)assert(!memory[i]);
    memory[SYSTEM_SOUND_BYTES-1]^=1;assert(system_sound_verify(memory,SYSTEM_SOUND_CAPACITY,original,SYSTEM_SOUND_BYTES));
    memory[SYSTEM_SOUND_BYTES-1]^=1;memory[SYSTEM_SOUND_BYTES]=1;
    assert(system_sound_verify(memory,SYSTEM_SOUND_CAPACITY,original,SYSTEM_SOUND_BYTES));
    memory[SYSTEM_SOUND_BYTES]=0;memory[SYSTEM_SOUND_CAPACITY-1]=1;
    assert(system_sound_verify(memory,SYSTEM_SOUND_CAPACITY,original,SYSTEM_SOUND_BYTES));
    memory[SYSTEM_SOUND_CAPACITY-1]=0;
    assert(!system_sound_verify(memory,SYSTEM_SOUND_CAPACITY,original,SYSTEM_SOUND_BYTES));
}
static void factory_slices(const char *path,const unsigned char *original){
    FILE *f=fopen(path,"r");assert(f);char line[1024];unsigned int count=0;
    while(fgets(line,sizeof line,f)){
        if(strncmp(line,"BEEP_ID_",8))continue;
        char *fields[12],*save=0;unsigned int n=0;
        for(char *p=strtok_r(line,",",&save);p;p=strtok_r(0,",",&save)){
            assert(n<12);while(*p==' ' || *p=='\t')p++;fields[n++]=p;
        }
        assert(n==12);if(!strncmp(fields[4],"N/A",3))continue;
        unsigned long bytes=strtoul(fields[4],0,0),offset=strtoul(fields[5],0,0);
        unsigned int kind=(unsigned int)strtoul(fields[8],0,16);
        assert(kind && kind<=FULL_SOUND_SLOTS && offset<SYSTEM_SOUND_BYTES && bytes<=SYSTEM_SOUND_BYTES-offset);
        unsigned char body[32];descriptor(body,SYSTEM_SOUND_AUDIO_PHYS64+offset,(unsigned int)bytes,kind);
        body[13]=(unsigned char)strtoul(fields[7],0,0);
        request(0x329,40,body,12);finish();struct full_audio_snapshot s;full_audio_snapshot(&s);
        int found=0;for(unsigned int i=0;i<FULL_SOUND_SLOTS;i++)if(s.table[i].descriptor[12]==kind){
            assert(s.table[i].offset==offset && s.table[i].size==bytes);
            assert(s.table[i].cpu==SYSTEM_SOUND_BUS+offset && s.table[i].digest==system_sound_digest(original+offset,bytes));found++;
        }
        assert(found==1);body[0]=7;body[1]=(unsigned char)kind;
        request(0x32c,10,body,12);finish();full_audio_snapshot(&s);assert(s.system_volume[kind-1]==7);count++;
    }
    assert(!ferror(f) && count==22);fclose(f);printf("FACTORY_INDEX_SLICES_PASS rows=%u\n",count);
}
int main(int argc,char **argv){
    assert(argc>=2 && argc<=4);
    unsigned char *original=malloc(SYSTEM_SOUND_BYTES),*guard=malloc(SYSTEM_SOUND_CAPACITY+2);assert(original && guard);
    unsigned char *memory=guard+1;guard[0]=0xa7;guard[SYSTEM_SOUND_CAPACITY+1]=0x7c;
    FILE *f=fopen(argv[1],"rb");assert(f && fread(original,1,SYSTEM_SOUND_BYTES,f)==SYSTEM_SOUND_BYTES && fgetc(f)==EOF && !ferror(f));fclose(f);
    owner_checks(memory,original);assert(guard[0]==0xa7 && guard[SYSTEM_SOUND_CAPACITY+1]==0x7c);
    char metadata[600];snprintf(metadata,sizeof metadata,"{\"ready\":true,\"physical\":\"0x%llx\",\"virtual_bus\":\"0x%llx\",\"audio_phys64\":\"0x%llx\",\"capacity\":%lu,\"bytes\":%lu,\"fnv64\":\"%016llx\",\"source_sha256\":\"%s\",\"lifetime\":\"vm\",\"audio_output_verified\":false}\n",SYSTEM_SOUND_PHYSICAL,SYSTEM_SOUND_BUS,SYSTEM_SOUND_AUDIO_PHYS64,SYSTEM_SOUND_CAPACITY,SYSTEM_SOUND_BYTES,SYSTEM_SOUND_FNV,SYSTEM_SOUND_SHA256);
    full_audio_test_reset();rejected(0x33f,8,0);
    request(0x327,8,0,28);finish();struct full_audio_snapshot s;full_audio_snapshot(&s);
    assert(s.capabilities.valid && s.capabilities.queries==1 && !s.capabilities.input_devices && full_sound_ready());
    char *hash=strstr(metadata,SYSTEM_SOUND_SHA256);assert(hash);*hash^=1;
    assert(full_sound_test_bind(memory,SYSTEM_SOUND_CAPACITY,original,SYSTEM_SOUND_BYTES,metadata));*hash^=1;
    assert(!full_sound_test_bind(memory,SYSTEM_SOUND_CAPACITY,original,SYSTEM_SOUND_BYTES,metadata));
    unsigned char body[32]={8};request(0x330,10,body,12);finish();full_audio_snapshot(&s);
    assert(s.known && s.wire_volume==8 && s.driver_level==7 && s.driver_consumed==1);
    request(0x33f,8,0,24);unsigned char *r=queued;
    assert(!u32(r+12) && u32(r+16)==(unsigned int)SYSTEM_SOUND_AUDIO_PHYS64 && u32(r+20)==(SYSTEM_SOUND_AUDIO_PHYS64>>32));finish();
    /* Regression: the former 40-byte 0327 table alias must not mask native capabilities. */
    memset(body,0,sizeof body);rejected(0x327,40,body);
    descriptor(body,SYSTEM_SOUND_AUDIO_PHYS64,128,1);body[13]=6;request(0x329,40,body,12);finish();
    full_audio_snapshot(&s);assert(s.table_applied==1 && s.table[0].size==128 && s.table[0].digest==system_sound_digest(original,128));
    descriptor(body,SYSTEM_SOUND_AUDIO_PHYS64+SYSTEM_SOUND_BYTES-1,2,2);rejected(0x329,40,body);
    descriptor(body,SYSTEM_SOUND_AUDIO_PHYS64+SYSTEM_SOUND_BYTES,1,2);rejected(0x329,40,body);
    descriptor(body,SYSTEM_SOUND_AUDIO_PHYS64+SYSTEM_SOUND_CAPACITY-1,2,2);rejected(0x329,40,body);
    descriptor(body,SYSTEM_SOUND_AUDIO_PHYS64-1,1,2);rejected(0x329,40,body);
    descriptor(body,~0ULL,0xffffffffU,2);rejected(0x329,40,body);
    descriptor(body,SYSTEM_SOUND_AUDIO_PHYS64,0xffffffffU,2);rejected(0x329,40,body);
    descriptor(body,SYSTEM_SOUND_AUDIO_PHYS64+SYSTEM_SOUND_BYTES-32,32,2);request(0x329,40,body,12);finish();
    full_audio_snapshot(&s);assert(s.table[1].digest==system_sound_digest(original+SYSTEM_SOUND_BYTES-32,32));
    body[14]=0;request(0x329,40,body,12);finish();
    descriptor(body,SYSTEM_SOUND_AUDIO_PHYS64,0,8);request(0x329,40,body,12);finish();body[14]=0;request(0x329,40,body,12);finish();
    body[0]=3;body[1]=1;request(0x32c,10,body,12);finish();full_audio_snapshot(&s);assert(s.system_volume[0]==3 && !s.path_applied);
    body[0]=7;body[1]=0;request(0x32a,10,body,12);finish();full_audio_snapshot(&s);assert(s.system_path==7 && s.path_applied==1);
    /* Keep the existing non-conflicting M4 aliases usable. */
    request(0x32e,10,body,12);finish();request(0x33d,8,0,24);finish();request(0x325,8,0,28);finish();request(0x328,10,body,12);finish();
    rejected(0x32b,8,0);
    if(argc>=3)factory_slices(argv[2],original);
    struct dmm_service dmm={.physical=DMM_TEST_PHYSICAL,.memory=calloc(1,DMM_TEST_SIZE)};assert(dmm.memory);
    unsigned char q[40]={0x20},reply[40];put32(q+4,0x70817);put16(q+22,1);
    assert(!dmm_service_reply(&dmm,q,40,reply) && !reply[2]);
    assert(!dmm_service_copy_sound(&dmm,u32(reply+12),0,original,32));full_sound_bind_dmm(&dmm);
    descriptor(body,0x1c100000,32,30);request(0x329,40,body,12);finish();
    full_audio_snapshot(&s);assert(!s.faults && !s.live_replies && s.native_freed==s.queued && s.request_freed==s.queued && s.waiter_freed==s.queued);
    dmm.memory[0x100000]^=1;const unsigned char *slice=0;assert(dmm_service_sound_slice(&dmm,0x1c100000,32,&slice));
    memory[0]^=1;assert(full_sound_ready());rejected(0x33f,8,0);memory[0]^=1;
    memory[SYSTEM_SOUND_CAPACITY-1]=1;assert(full_sound_ready());rejected(0x33f,8,0);memory[SYSTEM_SOUND_CAPACITY-1]=0;
    assert(!full_sound_ready() && guard[0]==0xa7 && guard[SYSTEM_SOUND_CAPACITY+1]==0x7c);
    if(argc==4){
        f=fopen(argv[3],"wb");assert(f && fwrite(memory,1,SYSTEM_SOUND_CAPACITY,f)==SYSTEM_SOUND_CAPACITY);
        assert(!fclose(f));
    }
    full_sound_bind_dmm(0);full_sound_test_reset();free(dmm.memory);free(original);free(guard);
    puts("A7CR_AUDIO_MODEL_SELFTEST_PASS");return 0;
}
