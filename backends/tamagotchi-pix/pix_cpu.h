/* SPDX-License-Identifier: GPL-3.0-or-later
 * Pix Cortex-M execution context. Mappings belong to the Python board.
 * Raw host access bypasses guest hooks to avoid recursive device reads. */
#include "pix_thumb.h"
#include <stdlib.h>
#include <stdio.h>
enum { PCODE=1, PREAD=2, PWRITE=4, PINTR=8, PFAULT=16 };
enum { PMSP=16,PPSP,PPSR,PCONTROL,PPRIMASK,PFAULTMASK,PBASEPRI };
typedef uint64_t (*p_read)(void*,uint64_t,unsigned,void*);
typedef void (*p_write)(void*,uint64_t,unsigned,uint64_t,void*);
struct pmap {
    uint32_t base;
    size_t size;
    unsigned char *data;
    p_read read;
    p_write write;
    void *in,*out;
    unsigned flags;
};
struct phook { unsigned type; void *fn,*ctx; uint64_t lo,hi; };
struct pop { uint32_t imm; uint8_t kind,d,m,len,width; };
struct pblock {
    uint32_t pc;
    unsigned bytes,count;
    unsigned char raw[32];
    struct pop ops[8];
};
struct pcore {
    struct thumb_state s;
    uint32_t special[7], exclusive;
    int stop,error,changed,irq_stop;
    unsigned maps,hooks,ncode;
    unsigned code_indices[256];
    struct pmap map[128],*last,*code;
    struct phook hook[256];
    unsigned char watch[4096];
    char fault[128];
    struct pmap *direct[4096];
    struct instruction_gate *fast_gate;
    uint32_t extra_pc;
    struct pblock cache[4096];
};
PIX_EXPORT void *pix_cpu_new(void)
{
    struct pcore *c=calloc(1,sizeof *c);
    if(c) { c->s.psr=0x41000000u; c->exclusive=~0u; }
    return c;
}
PIX_EXPORT void pix_cpu_free(void *cpu) { free(cpu); }
PIX_EXPORT const char *pix_cpu_error(struct pcore *c) {return c->fault;}
static unsigned stack_slot(struct pcore *c) {return (c->special[3]&2) && !(c->s.psr&511);}
static void sync_sp(struct pcore *c) {c->special[stack_slot(c)]=c->s.r[13];}
PIX_EXPORT int pix_reg_read(void *cpu,int id,uint32_t *v)
{
    struct pcore *c=cpu;
    if((unsigned)id>22) return 1;
    if(id==PMSP || id==PPSP) sync_sp(c);
    *v=id<16?c->s.r[id]:id==PPSR?c->s.psr:c->special[id-16];
    return 0;
}
PIX_EXPORT int pix_reg_write(void *cpu,int id,const uint32_t *v)
{
    struct pcore *c=cpu;
    if((unsigned)id>22) return 1;
    if(id==15) { c->s.r[15]=*v&~1u; c->changed=1; }
    else if(id<15) c->s.r[id]=*v;
    else {
        sync_sp(c);
        if(id==PPSR) c->s.psr=*v;
        else c->special[id-16]=*v;
        c->s.r[13]=c->special[stack_slot(c)];
    }
    return 0;
}
PIX_EXPORT int pix_map(struct pcore *c,uint32_t base,size_t n,unsigned flags,void *ptr)
{
    if(!n || n>0x100000000ull-base || c->maps>=128) return 2;
    for(unsigned i=0;i<c->maps;i++) {
        struct pmap *m=c->map+i;
        if((uint64_t)base+n>m->base && (uint64_t)m->base+m->size>base) return 2;
    }
    c->map[c->maps++]=(struct pmap){.base=base,.size=n,.data=ptr,.flags=flags};
    if(ptr) for(unsigned i=base>>20;i<=((base+n-1)>>20);i++)
        c->direct[i]=c->map+c->maps-1;
    return 0;
}
PIX_EXPORT int pix_mmio_map(struct pcore *c,uint32_t a,size_t n,p_read read,void *in,p_write write,void *out)
{
    if(pix_map(c,a,n,3,NULL)) return 2;
    struct pmap *m=c->map+c->maps-1;
    m->read=read; m->write=write; m->in=in; m->out=out;
    return 0;
}
static inline int pcontains(struct pmap *m,uint32_t a)
{ return m && a>=m->base && a-m->base<m->size; }
static struct pmap *pfind(struct pcore *c,uint32_t a)
{
    if(pcontains(c->last,a)) return c->last;
    for(unsigned i=0;i<c->maps;i++)
        if(pcontains(c->map+i,a)) return c->last=c->map+i;
    return NULL;
}
static int ptransfer(struct pcore *c,uint64_t addr,void *buf,size_t n,int wr)
{
    if(addr>UINT32_MAX || n>0x100000000ull-addr) return 3;
    unsigned char *p=buf;
    while(n) {
        struct pmap *m=pfind(c,(uint32_t)addr);
        if(!m) return 3;
        size_t off=addr-m->base,k=m->size-off;
        if(k>n) k=n;
        if(m->data) {
            if(wr) memcpy(m->data+off,p,k); else memcpy(p,m->data+off,k);
        } else {
            uint64_t v=0;
            if(k>8 || !m->read || !m->write) return 3;
            if(wr) { memcpy(&v,p,k); m->write(c,off,k,v,m->out); }
            else { v=m->read(c,off,k,m->in); memcpy(p,&v,k); }
        }
        n-=k; addr+=k; p+=k;
    }
    return 0;
}
PIX_EXPORT int pix_mem_read(void *c,uint64_t a,void *p,size_t n) {return ptransfer(c,a,p,n,0);}
PIX_EXPORT int pix_mem_write(void *c,uint64_t a,const void *p,size_t n) {return ptransfer(c,a,(void*)p,n,1);}
PIX_EXPORT int pix_hook_add(struct pcore *c,size_t *id,unsigned type,void *fn,void *ctx,uint64_t lo,uint64_t hi)
{
    if(c->hooks>=256 || !fn) return 4;
    if(lo>hi) {lo=0;hi=UINT32_MAX;}
    if(hi>UINT32_MAX) return 4;
    c->hook[c->hooks++]=(struct phook){type,fn,ctx,lo,hi};
    *id=c->hooks;
    if(type==PCODE) {
        c->code_indices[c->ncode++]=c->hooks-1;
        if(c->ncode==1 && fn==(void*)pix_instruction_hook && !lo && hi==UINT32_MAX)
            c->fast_gate=ctx;
        else if(c->ncode==2 && lo==hi) c->extra_pc=lo;
        else c->fast_gate=NULL;
    }
    if(type&6) for(unsigned i=lo>>20;i<=(hi>>20);i++) c->watch[i]|=type;
    return 0;
}
PIX_EXPORT int pix_emu_stop(struct pcore *c) {c->stop=1;return 0;}
/* RC128 committed the remainder of an IT group before IRQ entry.
 * Keep the pending vector latched and service its boundary again at the
 * first non-predicated PC. Host stops and budget stops are immediate. */
