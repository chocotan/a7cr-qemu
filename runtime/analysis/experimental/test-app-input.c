#include <assert.h>
#include <string.h>
#define INJECT_KEY_HOST_TEST
#include "inject-key.c"
static unsigned packet[8], calls, released, source_id;
static int fail_send;
int osal_valloc_msg_wait(unsigned q,void **out,unsigned bytes,int count){
    assert(q==0x5503e0 && bytes==32 && count==1);*out=packet;return 0;
}
void osal_set_msg_src(void *p,unsigned source){assert(p==packet);source_id=source;}
int osal_snd_msg(unsigned q,void *p){assert(q==0x5503e0 && p==packet);calls++;return fail_send?-7:0;}
int osal_free_msg(unsigned q,void *p){assert(q==0x5503e0 && p==packet);released++;return 0;}
int main(void){
    char *args[]={"inject-key","--app","0x5503e0","0x5503e0","0x1ab","0","1","0","1"};
    const unsigned press[8]={0x1ab,0,1,0,0,0,1,0};
    const unsigned release[8]={0x1ab,0,0,1,0,0,1,0};
    assert(!run(9,args) && calls==1 && !released && source_id==0x5503e0);
    assert(!memcmp(packet,press,sizeof packet));
    args[6]="0";assert(!run(9,args) && calls==2 && !released);
    assert(!memcmp(packet,release,sizeof packet));
    fail_send=1;assert(run(9,args)==4 && calls==3 && released==1);
    args[2]=args[3]="0x7ae094";assert(run(9,args)==2 && calls==3 && released==1);
    return 0;
}
