/* SPDX-License-Identifier: GPL-3.0-or-later
 * Standalone interpreter tests. No emulator, firmware or Unicorn required.
 * cc -std=c11 -O2 tests/test_pix_thumb.c -o test_pix_thumb
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../backends/tamagotchi-pix/pix_thumb.h"

static int load(void *context,uint32_t addr,unsigned width,uint32_t *v)
{
    if (addr!=0x2000 || width!=4) return 0;
    *v=*(uint32_t *)context;
    return 1;
}

int main(void)
{
    struct thumb_state s={0};
    uint32_t data=0xdeadbeef;
    s.r[15]=0x1000;
    s.r[2]=0x2000;
    assert(thumb_step(&s,0x6810,0,load,&data));
    assert(s.r[0]==data && s.r[15]==0x1002);
    struct thumb_state old=s;
    assert(!thumb_step(&s,0x6850,0,load,&data));
    assert(!thumb_step(&s,0x6010,0,load,&data));
    assert(!thumb_step(&s,0xbf08,0,load,&data));
    assert(!memcmp(&s,&old,sizeof s));
    s.r[0]=0x7fffffffu;
    assert(thumb_step(&s,0x3001,0,NULL,NULL));
    assert(s.r[0]==0x80000000u && s.psr==0x90000000u);
    s.r[1]=0xffffffffu;
    assert(thumb_step(&s,0xfb90,0xf2f1,NULL,NULL));
    assert(s.r[2]==0x80000000u);
    s.r[1]=0;
    old=s;
    assert(!thumb_step(&s,0xfbb0,0xf2f1,NULL,NULL));
    assert(!memcmp(&s,&old,sizeof s));
    for (unsigned n=0;n<256;n++) {
        uint32_t x=0x90000003u;
        s.r[0]=x; s.r[1]=n; s.psr=0x10000000;
        assert(thumb_step(&s,0x41c8,0,NULL,NULL));
        for (unsigned i=0;i<n;i++) x=(x>>1)|(x<<31);
        assert(s.r[0]==x);
        assert((s.psr>>29&1)==(n?x>>31:0));
        assert(s.psr&0x10000000);
    }
    for (unsigned i=0;i<=65535;i++) {
        s.r[15]=0x1000;
        old=s;
        if (!thumb_step(&s,(uint16_t)i,0,NULL,NULL))
            assert(!memcmp(&s,&old,sizeof s));
    }
    puts("Standalone Thumb tests passed");
    return 0;
}