static void pix_irq_stop(void *cpu)
{
    struct pcore *c=cpu;
    if(c->s.psr&0x0600fc00u) c->irq_stop=1;
    else c->stop=1;
}
static void pintr(struct pcore *c,unsigned number)
{
    for(unsigned i=0;i<c->hooks;i++) {
        struct phook *h=c->hook+i;
        if(h->type==PINTR) {
            ((void(*)(void*,unsigned,void*))h->fn)(c,number,h->ctx); return;
        }
    }
    c->error=5;
}
static inline unsigned char *plain_ptr(struct pcore *c,uint32_t a,unsigned n,int wr)
{
    struct pmap *m=c->direct[a>>20];
    if(!pcontains(m,a) || !(m->flags&(wr?2:1)) ||
       (c->watch[a>>20]&(wr?PWRITE:PREAD)) || m->size-(a-m->base)<n)
        return NULL;
    return m->data+(a-m->base);
}
static inline uint32_t ram_get(const unsigned char *p,unsigned n)
{
    if(n==4) { uint32_t v; memcpy(&v,p,4); return v; }
    if(n==2) { uint16_t v; memcpy(&v,p,2); return v; }
    return *p;
}
static inline void ram_put(unsigned char *p,unsigned n,uint32_t v)
{
    if(n==4) memcpy(p,&v,4);
    else if(n==2) memcpy(p,&v,2);
    else *p=(unsigned char)v;
}
static inline int paccess(struct pcore *c,uint32_t a,unsigned n,uint32_t *v,int write)
{
    unsigned char *q=plain_ptr(c,a,n,write);
    if(q) {
        if(write) ram_put(q,n,*v); else *v=ram_get(q,n);
        return !c->error;
    }
    unsigned kind=write?PWRITE:PREAD;
    struct pmap *m=pfind(c,a);
    if(!m || !(m->flags&(write?2:1))) {
        snprintf(c->fault,sizeof c->fault,"data %08x at PC %08x",a,c->s.r[15]);
        c->error=3;
        for(unsigned i=0;i<c->hooks;i++) {
            struct phook *h=c->hook+i;
            if(h->type==PFAULT)
                ((int(*)(void*,int,uint64_t,int,int64_t,void*))h->fn)(c,write?20:19,a,n,*v,h->ctx);
        }
        return 0;
    }
    if(c->watch[a>>20]&kind) for(unsigned i=0;i<c->hooks;i++) {
        struct phook *h=c->hook+i;
        if((h->type&kind) && a>=h->lo && a<=h->hi)
            ((void(*)(void*,int,uint64_t,int,int64_t,void*))h->fn)(c,write?17:16,a,n,*v,h->ctx);
    }
    if(!write) *v=0;
    if(m->data && m->size-(a-m->base)>=n) {
        unsigned char *p=m->data+(a-m->base);
        if(write) memcpy(p,v,n); else memcpy(v,p,n);
    } else if(ptransfer(c,a,v,n,write)) c->error=3;
    return !c->error;
}
static int pload(void *c,uint32_t a,unsigned n,uint32_t *v)
{ *v=0; return paccess(c,a,n,v,0); }
static int pstore(struct pcore *c,uint32_t a,unsigned n,uint32_t v)
{ if(n<4) v&=(1u<<(8*n))-1; return paccess(c,a,n,&v,1); }
static unsigned pit(uint32_t psr) { return ((psr>>8)&252)|((psr>>25)&3); }
static void set_it(struct thumb_state *s,unsigned it)
{
    s->psr=(s->psr&~0x0600fc00u)|((it&252)<<8)|((it&3)<<25);
}
static uint32_t shift_operand(struct thumb_state *s,uint32_t x,unsigned op,unsigned n)
{
    if(op && !n) {
        if(op==3) {
            uint32_t v=(x>>1)|((s->psr&0x20000000u)<<2);
            s->psr=(s->psr&~0x20000000u)|((x&1)<<29);
            return v;
        }
        n=32;
    }
    return thumb_shift(s,op,x,n);
}
static int pextra(struct pcore *c,unsigned h,unsigned w)
{
    struct thumb_state *s=&c->s;
    uint32_t *r=s->r,pc=r[15],next=pc+(h>=0xe800?4:2),addr,v=0;
    unsigned d=h&7,m=(h>>3)&7,n=h&15,op;
    if((h&0xff00)==0x4700) {
        v=r[(h>>3)&15];
        if(h&128) r[14]=pc+3;
        next=v&~1u;
    } else if((h&0xfc00)==0x4400) {
        d|=(h>>4)&8; m=(h>>3)&15;
        v=m==15?pc+4:r[m];
        if((h&0x300)==0) v+=d==15?pc+4:r[d];
        else if((h&0x300)==0x100) {thumb_add(s,r[d],~v,1);v=r[d];}
        if(d==15) next=v&~1u; else r[d]=d==13?v&~3u:v;
    } else if(h>=0x5000 && h<0xa000) {
        unsigned width=4;
        if(h<0x6000) {
            op=(h>>9)&7;
            if(op>2) return 0;
            width=4>>op; addr=r[m]+r[(h>>6)&7];
        } else if(h>=0x9000) { d=(h>>8)&7; addr=r[13]+4*(h&255); }
        else {width=h>=0x8000?2:(h>=0x7000?1:4); addr=r[m]+width*((h>>6)&31);}
        if(!pstore(c,addr,width,r[d])) return 0;
    } else if((h&0xff00)==0xb000) {
        r[13]+=(h&128?-4:4)*(h&127);
    } else if((h&0xffe0)==0xb660) {
        if(h&2) c->special[4]=(h>>4)&1;
        if(h&1) c->special[5]=(h>>4)&1;
    } else if((h&0xff00)==0xba00) {
        v=__builtin_bswap32(r[m]);
        if(h&64) v=(v>>16)|(v<<16);
        r[d]=(h&128)?(uint32_t)(int16_t)v:v;
    } else if((h&0xff00)==0xbf00) {
        if(h&15) set_it(s,h&255);
    } else if((h&0xff00)==0xdf00) {
        r[15]=next; pintr(c,2); return 1;
    } else if((h&0xf600)==0xb400 || (h&0xf000)==0xc000 || (h&0xfe40)==0xe800) {
        unsigned list,load,dec,wb;
        if(h<0xc000) {
            load=(h>>11)&1; n=13; dec=!load; wb=1;
            list=(h&255)|((h&256)<<(load?7:6));
        } else if(h<0xe000) {
            load=(h>>11)&1; n=(h>>8)&7; list=h&255;
            wb=!load || !(list&(1u<<n)); dec=0;
        } else {
            load=(h>>4)&1; dec=(h>>8)&1; wb=(h>>5)&1; list=w;
        }
        unsigned bytes=4*__builtin_popcount(list);
        addr=r[n]-(dec?bytes:0);
        /* Frequent task prologues and context restores: check the whole
         * span once, only within a single watch region and mapping. */
        unsigned char *span=bytes && (addr&0xfffff)+bytes<=0x100000 ?
            plain_ptr(c,addr,bytes,!load) : NULL;
        if(span) {
            for(unsigned mask=list;mask;mask&=mask-1) {
                unsigned j=__builtin_ctz(mask);
                if(!load) ram_put(span,4,r[j]);
                else if(j==15) next=ram_get(span,4)&~1u;
                else r[j]=ram_get(span,4);
                span+=4;
            }
        } else for(unsigned j=0;j<16;j++) if(list&(1u<<j)) {
            if(load) {
                if(!pload(c,addr,4,&v)) return 0;
                if(j==15) next=v&~1u; else r[j]=v;
            } else if(!pstore(c,addr,4,r[j])) return 0;
            addr+=4;
        }
        if(wb) r[n]+=dec?-bytes:bytes;
     } else if((h&0xff50)==0xf300 && !(w&0x8000)) {
        /* SSAT/USAT use a signed input. Q is sticky on saturation. */
        unsigned amount=((w>>10)&28)|((w>>6)&3),bits=w&31;
        d=(w>>8)&15;
        if(d>=13 || n>=13 || ((h&32) && !amount)) return 0;
        int64_t input=(int32_t)(h&32?(uint32_t)((int32_t)r[n]>>amount):r[n]<<amount);
        int64_t low=h&128?0:-(1ll<<bits),high=(1ll<<bits)-1;
        if(input<low || input>high) s->psr|=1u<<27;
        r[d]=(uint32_t)(input<low?low:input>high?high:input);
    } else if((w&0x8000) && (h==0xf3ef || (h&0xfff0)==0xf380)) {
        unsigned id=w&255;
        d=(w>>8)&15;
        if(h==0xf3ef) {
            if(id<8) v=(s->psr&((id&4?0:0xf8000000)|(id&1?511:0)|(id&2?0x0700fc00:0)));
            else if(id==8||id==9) pix_reg_read(c,id+8,&v);
            else if(id>=16 && id<=20) v=c->special[id==20?3:id==16?4:id==19?5:6];
            else return 0;
            r[d]=v;
        } else {
            v=r[n];
            if(!id) s->psr=(s->psr&0x07ffffffu)|(v&0xf8000000u);
            else if(id==8||id==9) {v&=~3u;pix_reg_write(c,id+8,&v);}
            else if(id==20) {v&=3;pix_reg_write(c,PCONTROL,&v);}
            else if(id==16||id==19) c->special[id==16?4:5]=v&1;
            else if(id==17 || id==18) {
                if(id==17 || (!c->special[6] || (v && v<c->special[6]))) c->special[6]=v&255;
            } else return 0;
        }
    } else if(h==0xf3af && (w&0xfff0)==0x8000) {
        /* Architectural hints. */
    } else if(h==0xf3bf && (w&0xff00)==0x8f00) {
        if((w&240)==32) c->exclusive=~0u;
    } else if((h&0xfff0)==0xe8d0 && (w&0xffe0)==0xf000) {
        unsigned width=w&16?2:1;
        if(!pload(c,(n==15?pc+4:r[n])+width*r[w&15],width,&v)) return 0;
        next=pc+4+2*v;
    } else if((h&0xffe0)==0xe840) {
        addr=r[n]+4*(w&255);
        if(h&16) {if(!pload(c,addr,4,&r[w>>12])) return 0;c->exclusive=addr;}
        else {
            unsigned success=c->exclusive==addr;
            if(success && !pstore(c,addr,4,r[w>>12])) return 0;
            r[(w>>8)&15]=!success;c->exclusive=~0u;
        }
    } else if((h&0xfe40)==0xe840) {
        addr=n==15?(pc+4)&~3u:r[n];
        uint32_t updated=addr+(h&128?4:-4)*(w&255);
        if(h&256) addr=updated;
        for(unsigned j=0;j<2;j++) {
            d=(w>>(12-4*j))&15;
            if(h&16) { if(!pload(c,addr+4*j,4,&r[d])) return 0; }
            else if(!pstore(c,addr+4*j,4,r[d])) return 0;
        }
        if(h&32) r[n]=updated;
    } else if((h&0xfe00)==0xf800) {
        unsigned width=1u<<((h>>5)&3);
        if(width>4) return 0;
        d=w>>12;
        addr=r[n];
        unsigned wb=0;uint32_t updated=0;
        if(n==15) addr=((pc+4)&~3u)+(h&128?1:-1)*(w&4095);
        else if(h&128) addr+=w&4095;
        else if(w&2048) {
            updated=addr+(w&512?1:-1)*(w&255);
            if(w&1024) addr=updated;
            wb=w&256;
        } else addr+=r[w&15]<<((w>>4)&3);
        if(h&16) {
            if(d!=15 || width==4) {
                if(!pload(c,addr,width,&v)) return 0;
                if(h&256) v=width==1?(uint32_t)(int8_t)v:(uint32_t)(int16_t)v;
                if(d==15) next=v&~1u; else r[d]=v;
            }
        } else if(!pstore(c,addr,width,r[d])) return 0;
        if(wb) r[n]=updated;
    } else if((h&0xf800)==0xf000 && (w&0x8000)) {
        unsigned sign=(h>>10)&1;
        if((w&0xd000)==0x8000) {
            op=(h>>6)&15;
            if(op>=14) return 0;
            if(thumb_condition(op,s->psr)) next=pc+4+((h&63)<<12)+((w&2047)<<1)+
                ((w&2048)<<8)+((w&8192)<<5)+(sign?0xfff00000u:0);
        } else if((w&0xd000)==0x9000) {
            next=pc+4+((h&1023)<<12)+((w&2047)<<1)+((1^sign^((w>>13)&1))<<23)+
                ((1^sign^((w>>11)&1))<<22)+(sign?0xff000000u:0);
        } else return 0;
    } else if((h&0xfe00)==0xea00 || ((h&0xfa00)==0xf000 && !(w&0x8000))) {
        d=(w>>8)&15; op=(h>>5)&15;
        uint32_t a=r[n],b,flags=s->psr;
        unsigned imm=((w>>10)&28)|((w>>6)&3);
        if(h<0xf000) b=shift_operand(s,r[w&15],(w>>4)&3,imm);
        else {
            unsigned val=((h&1024)<<1)|((w&0x7000)>>4)|(w&255);
            b=val&255;
            if(val<1024) {
                if(val&256) b*=0x10001u;
                if(val&512) b*=val&256?257:0x1000100u;
            } else b=thumb_shift(s,3,128|(val&127),val>>7);
        }
        switch(op) {
        case 0:v=a&b;break;
        case 1:v=a&~b;break;
        case 2:v=n==15?b:a|b;break;
        case 3:v=n==15?~b:a|~b;break;
        case 4:v=a^b;break;
        case 8:v=thumb_add(s,a,b,0);break;
        case 10:v=thumb_add(s,a,b,(flags>>29)&1);break;
        case 11:v=thumb_add(s,a,~b,(flags>>29)&1);break;
        case 13:v=thumb_add(s,a,~b,1);break;
        case 14:v=thumb_add(s,b,~a,1);break;
        default:return 0;
        }
        if(op<8) thumb_nz(s,v);
        if(!(h&16)) s->psr=flags;
        if(d!=15) r[d]=v;
    } else if((h&0xff10)==0xf300 && !(w&0x8000)) {
        d=(w>>8)&15;
        unsigned pos=((w>>10)&28)|((w>>6)&3),len=(w&31)+1;
        op=(h>>5)&7;
        if(op==3) {
            if(len<=pos) return 0;
            uint32_t mask=(UINT32_MAX>>(32-len))&(~0u<<pos);
            r[d]=(r[d]&~mask)|((n==15?0:r[n]<<pos)&mask);
        } else if((op==2||op==6)&&len+pos<=32) {
            v=r[n]<<(32-pos-len);
            r[d]=op==2?(uint32_t)((int32_t)v>>(32-len)):v>>(32-len);
        } else return 0;
    } else if((h&0xff00)==0xfb00) {
        d=(w>>8)&15; m=w&15; op=(h>>4)&15;
        unsigned a=w>>12;
        if(op==0) r[d]=(a==15?0:r[a])+(w&16?-1:1)*r[n]*r[m];
        else if(op==9||op==11) r[d]=!r[m]?0:op==11?r[n]/r[m]:(uint32_t)((int64_t)(int32_t)r[n]/(int32_t)r[m]);
        else if((op&9)==8) {
            uint64_t q=op&2?(uint64_t)r[n]*r[m]:(uint64_t)((int64_t)(int32_t)r[n]*(int32_t)r[m]);
            if(op&4) q+=((uint64_t)r[d]<<32)|r[a];
            r[a]=q; r[d]=q>>32;
        } else return 0;
    } else if((h&0xff00)==0xfa00) {
        d=(w>>8)&15;m=w&15;op=(h>>4)&15;
        if(op<8 && !(w&128)) {
            uint32_t flags=s->psr;
            r[d]=thumb_shift(s,op>>1,r[n],r[m]&255);
            if(!(h&16)) s->psr=flags;
        } else if(op==9) {
            v=__builtin_bswap32(r[m]);
            switch((w>>4)&3) {
            case 1:v=(v>>16)|(v<<16);break;
            case 2:
                v=((v&0x55555555)<<1)|((v>>1)&0x55555555);
                v=((v&0x33333333)<<2)|((v>>2)&0x33333333);
                v=((v&0x0f0f0f0f)<<4)|((v>>4)&0x0f0f0f0f);
                break;
            case 3:v=(uint32_t)(int16_t)(v>>16);break;
            }
            r[d]=v;
        } else if(op<6 && (w&128)) {
            unsigned shift=(w>>4&3)*8;
            v=shift?(r[m]>>shift)|(r[m]<<(32-shift)):r[m];
            if(op<2) v=op?(uint16_t)v:(uint32_t)(int16_t)v;
            else if(op>=4) v=op==5?(uint8_t)v:(uint32_t)(int8_t)v;
            else return 0;
            r[d]=v+(n==15?0:r[n]);
        } else return 0;
    } else return 0;
    r[15]=next;
    return 1;
}
PIX_EXPORT int pix_protect(struct pcore *c,uint32_t a,size_t n,unsigned flags)
{
    struct pmap *m=pfind(c,a);
    if(!m || m->base!=a || m->size!=n) return 2;
    m->flags=flags;
    return 0;
}
/* Cache only straight-line operations with no device, stack-bank or IT
 * effects. Validate guest bytes on every entry (also covers host/DMA edits).
 * A store ends the block, so it cannot change a later decoded instruction. */
