/* SPDX-License-Identifier: GPL-3.0-or-later
 * Cortex-M integer interpreter with an explicit register file.
 * Return zero before modifying architectural state on an unsupported op. */
#ifndef PIX_THUMB_H
#define PIX_THUMB_H
#include <stdint.h>

struct thumb_state {
    uint32_t r[16], psr;
};
typedef int (*thumb_load)(void *,uint32_t,unsigned,uint32_t *);

static void thumb_nz(struct thumb_state *s,uint32_t v)
{
    s->psr=(s->psr&0x3fffffffu)|(v&0x80000000u)|(!v<<30);
}

static uint32_t thumb_add(struct thumb_state *s,uint32_t a,uint32_t b,unsigned carry)
{
    uint64_t sum=(uint64_t)a+b+carry;
    uint32_t v=(uint32_t)sum;
    s->psr=(s->psr&0x0fffffffu)|((uint32_t)(sum>>32)<<29)|
           ((~(a^b)&(a^v)&0x80000000u)>>3);
    thumb_nz(s,v);
    return v;
}

static uint32_t thumb_shift(struct thumb_state *s,unsigned op,uint32_t x,unsigned n)
{
    uint32_t y=x,carry;
    if (n) {
        if (op==0) {
            carry=n<=32 ? (x>>(32-n))&1 : 0;
            y=n<32 ? x<<n : 0;
        } else if (op==3) {
            n&=31;
            y=n ? (x>>n)|(x<<(32-n)) : x;
            carry=y>>31;
        } else {
            if (op==2 && n>=32) n=32;
            carry=n<=32 ? (x>>(n-1))&1 : 0;
            y=op==2 ? (uint32_t)((int32_t)x>>(n<32?n:31)) : (n<32?x>>n:0);
        }
        s->psr=(s->psr&~0x20000000u)|(carry<<29);
    }
    thumb_nz(s,y);
    return y;
}

static int thumb_condition(unsigned cond,uint32_t psr)
{
    unsigned n=psr>>31,z=(psr>>30)&1,c=(psr>>29)&1,v=(psr>>28)&1;
    unsigned pass;
    switch(cond>>1) {
    case 0: pass=z; break;
    case 1: pass=c; break;
    case 2: pass=n; break;
    case 3: pass=v; break;
    case 4: pass=c&&!z; break;
    case 5: pass=n==v; break;
    default: pass=!z&&n==v; break;
    }
    return pass^(cond&1);
}

/* PC holds the current halfword address. The execution loop handles IT blocks,
 * exception returns, stores, system instructions and device accesses. */
