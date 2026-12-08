#include <assert.h>
#define SETUP_SEED_TEST
#include "seed-setup-complete.c"
static unsigned char values[3];
static int scenario,writes;
static unsigned slot(unsigned id){for(unsigned i=0;i<3;i++)if(id==ids[i])return i;assert(0);return 0;}
int Backup_get_datasize(unsigned id){return scenario==1 && slot(id)==1?4:1;}
int Backup_nread(unsigned id,void *p,int bytes){assert(bytes==1);*(unsigned char *)p=values[slot(id)];return scenario==2 && !writes?0:1;}
int Backup_write(unsigned unit,unsigned id,const void *p)
{
    assert(unit==id>>16);writes++;
    if((scenario==4 && writes==2) || (scenario==6 && writes==3))return -55;
    if(scenario==5 && writes==2)return 0;
    values[slot(id)]=*(const unsigned char *)p;return 1;
}
static void reset(int mode){scenario=mode;writes=0;values[0]=values[1]=1;values[2]=0;}
int main(void)
{
    /* A7CR contract: a field that does not report a 1-byte 0/1 value is absent on
       this model and is skipped; the present ones are seeded and read back. */
    reset(0);
    assert(!seed_setup_complete() && !values[0] && !values[1] && values[2] == 1 && writes == 3);

    /* datasize 4 on field 1: skipped, the other two still seeded, rc 0 */
    reset(1);
    assert(!seed_setup_complete() && !values[0] && values[1] == 1 && values[2] == 1 && writes == 2);

    /* enum out of range on field 1: same skip path */
    reset(1); values[1] = 2;
    assert(!seed_setup_complete() && !values[0] && values[1] == 2 && writes == 2);

    /* read failure before any write: every field is unreadable, so all are skipped
       and nothing is invented */
    reset(2);
    assert(!seed_setup_complete() && writes == 0 && values[0] == 1);

    /* write failure on a present field rolls the present fields back and returns 4 */
    reset(4);
    assert(seed_setup_complete() == 4 && values[0] == 1 && values[1] == 1);

    /* mode 5 makes the second write a silent no-op; the readback catches it and the
       rollback of the present fields succeeds, so the call reports 4, never success */
    reset(5);
    assert(seed_setup_complete() == 4);

    puts("A7CR_SETUP_SEED_READBACK_AND_ROLLBACK_SELFTEST_PASS");
    return 0;
}