static void decode_block(struct pblock *b,uint32_t pc,unsigned char *p,size_t left)
{
    b->pc=pc; b->bytes=b->count=0;
    for(unsigned j=0;j<8 && left>=2;j++) {
        uint16_t h,w=0;
        memcpy(&h,p,2);
        unsigned len=h>=0xe800?4:2;
        if(left<len) break;
        if(len==4) memcpy(&w,p+2,2);
        struct pop o={.d=h&7,.m=(h>>3)&7,.len=len};
        if(h>=0x2000 && h<0x4000) {
            o.kind=1+((h>>11)&3); o.d=(h>>8)&7; o.imm=h&255;
        } else if((h&0xffc0)==0x4280) {
            o.kind=12;
        } else if((h&0xfc00)==0x1c00) {
            o.kind=h&512?14:13; o.imm=(h>>6)&7;
        } else if((h&0xff00)==0x4600) {
            o.kind=5; o.d|=(h>>4)&8; o.m=(h>>3)&15;
            if(o.d>=13 || o.m==15) break;
        } else if(h>=0x4800 && h<0x5000) {
            o.kind=6; o.width=4; o.m=15; o.d=(h>>8)&7;
            o.imm=((pc+4)&~3u)+4*(h&255);
        } else if(h>=0x6000 && h<0xa000) {
            o.kind=h&2048?6:7;
            o.width=h<0x7000 || h>=0x9000?4:h<0x8000?1:2;
            o.imm=o.width*((h>>6)&31);
            if(h>=0x9000) { o.d=(h>>8)&7; o.m=13; o.imm=4*(h&255); }
        } else if((h&0xff80)==0xf880) {
            o.kind=h&16?6:7; o.width=1u<<((h>>5)&3);
            o.d=w>>12; o.m=h&15; o.imm=w&4095;
            if(o.d>=13 || o.m==15 || o.width>4) break;
        } else if(h<0x1800) {
            o.kind=8+(h>>11); o.imm=(h>>6)&31;
            if(o.kind!=8 && !o.imm) o.imm=32;
        } else if(h>=0xd000 && h<0xde00) {
            o.kind=11; o.m=(h>>8)&15; o.imm=pc+4+2*(int8_t)h;
        } else break;
        if(!pix_candidate_free(pc)) break;
        b->ops[j]=o; b->count++; b->bytes+=len;
        left-=len; p+=len; pc+=len;
        if(o.kind==7 || o.kind==11) break;
    }
    if(!b->count) { b->bytes=left>=4?4:2; memcpy(b->raw,p,b->bytes); }
    else memcpy(b->raw,p-b->bytes,b->bytes);
}
/* PendSV context switch. The gate already excluded code hooks, IT
 * groups and pending stops. Only touch aligned, contiguous plain RAM.
 * Check every access before committing the first write. */
