// SPDX-License-Identifier: GPL-3.0-or-later
static unsigned from_bcd(unsigned x) { return 10*(x>>4)+(x&15); }
static unsigned to_bcd(unsigned x) { return 16*(x/10)+x%10; }
static unsigned days_in_month(unsigned y,unsigned m)
{
    static const unsigned days[]={0,31,28,31,30,31,30,31,31,30,31,30,31};
    return days[m]+(m==2&&y%4==0&&(y%100!=0||y%400==0));
}
static void rtc_tick(struct calendar *r,uint64_t ticks)
{
    if(r->regs[0]&32) return;
    ticks+=r->ms; r->ms=ticks%1000;
    uint64_t seconds=ticks/1000+r->pending;
    if(r->active) { r->pending=seconds; return; }
    r->pending=0;
    if(!seconds) return;
    uint8_t *a=r->regs;
    unsigned y=2000+from_bcd(a[8]),m=from_bcd(a[7]&31),d=from_bcd(a[5]&63);
    unsigned h=from_bcd(a[4]&63),minu=from_bcd(a[3]&127),s=from_bcd(a[2]&127);
    if(!m||m>12||!d||d>days_in_month(y,m)||h>23||minu>59||s>59) return;
    seconds+=3600*h+60*minu+s;
    a[2]=(a[2]&128)|to_bcd(seconds%60); a[3]=to_bcd(seconds/60%60); a[4]=to_bcd(seconds/3600%24);
    unsigned days=seconds/86400;
    a[6]=((a[6]&7)+days)%7;
    d+=days;
    while(d>days_in_month(y,m)) {
        d-=days_in_month(y,m);
        if(++m==13) { m=1; if(++y%100==0) a[7]^=128; }
    }
    a[5]=to_bcd(d); a[7]=(a[7]&128)|to_bcd(m); a[8]=to_bcd(y%100);
}
static unsigned bus_byte(struct board *b,unsigned id,int read,unsigned v)
{
    struct bus *u=b->bus+id;
    if(!read&&u->first) { u->first=0; u->pointer=v&(id?15:255); return 0; }
    unsigned p=u->pointer;
    u->pointer=(p+1)&(id?15:255);
    if(id) {
        struct calendar *r=b->rtc;
        unsigned prev=r->regs[p];
        if(read) return prev;
        if(!p&&(v&32)) r->pending=r->ms=0;
        if((p>=2&&p<=8)||(!p&&((prev^v)&32))) { r->active=1; r->revision+=prev!=v; }
        r->regs[p]=v;
    } else {
        struct camera *c=&b->cam;
        if(!p&&!c->page) { if(read) c->id=1; return 155; }
        if(p==254) {
            if(read) return c->page;
            if(v&128) memset(c->sensor,0,512);
            c->page=v&1;
        } else if(read) return c->sensor[256*c->page+p];
        else c->sensor[256*c->page+p]=v;
    }
    return 0;
}
static void bus_io(struct board *b,unsigned a,int write,unsigned v)
{
    unsigned base=a&~4095u,id=base==0x40011000,status;
    struct bus *u=b->bus+id;
    if(!write) { if(a==base) put32(b,a,reg32(b,a)&~54u); return; }
    if(a==base) {
        if(v&48) {
            if(id) { b->rtc->active=0; rtc_tick(b->rtc,0); }
            u->selected=0; u->awaiting=!!(v&32); status=u->awaiting?48:32;
        } else if((v&6)&&u->selected&&u->reading) {
            put32(b,base+12,bus_byte(b,id,1,0)); status=33;
        } else return;
    } else if(a==base+8) {
        v&=255;
        if(u->awaiting) {
            u->awaiting=0; u->selected=(v>>1)==(id?81:33); u->reading=v&1;
            if(u->selected) {
                if(!u->reading) u->first=1;
                else if(id) b->rtc->active=1;
            }
            status=u->selected?34:36;
        } else if(u->selected&&!u->reading) { bus_byte(b,id,0,v); status=34; }
        else status=36;
    } else return;
    put32(b,base+4,status);
}
#define FLASH 0x60000000u
static void nor_commit(struct board *b)
{
    struct nor *f=b->nor;
    for(unsigned i=0;i<f->used;i++) {
        unsigned a=f->pending[i].a;
        b->g->write_memory(b->cpu,a,&f->pending[i].byte,1);
    }
    f->used=0;
}
static void nor_program(struct board *b,unsigned a,int size,uint64_t v)
{
    struct nor *f=b->nor;
    uint8_t data[8];
    if(size<1||size>8||!within(a,size,FLASH,0x800000)||read_mem(b,a,data,size)) return;
    if(f->used+size>256) nor_commit(b);
    for(int i=0;i<size;i++,a++,v>>=8) {
        unsigned sector=(a-FLASH)>>12;
        uint8_t byte=data[i];
        if(a>=f->start&&(sector>=2046||f->open[sector])) {
            byte&=v;
            f->alias[a-f->start]=byte;
            if(sector<2046) f->dirty[sector]=1;
            if(!i||!(a&4095)) f->writes++;
        }
        if(byte!=(uint8_t)v) {
            f->pending[f->used].a=a;
            f->pending[f->used++].byte=byte;
            b->g->force=2;
        }
    }
}
static void nor_control(struct board *b)
{
    struct nor *f=b->nor;
    unsigned port=0x40022004,v=reg32(b,port);
    if(v&1024) {
        uint64_t a=((uint64_t)(reg32(b,port+4)&65535)<<17)|((reg32(b,port+8)&65535)<<1);
        a&=~4095uLL;
        if(a>=f->start&&a<FLASH+0x800000) {
            unsigned i=(a-FLASH)>>12;
            if(i<2046) f->open[i]=f->dirty[i]=1;
            uint8_t *p=f->alias+(a-f->start);
            memset(p,255,4096); b->g->write_memory(b->cpu,a,p,4096); ++f->erases;
        }
    }
    if(v&16384) put32(b,port+16,0);
    put32(b,port,v&~0x5c00u);
}