static int thumb_step(struct thumb_state *s,uint16_t h,uint16_t w,
                      thumb_load read_value,void *context)
{
    uint32_t *r=s->r,pc=r[15],next=pc+2;
    unsigned d=h&7,m=(h>>3)&7,i=(h>>6)&7,t=(h>>8)&7,op;
    uint32_t a=r[d],b=r[m],v=0,addr;
    if (h<0x1800) {
        op=h>>11;
        unsigned n=(h>>6)&31;
        r[d]=thumb_shift(s,op,b,op&&!n?32:n);
    } else if (h<0x2000) {
        uint32_t y=h&1024?i:r[i];
        r[d]=h&512?thumb_add(s,b,~y,1):thumb_add(s,b,y,0);
    } else if (h<0x4000) {
        v=h&255;
        switch ((h>>11)&3) {
        case 0: r[t]=v; thumb_nz(s,v); break;
        case 1: thumb_add(s,r[t],~v,1); break;
        case 2: r[t]=thumb_add(s,r[t],v,0); break;
        case 3: r[t]=thumb_add(s,r[t],~v,1); break;
        }
    } else if (h<0x4400) {
        op=(h>>6)&15;
        unsigned carry=(s->psr>>29)&1;
        switch (op) {
        case 0: v=a&b; break;
        case 1: v=a^b; break;
        case 2: case 3: case 4: case 7:
            v=thumb_shift(s,op==7?3:op-2,a,b&255); break;
        case 5: v=thumb_add(s,a,b,carry); break;
        case 6: v=thumb_add(s,a,~b,carry); break;
        case 8: v=a&b; break;
        case 9: v=thumb_add(s,0,~b,1); break;
        case 10: v=thumb_add(s,a,~b,1); break;
        case 11: v=thumb_add(s,a,b,0); break;
        case 12: v=a|b; break;
        case 13: v=a*b; break;
        case 14: v=a&~b; break;
        case 15: v=~b; break;
        }
        if (op!=8 && op!=10 && op!=11) r[d]=v;
        thumb_nz(s,v);
    } else if (h<0x4800) {
        d|=(h>>4)&8; m=(h>>3)&15;
        if (m==15 || (d==13||d==15)) return 0;
        switch ((h>>8)&3) {
        case 0: r[d]+=r[m]; break;
        case 1: thumb_add(s,r[d],~r[m],1); break;
        case 2: r[d]=r[m]; break;
        case 3: return 0;
        }
    } else if (h<0xa000) {
        unsigned width=4,sign=0;
        if (h<0x5000) {
            d=t; addr=((pc+4)&~3u)+4*(h&255);
        } else if (h<0x6000) {
            op=(h>>9)&7;
            if (op<3) return 0;
            addr=b+r[i];
            width=op==4?4:(op==5||op==7?2:1);
            sign=op==3||op==7;
        } else {
            if (!(h&0x800)) return 0;
            if (h>=0x9000) { d=t; addr=r[13]+4*(h&255); }
            else {
                width=h>=0x8000?2:(h>=0x7000?1:4);
                addr=b+width*((h>>6)&31);
            }
        }
        if (!read_value || !read_value(context,addr,width,&v)) return 0;
        if (sign) v=width==1?(uint32_t)(int8_t)v:(uint32_t)(int16_t)v;
        r[d]=v;
    } else if (h<0xb000) {
        r[t]=(h&0x800?r[13]:((pc+4)&~3u))+4*(h&255);
    } else if ((h&0xff00)==0xb200) {
        switch ((h>>6)&3) {
        case 0: r[d]=(uint32_t)(int16_t)b; break;
        case 1: r[d]=(uint32_t)(int8_t)b; break;
        case 2: r[d]=(uint16_t)b; break;
        case 3: r[d]=(uint8_t)b; break;
        }
    } else if ((h&0xf500)==0xb100) {
        if (!!r[d]==!!(h&0x800)) next=pc+4+((h>>2)&62)+((h>>3)&64);
    } else if (h>=0xd000 && h<0xde00) {
        if (thumb_condition((h>>8)&15,s->psr)) next=pc+4+2*(int8_t)h;
    } else if ((h&0xf800)==0xe000) {
        next=pc+4+2*((int)(h&2047)-(h&1024?2048:0));
    } else if ((h&0xfff0)==0xf8d0 || (h&0xfff0)==0xf890 || (h&0xfff0)==0xf8b0) {
        /* LDR.W, LDRB.W and LDRH.W, positive imm12. */
        unsigned width=1u<<((h>>5)&3);
        d=w>>12; m=h&15;
        if ((d==13||d==15)) return 0;
        addr=(m==15?((pc+4)&~3u):r[m])+(w&4095);
        if (!read_value || !read_value(context,addr,width,&v)) return 0;
        r[d]=v;
        next=pc+4;
    } else if ((h&0xffd0)==0xfb90 && (w&0xf0f0)==0xf0f0) {
        /* A zero divisor may trap depending on CCR. Leave it to the board. */
        d=(w>>8)&15; m=w&15;
        if ((d==13||d==15) || (m==13||m==15) || ((h&15)==13||(h&15)==15) || !r[m]) return 0;
        a=r[h&15]; b=r[m];
        r[d]=(h&32)?a/b:(uint32_t)((int64_t)(int32_t)a/(int32_t)b);
        next=pc+4;
    } else if ((h&0xfff0)==0xfb00 && (w&0xf0f0)==0xf000) {
        d=(w>>8)&15; m=w&15;
        if ((d==13||d==15) || (m==13||m==15) || ((h&15)==13||(h&15)==15)) return 0;
        r[d]=r[h&15]*r[m];
        next=pc+4;
    } else if ((h&0xfff0)==0xfab0 && (w&0xf0f0)==0xf080) {
        d=(w>>8)&15; m=w&15;
        if ((d==13||d==15) || (m==13||m==15) || (h&15)!=m) return 0;
        r[d]=r[m]?(unsigned)__builtin_clz(r[m]):32;
        next=pc+4;
    } else if (((h&0xfbf0)==0xf200 || (h&0xfbf0)==0xf2a0) && !(w&0x8000)) {
        d=(w>>8)&15; m=h&15;
        if ((d==13||d==15)) return 0;
        a=m==15?((pc+4)&~3u):r[m];
        v=((h&1024)<<1)|((w&0x7000)>>4)|(w&255);
        r[d]=h&128?a-v:a+v;
        next=pc+4;
    } else if ((h&0xfbf0)==0xf240 || (h&0xfbf0)==0xf2c0) {
        d=(w>>8)&15;
        if ((w&0x8000)||(d==13||d==15)) return 0;
        v=((h&15)<<12)|((h&1024)<<1)|((w&0x7000)>>4)|(w&255);
        r[d]=h&128?(r[d]&65535)|(v<<16):v;
        next=pc+4;
    } else if ((h&0xf800)==0xf000 && (w&0xd000)==0xd000) {
        unsigned sign=(h>>10)&1;
        uint32_t offset=((h&1023)<<12)|((w&2047)<<1)|
            ((1^sign^((w>>13)&1))<<23)|((1^sign^((w>>11)&1))<<22);
        if (sign) offset|=0xff000000u;
        r[14]=pc+5; next=pc+4+offset;
    } else if (h!=0xbf00) return 0;
    r[15]=next;
    return 1;
}
#endif