static unsigned char *task_ram(struct pcore *c,uint32_t addr,unsigned bytes,int write)
{
    if((addr&3) || !((addr>=0x18000000 && addr<=0x18040000-bytes) ||
                     (addr>=0x30000000 && addr<=0x30800000-bytes)) ||
       (addr&0xfffff)+bytes>0x100000) return NULL;
    return plain_ptr(c,addr,bytes,write);
}

static int task_context(struct pcore *c,struct instruction_gate *g,uint32_t pc,
                        const unsigned char *p,size_t left,uint64_t budget)
{
    static const uint16_t save[]={
        0xf3ef,0x8009,0xf3bf,0x8f6f,0x4b0f,0x681a,0xe920,0x0ff0,0x6010,
        0xb508,0xf04f,0x0030,0xf380,0x8811,0xf3bf,0x8f4f,0xf3bf,0x8f6f};
    static const uint16_t restore[]={
        0xf04f,0x0000,0xf380,0x8811,0xe8bd,0x4008,0x6819,0x6808,
        0xe8b0,0x0ff0,0xf380,0x8809,0xf3bf,0x8f6f,0x4770};
    uint32_t *r=c->s.r;
    if((c->s.psr&511)!=14 || g->exception_active!=14) return 0;
    if(pc==0x330) {
        if(budget<11 || left<sizeof save || memcmp(p,save,sizeof save)) return 0;
        unsigned char *literal=plain_ptr(c,0x378,4,0);
        if(!literal) return 0;
        uint32_t slot=ram_get(literal,4), sp=c->special[1]-32;
        unsigned char *current=task_ram(c,slot,4,0);
        if(!current) return 0;
        uint32_t tcb=ram_get(current,4);
        unsigned char *frame=task_ram(c,sp,32,1), *top=task_ram(c,tcb,4,1);
        unsigned char *stack=task_ram(c,r[13]-8,8,1);
        if(!frame || !top || !stack) return 0;
        sync_sp(c);
        memcpy(frame,r+4,32);
        ram_put(top,4,sp);
        ram_put(stack,4,slot);
        ram_put(stack+4,4,r[14]);
        r[13]-=8;
        r[0]=c->special[6]=0x30;
        r[2]=tcb; r[3]=slot;
        r[15]=pc+sizeof save; /* execute the firmware's BL normally */
        g->executed+=11;
    } else {
        if(budget<9 || left<sizeof restore || memcmp(p,restore,sizeof restore)) return 0;
        unsigned char *stack=task_ram(c,r[13],8,0);
        if(!stack) return 0;
        uint32_t slot=ram_get(stack,4);
        unsigned char *current=task_ram(c,slot,4,0);
        if(!current) return 0;
        uint32_t tcb=ram_get(current,4);
        unsigned char *top=task_ram(c,tcb,4,0);
        if(!top) return 0;
        uint32_t sp=ram_get(top,4);
        unsigned char *frame=task_ram(c,sp,32,0);
        if(!frame) return 0;
        c->special[6]=0;
        r[3]=slot; r[14]=ram_get(stack+4,4); r[13]+=8;
        r[1]=tcb; r[0]=sp+32;
        memcpy(r+4,frame,32);
        sync_sp(c);
        c->special[1]=r[0];
        r[15]=r[14]&~1u;
        g->executed+=9;
    }
    return 1;
}

/* Follow FreeRTOS ready lists in priority order, including rotation
 * past the list sentinel. Leave the final POP to the CPU. */
static int task_select(struct pcore *c,struct instruction_gate *g,uint32_t pc,
                       const unsigned char *p,size_t left,uint64_t budget)
{
    static const uint16_t ops[]={
        0xeb00,0x0280,0xf851,0x2022,0x2a00,0xd0f7,0xeb00,0x0280,
        0xeb01,0x0182,0x684a,0x6852,0x604a,0xf101,0x0408,0x42a2,
        0xd101,0x6852,0x604a,0x6849,0x68c9,0x6019,0x6118};
    uint32_t *r=c->s.r, priority=r[0];
    if(priority>6 || budget<16 || left<sizeof ops || memcmp(p,ops,sizeof ops) ||
       r[1]!=(pc==0x600e?0x3000e978u:0x3000e770u)) return 0;
    unsigned cost=16;
    uint32_t list;
    for(;;) {
        list=r[1]+20*priority;
        unsigned char *head=task_ram(c,list,8,0);
        if(!head) return 0;
        if(ram_get(head,4)) break;
        static const uint16_t back[]={0xb1c0,0x1e40};
        if(!priority || budget<cost+6 || !pcontains(c->code,pc-4) ||
           memcmp(p-4,back,4) || (c->ncode==2 && c->extra_pc-(pc-4)<4)) return 0;
        --priority; cost+=6;
    }
    unsigned char *index=task_ram(c,list+4,4,1);
    if(!index) return 0;
    uint32_t old=ram_get(index,4);
    unsigned char *link=task_ram(c,old+4,4,0);
    if(!link) return 0;
    uint32_t first=ram_get(link,4), node=first;
    if(first==list+8) {
        cost+=2;
        unsigned char *next=task_ram(c,first+4,4,0);
        if(!next || cost>budget) return 0;
        node=ram_get(next,4);
    }
    unsigned char *owner=task_ram(c,node+12,4,0);
    unsigned char *current=task_ram(c,r[3],4,1), *highest=task_ram(c,r[3]+16,4,1);
    if(!owner || !current || !highest || owner==index) return 0;
    ram_put(index,4,first);
    if(node!=first) ram_put(index,4,node);
    r[0]=priority; r[1]=ram_get(owner,4); r[2]=node; r[4]=list+8;
    ram_put(current,4,r[1]); ram_put(highest,4,priority);
    thumb_add(&c->s,first,~r[4],1);
    r[15]=pc+sizeof ops;
    g->executed+=cost;
    return 1;
}

/* The main task calls this routine for a sequence of 40-byte records.
 * Only the path where BOTH mode bytes are zero is constant. The firmware
 * still updates its output, timestamp and scratch stack on every call.
 * Check each executed span and the selected TBB byte (not unused arms).
 * Offsets relative to both firmware entry points are identical. */
static int static_record(struct pcore *c,struct instruction_gate *g,
                         const unsigned char *p,size_t left,uint64_t budget)
{
    static const uint16_t enter[]={
        0xe92d,0x4ff3,0xb081,0x4605,0x2400,0x2700,0x2600,0x7868,0x9000,
        0xf8d5,0xa014,0xf44f,0x3880,0xf44f,0x4900,0x2800,0xd007};
    static const uint16_t fixed[]={0x4657,0xe0f7};
    static const uint16_t mode[]={0xf895,0xa000,0xf1ba,0x0f00,0xd00d};
    static const uint16_t select_mode[]={
        0xf44f,0x4180,0xf44f,0x4240,0xf1ba,0x0f0d,0xd213,0xe8df,0xf00a};
    static const uint16_t finish[]={0x19b8,0x6228,0x9902,0x6269,0xe8bd,0x8ffe};
    uint32_t *r=c->s.r;
    if(budget<28 || left<0x3c4+sizeof finish ||
       (c->ncode==2 && c->extra_pc-r[15]<0x3c4+sizeof finish)) return 0;
    uint32_t obj=r[0], base=r[13]-48;
    unsigned char *record=task_ram(c,obj,40,0);
    if(!record || record[0] || record[1] ||
       !task_ram(c,obj+32,8,1) || !task_ram(c,base,48,0) ||
       (obj<base+48 && base<obj+40)) return 0;
    unsigned char *stack=task_ram(c,base,48,1);
    if(!stack || memcmp(p,enter,sizeof enter) ||
       memcmp(p+0x32,fixed,sizeof fixed) || memcmp(p+0x226,mode,sizeof mode) ||
       memcmp(p+0x24c,select_mode,sizeof select_mode) || p[0x25e]!=0xb3 ||
       memcmp(p+0x3c4,finish,sizeof finish)) return 0;
    /* 13 instructions to BEQ, 2 to B, 3 to BEQ, 5 to TBB, 5 to POP.
     * POP restores R4-R11 and leaves the first three slots in R1-R3. */
    memcpy(stack+4,r,8);
    memcpy(stack+12,r+4,32);
    ram_put(stack+44,4,r[14]);
    ram_put(stack,4,0);
    r[0]=thumb_add(&c->s,ram_get(record+20,4),0,0);
    ram_put(record+32,4,r[0]);
    ram_put(record+36,4,r[1]);
    r[3]=r[1]; r[2]=obj; r[1]=0;
    r[15]=r[14]&~1u;
    g->executed+=28;
    return 1;
}

/* Complete bounded firmware operations. Match the entire instruction
 * sequence and keep the original PC, flags and cost at every exit. No calls
 * to the memory bus until all operands are known to be plain memory. */
/* Keep the infrequent helpers out of the hot interpreter loop. */
#if defined(__GNUC__)
__attribute__((noinline))
#endif
static int firmware_iteration(struct pcore *c,struct instruction_gate *g,
                              uint32_t pc,const unsigned char *p,size_t left)
{
    static const uint16_t search[]={
        0xeb03,0x1042,0x3010,0x8886,0x428e,0xd102,0x8846,0x42a6,0xd005,0x1c52,0x4295,0xdcf3};
    static const uint16_t ordered[]={
        0x1c53,0x461d,0xf850,0x4022,0xf850,0x3023,0x6826,0x681f,0x42be,0xd907,
        0xf840,0x4025,0xf840,0x3022,0x2a00,0xdd02,0x1e52,0xe000,0x1c52,0x428a,0xdbea};
    static const uint16_t compare[]={0x2a04,0xd30d,0xc810,0xc908,0x1f12,0x429c,0xd0f8};
    struct thumb_state *s=&c->s;
    uint32_t *r=s->r;
    uint64_t budget=batch_budget(g);
    if(g->force && !(g->force==1 && g->exception_active)) return 0;
    /* Normalize a nonzero single-word divisor. Stop at the existing
     * division gate. The IT instructions count, suppressed arms do not. */
    if(pc==0x738a || pc==0x72aa) {
        static const uint16_t ops[]={
            0xf04f,0x600,0x2b00,0xbf1f,0xfab3,0xf583,0xfa03,
            0xf405,0xfa24,0xf605,0x405e,0xbf12,0x4316,0xfab2,
            0xf582,0xfa02,0xf405,0xf1c5,0x520,0xbf1e,0xfa22,
            0xfc05,0xea44,0x40c,0x3520,0xea56,0x4c04,0xea4f,
            0x4414,0xbf18,0x1c64,0xf04f,0x800,0xf04f,0x900};
        if(r[3] || !r[2] || left<sizeof ops || budget<13 ||
           (c->ncode==2 && c->extra_pc-pc<sizeof ops) ||
           memcmp(p,ops,sizeof ops)) return 0;
        /* r[2] is nonzero. Normalize in one host operation without
         * changing the guest instruction charge below. */
        unsigned shift=(unsigned)__builtin_clz(r[2]);
        uint32_t norm=r[2]<<shift;
        uint32_t low=norm<<16;
        unsigned cost=13+(low!=0);
        if(budget<cost) return 0;
        r[4]=(norm>>16)+(low!=0);
        r[5]=32-shift;
        r[6]=r[8]=r[9]=0;
        r[12]=low;
        /* CMP zero clears V. ORRS takes C from bit 16 before LSL. */
        s->psr=(s->psr&0x0fffffffu)|((norm&0x10000u)<<13);
        thumb_nz(s,low);
        r[15]=pc+sizeof ops;
        g->executed+=cost;
        return 1;
    }
    if(pc==0x10044992 || pc==0x1004d616) return static_record(c,g,p,left,budget);
    if(pc==0x330 || pc==0x358) return task_context(c,g,pc,p,left,budget);
    if(pc==0x600e || pc==0x60ee) {
        if(task_select(c,g,pc,p,left,budget)) return 1;
        if(g->force) return 0;
        /* RC132 fallback when only the nonempty list check fits. */
        static const uint16_t ready[]={0xeb00,0x0280,0xf851,0x2022,0x2a00,0xd0f7};
        if(left<sizeof ready || budget<4 || memcmp(p,ready,sizeof ready)) return 0;
        unsigned char *a=plain_ptr(c,r[1]+20*r[0],4,0);
        if(!a) return 0;
        uint32_t entry=ram_get(a,4);
        if(!entry) return 0;
        r[2]=entry;
        thumb_add(s,entry,~0u,1);
        r[15]=pc+sizeof ready;
        g->executed+=4;
        return 1;
    }
    if(g->force) return 0;
    if(pc==0x7842) {
        if(left<sizeof compare || ((r[0]|r[1])&3) ||
           memcmp(p,compare,sizeof compare)) return 0;
        unsigned n=0;
        while(n<64 && budget>=7 && r[2]>=4) {
            unsigned char *a=plain_ptr(c,r[0],4,0), *b=plain_ptr(c,r[1],4,0);
            if(!a || !b) break;
            uint32_t x=ram_get(a,4),y=ram_get(b,4);
            r[0]+=4; r[1]+=4; r[2]-=4; r[3]=y; r[4]=x;
            thumb_add(s,x,~y,1);
            ++n;
            budget-=7;
            if(x!=y) { r[15]=pc+sizeof compare; break; }
        }
        g->executed+=7*n;
        return n!=0;
    }
    if(pc==0x1004545e || pc==0x1004e0e2) {
        if(left<sizeof search || budget<8 || memcmp(p,search,sizeof search)) return 0;
        uint32_t base=r[3]+(r[2]<<5)+16;
        unsigned char *a=plain_ptr(c,base+4,2,0);
        if(!a) return 0;
        uint32_t val=ram_get(a,2);
        unsigned cost=8;
        if(val==r[1]) {
            a=plain_ptr(c,base+2,2,0);
            if(!a || budget<11) return 0;
            val=ram_get(a,2);
            if(val==r[4]) return 0;
            cost=11;
        }
        r[0]=base; r[6]=val; ++r[2];
        thumb_add(s,r[5],~r[2],1);
        r[15]=thumb_condition(12,s->psr)?pc:pc+sizeof search;
        g->executed+=cost;
        return 1;
    }
    if(left<sizeof ordered || budget<11 || memcmp(p,ordered,sizeof ordered)) return 0;
    uint32_t addr=r[0]+4*r[2];
    unsigned char *a=plain_ptr(c,addr,4,0), *b=plain_ptr(c,addr+4,4,0);
    if(!a || !b) return 0;
    uint32_t x=ram_get(a,4),y=ram_get(b,4);
    a=plain_ptr(c,x,4,0); b=plain_ptr(c,y,4,0);
    if(!a || !b) return 0;
    uint32_t u=ram_get(a,4),v=ram_get(b,4);
    if(u>v) return 0;
    r[5]=++r[2]; r[4]=x; r[3]=y; r[6]=u; r[7]=v;
    thumb_add(s,r[2],~r[1],1);
    r[15]=thumb_condition(11,s->psr)?pc:pc+sizeof ordered;
    g->executed+=11;
    return 1;
}

static inline int run_block(struct pcore *c,struct instruction_gate *g,
                            uint32_t pc,unsigned char *p,size_t left,uint64_t until)
{
    struct pblock *b=&c->cache[(pc>>1)&4095];
    if(b->pc!=pc || !b->bytes || left<b->bytes ||
       (b->bytes==4 ? memcmp(b->raw,p,4) : b->bytes==2 ? memcmp(b->raw,p,2) :
        b->bytes==6 ? memcmp(b->raw,p,6) : memcmp(b->raw,p,b->bytes)))
        decode_block(b,pc,p,left);
    unsigned k=b->count;
    if(!k || (until>=pc && until-pc<b->bytes) || g->executed>=g->deadline ||
       g->deadline-g->executed<k || (g->force && !(g->force==1 && g->exception_active)) ||
       (g->poll_window && ((g->executed-1)&16383)+k>=16384)) return 0;
    struct thumb_state *s=&c->s;
    uint32_t *r=s->r;
    for(unsigned i=0;i<k;i++) {
        const struct pop *o=b->ops+i;
        unsigned d=o->d,m=o->m;
        uint32_t v=o->imm;
        pc+=o->len;
        switch(o->kind) {
        case 1:r[d]=v; thumb_nz(s,v); break;
        case 2:thumb_add(s,r[d],~v,1); break;
        case 3:r[d]=thumb_add(s,r[d],v,0); break;
        case 4:r[d]=thumb_add(s,r[d],~v,1); break;
        case 5:r[d]=r[m]; break;
        case 6:case 7: {
            unsigned wr=o->kind==7;
            uint32_t a=(m==15?0:r[m])+v;
            unsigned char *q=plain_ptr(c,a,o->width,wr);
            if(!q) {
                r[15]=pc-o->len;
                g->executed+=i;
                return i!=0;
            }
            if(wr) ram_put(q,o->width,r[d]);
            else r[d]=ram_get(q,o->width);
            break;
        }
        case 12:thumb_add(s,r[d],~r[m],1); break;
        case 13:r[d]=thumb_add(s,r[m],v,0); break;
        case 14:r[d]=thumb_add(s,r[m],~v,1); break;
        case 11:if(thumb_condition(m,s->psr)) pc=v; break;
        default:r[d]=thumb_shift(s,o->kind-8,r[m],v);
        }
    }
    r[15]=pc; g->executed+=k;
    return 1;
}
PIX_EXPORT int pix_emu_start(void *cpu,uint64_t start,uint64_t until,uint64_t timeout,size_t count)
{
    struct pcore *c=cpu;
    struct thumb_state *s=&c->s;
    (void)timeout;
    c->stop=c->error=c->irq_stop=0;
    c->fault[0]=0;
    s->r[15]=(uint32_t)start&~1u;
    while(!c->stop && !c->error && s->r[15]!=until) {
        uint32_t pc=s->r[15];
        if(pc>=0xfffffff0u) {
            c->changed=0;
            pintr(c,8);
            if(!c->changed && !c->stop) c->error=5;
            continue;
        }
        if(!pcontains(c->code,pc)) c->code=pfind(c,pc);
        struct pmap *map=c->code;
        if(!map || !map->data || !(map->flags&4) || map->size-(pc-map->base)<2) {
            snprintf(c->fault,sizeof c->fault,"fetch %08x LR %08x",pc,s->r[14]);return 6;
        }
        uint16_t h,w=0;
        unsigned char *p=map->data+(pc-map->base);
        struct instruction_gate *gate=c->fast_gate;
        /* Include the optional point hook (asset lookup) in scalar dispatch.
         * Even the longest cached block cannot reach it from outside here. */
        if(c->ncode==2 && c->extra_pc-pc<32) gate=NULL;
        memcpy(&h,p,2);
        if((h<0x4000 || (h&0xffc0)==0x4280 || (h>=0x4600 && h<0x5000) || (h>=0x6800 && h<0xa000 && (h&2048)) ||
            (h&0xff90)==0xf890) && gate && !count && !(s->psr&0x0600fc00u) && !c->irq_stop &&
           run_block(c,gate,pc,p,map->size-(pc-map->base),until)) continue;
        unsigned len=h>=0xe800?4:2;
        if(len==4) {
            if(map->size-(pc-map->base)<4) return 6;
            memcpy(&w,p+2,2);
        }
        unsigned it=pit(s->psr);
        if(it && (it>>4)>=14) return 7;
        if(it && !thumb_condition(it>>4,s->psr)) {
            s->r[15]+=len;
            set_it(s,(it&7)?(it&224)|((it<<1)&31):0);
            continue;
        }
        c->changed=0;
        if(gate) {
            if(pix_plain_instruction(gate,pc,gate->executed)) ++gate->executed;
            else {
                if(!count && until==UINT32_MAX && !it && !c->irq_stop &&
                   !(c->ncode==2 && c->extra_pc-pc<46) &&
                   (pc==0x738a || pc==0x72aa || pc==0x10044992 || pc==0x1004d616 || pc==0x330 || pc==0x358 || pc==0x7842 || pc==0x1004545e || pc==0x1004e0e2 ||
                    pc==0x10044e58 || pc==0x1004dadc || pc==0x600e || pc==0x60ee) &&
                   firmware_iteration(c,gate,pc,p,map->size-(pc-map->base))) continue;
                service_instruction(c,pc,gate);
            }
        } else for(unsigned j=0;j<c->ncode;j++) {
            struct phook *hook=c->hook+c->code_indices[j];
            if(pc>=hook->lo && pc<=hook->hi) {
                ((void(*)(void*,uint64_t,uint32_t,void*))hook->fn)(c,pc,len,hook->ctx);
                if(c->stop || c->changed) break;
            }
        }
        if(c->stop || (c->irq_stop && !it)) break;
        if(c->changed) continue;
        uint32_t saved=s->psr;
        if(!thumb_step(s,h,w,pload,c) && (c->error || !pextra(c,h,w))) {
            if(c->error) break;
            snprintf(c->fault,sizeof c->fault,"unknown %04x %04x at %08x LR %08x",h,w,pc,s->r[14]);
            return 7;
        }
        if(it) {
            if(h<0x4400 && (h&0xf800)!=0x2800 && (h&0xffc0)!=0x4200 &&
               (h&0xffc0)!=0x4280 && (h&0xffc0)!=0x42c0) s->psr=saved;
            set_it(s,(it&7)?(it&224)|((it<<1)&31):0);
        }
        if(count && !--count) break;
    }
    return c->error;
}
