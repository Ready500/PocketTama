// SPDX-License-Identifier: GPL-3.0-or-later
#define PPU 0x40050000u
#define PIXELS (128*128)
struct panel {
    uint8_t rgb[3*PIXELS], seen[PIXELS], scan[3*PIXELS], pending[3*PIXELS];
    uint16_t pixels[PIXELS], raw[PIXELS], slices[2][PIXELS];
    uint8_t sprite[PIXELS], runs[6*PIXELS], params[4];
    uint64_t next_scan, refresh, start, written, shown;
    unsigned cycles, count, cmd, x, y, x0, x1, y0, y1, remaining, mode, flags;
    int sleeping, on, ready, last, last_bgr, blank, ppu, text3, slicing, rows, page, valid;
};
#include <stdlib.h>
#include "pix_audio.h"
#define BIT(n) (UINT64_C(1)<<(n))
#define JPEG_MASK (BIT(12)|BIT(13)|BIT(14)|BIT(55)|BIT(56))
typedef unsigned __int128 wide;
typedef int64_t (*host_fn)(int,uint64_t,void*,unsigned);
enum event { CLEAR, FRAME, DUE, AUDIO, PACE, INPUT, ACTIVE, CAPTURE, RESET_CODEC, HEADER, CODEC, RESULT };
#include "pix_camera.h"
#include "pix_storage.h"
struct board {
    struct calendar *rtc;
    struct nor *nor;
    struct bus bus[2];
    struct camera cam;
    struct codec codec[2];
    struct instruction_gate *g;
    void *cpu;
    host_fn callback;
    uint8_t *sram,*external,*vram;
    struct panel lcd;
    struct pwm sound;
    uint64_t displays,ticks,irq,enabled,soft,budget,hz,step,scale,epoch,next,timer,line,count;
    wide edge;
    unsigned ctrl,reload,flag,xip,done[2],party;
    uint8_t priority[80];
};
static int64_t host(struct board *b,int e,uint64_t arg,void *data,unsigned len)
{
    return b->callback(e,arg,data,len);
}
static int read_mem(struct board *b,uint32_t a,void *p,unsigned n)
{
    return b->g->read_memory(b->cpu,a,p,n);
}
static uint32_t reg32(struct board *b,uint32_t a)
{
    uint32_t v=0;
    read_mem(b,a,&v,4);
    return v;
}
static void put32(struct board *b,uint32_t a,uint32_t v)
{
    b->g->write_memory(b->cpu,a,&v,4);
}
static int within(uint64_t a,unsigned n,unsigned base,unsigned size)
{
    return a>=base && n<=size && a-base<=size-n;
}
static const uint8_t *ram(struct board *b,uint64_t a,unsigned n)
{
    if (within(a,n,0x18000000,0x40000)) return b->sram+(a-0x18000000);
    if (within(a,n,0x30000000,0x800000)) return b->external+(a-0x30000000);
    if (within(a,n,PPU+4096,0x7000)) return b->vram+(a-PPU-4096);
    return NULL;
}
#include "pix_video.h"
static int dma_ok(struct board *b,unsigned a,unsigned n,int write)
{
    return within(a,n,0,65536)||within(a,n,0x18000000,0x40000)||
           within(a,n,0x30000000,0x800000)||(!write&&
           (within(a,n,0x60000000,0x800000)||within(a,n,0x10000000,b->xip)));
}
static void graphics_dma(struct board *b)
{
    uint32_t r[6];
    uint16_t data[8192];
    if(read_mem(b,PPU+84,r,sizeof r)||!(r[0]&32768)) return;
    unsigned dst=(r[4]<<16)|(r[3]&65535),src=(r[2]<<16)|(r[1]&65535);
    unsigned n=((r[5]&8191)+1)*2;
    if((dst&1)||!within(dst,n,PPU+4096,0x7000)) return;
    if(src>>16) {
        if(!dma_ok(b,src,n,0)&&!within(src,n,PPU+4096,0x7000)) return;
        if(read_mem(b,src,data,n)) return;
    } else for(unsigned i=0;i<n/2;i++) data[i]=src;
    b->g->write_memory(b->cpu,dst,data,n);
    put32(b,PPU+84,r[0]&~32768u);
}
static uint64_t ceiling(wide n,uint64_t d) { return (n+d-1)/d; }
static uint64_t period(struct board *b) { return (b->reload+1)*b->hz*((b->ctrl&4)?1:8); }
static void deadlines(struct board *b)
{
    uint64_t d=b->budget;
    if(b->next<d) d=b->next;
    if(b->line<d) d=b->line;
    if(b->timer<d) d=b->timer;
    b->g->deadline=d;
}
#include "pix_capture.h"
#include "pix_devices.h"
static void board_service(struct board *b)
{
    struct instruction_gate *g=b->g;
    uint64_t t=g->executed;
    if(t>=b->budget) { g->stop(b->cpu); return; }
    if(b->nor->used) nor_commit(b);
    if(g->force==2) { codec_service(b,0); codec_service(b,1); }
    if(t>=b->line) {
        b->line=UINT64_MAX;
        if((reg32(b,CAP)&0x9000)==0x9000) b->irq|=BIT(11);
        else b->cam.row=0;
    }
    if(t>=b->timer) {
        wide now=(wide)t*b->scale;
        uint64_t dt=period(b);
        b->edge+=((now-b->edge)/dt+1)*dt;
        b->timer=ceiling(b->edge,b->scale);
        b->flag=1;
        if(b->ctrl&2) g->pending_status|=1u<<26;
    }
    if(t>=b->next) {
        uint64_t old=b->ticks;
        uint64_t ticks=(wide)(t-b->epoch)*b->step/b->hz;
        /* A rejected pacing edge has not advanced RTC or PWM. Keep it
         * due at this instruction so resume commits it exactly once. */
        int64_t elapsed=host(b,PACE,ticks,NULL,0);
        if(elapsed<0) { g->stop(b->cpu); return; }
        b->ticks=ticks;
        b->next=b->epoch+ceiling((wide)(b->ticks+1)*b->hz,b->step);
        /* A host callback can stop execution, never advance guest time. */
        rtc_tick(b->rtc,b->ticks-old);
        while(old++<b->ticks) {
            pwm_tick(&b->sound);
            if(b->sound.used==480) {
                host(b,AUDIO,0,b->sound.samples,960);
                b->sound.used=0;
            }
        }
    }
    deadlines(b);
    uint64_t mask=(b->irq|(b->soft&JPEG_MASK))&b->enabled;
    if(mask&48) {
        unsigned en=reg32(b,PPU+176);
        if(!(en&2)) mask&=~BIT(4);
        if(!(en&1)) mask&=~BIT(5);
    }
    unsigned v=0;
    if(g->pending_status&BIT(28)) v=14;
    if((g->pending_status&BIT(26))&&(!v||b->priority[15]<b->priority[v])) v=15;
    while(mask) {
        unsigned i=16+__builtin_ctzll(mask);
        if(!v||b->priority[i]<b->priority[v]) v=i;
        mask&=mask-1;
    }
    g->force=!!v;
    if(v) g->highest_priority=b->priority[v];
    if(v&&!g->exception_active) g->run->vector=v;
    else ++g->executed;
}
PIX_EXPORT void pix_board_io(void *cpu,int access,uint64_t address,int size,int64_t value,struct board *b)
{
    struct instruction_gate *g=b->g;
    unsigned a=address,v=value,write=access==17;
    uint64_t t=g->executed;
    if(write&&(within(a,1,0xe000ed18,12)||within(a,1,0xe000e400,64))) {
        unsigned i=a>=0xe000ed18?a-0xe000ed18+4:a-0xe000e400+16;
        unsigned limit=i<16?16:80;
        for(int k=0;k<size&&i<limit;k++,i++,v>>=8) b->priority[i]=v;
        g->pend_priority=b->priority[14]; g->tick_priority=b->priority[15];
        g->force=2;
        return;
    }
    if(write&&within(a,1,FLASH,0x800000)) { nor_program(b,a,size,value); return; }
    if(size!=4 || (a&3)) return;
    if(within(a,4,0x40010000,8192)) { bus_io(b,a,write,v); return; }
    if(write&&within(a,4,0x40027000,8192)) { codec_write(b,a,v); return; }
    if(!write&&a==0x40022004) { nor_control(b); return; }
    if(within(a,4,0xe000e010,12)) {
        unsigned off=a&15;
        if(!write) {
            if(!off) { put32(b,a,b->ctrl|(b->flag<<16)); b->flag=0; }
            if(off==8 && b->timer!=UINT64_MAX) {
                wide now=(wide)t*b->scale;
                uint64_t n=b->edge>now?ceiling(b->edge-now,b->hz*((b->ctrl&4)?1:8))-1:0;
                put32(b,a,n>b->reload?b->reload:n);
            }
            return;
        }
        unsigned old=b->ctrl;
        if(!off) b->ctrl=v&7;
        if(off==4) b->reload=v&0xffffff;
        if(off==8) b->flag=0;
        if(!(b->ctrl&1)) b->timer=UINT64_MAX;
        else {
            if(b->next==UINT64_MAX) { b->epoch=t; b->next=t+ceiling(b->hz,b->step); }
            if(off==8||!(old&1)||((old^b->ctrl)&4)) {
                b->edge=(wide)t*b->scale+period(b);
                b->timer=ceiling(b->edge,b->scale);
            }
        }
        deadlines(b);
    } else if(a>=0xe000e100&&a<=0xe000e284) {
        unsigned bank=a&~7u,shift=(a&4)*8;
        uint64_t m=(uint64_t)v<<shift;
        if(!write) put32(b,a,(bank<0xe000e200?b->enabled:b->soft|(b->irq&JPEG_MASK))>>shift);
        else {
            if(bank==0xe000e100) b->enabled|=m;
            if(bank==0xe000e180) b->enabled&=~m;
            if(bank==0xe000e200) b->soft|=m;
            if(bank==0xe000e280) { b->soft&=~m; b->irq&=~(m&JPEG_MASK); }
            g->force=2;
        }
    } else if(a==0x40020008||a==0x40020018) {
        unsigned *done=b->done+((a>>4)&1);
        if(!write) { if(*done) put32(b,a,reg32(b,a)&~1u); *done=0; return; }
        *done=0;
        unsigned dst=reg32(b,a-8),n=reg32(b,a-4),src=reg32(b,a+4);
        if((v&1)&&n&&dma_ok(b,src,n,0)&&dma_ok(b,dst,n,1)) {
            void *data=malloc(n);
            if(data&&!read_mem(b,src,data,n)&&!g->write_memory(cpu,dst,data,n)) *done=1;
            free(data);
        }
    } else if(!write) {
        if(a==PPU+84) graphics_dma(b);
        if(a==PPU+180) {
            unsigned status=((b->lcd.blank||(b->irq&16))?2:0)|!!(b->irq&32);
            put32(b,a,status);
            display_wait(cpu,g,g->run->frame->frame_regs[6],g->run->frame->frame_regs[5],status);
        }
        if(a==PPU+192) put32(b,a,reg32(b,a)&~1u);
        if(a==0x40003000||a==0x40006000) put32(b,a,reg32(b,a)&~2u);
    } else if(a==0x4003a004 && (v&0x8001)==0x8001) {
        put32(b,a+4,800<<6); b->irq|=BIT(9); g->force=2;
    } else if(a==PPU+176) g->force=2;
    else if(a==PPU+180) {
        if(v&2) b->irq&=~BIT(4);
        if(v&1) b->irq&=~BIT(5);
    } else if(a==PPU+192) lcd_transfer(&b->lcd,v&31,reg32(b,PPU+200));
    else if(a==PPU) {
        int enabled=(v&24)==24;
        if(enabled!=b->lcd.text3) b->lcd.slicing=b->lcd.valid=b->lcd.rows=0;
        b->lcd.text3=enabled;
    } else if(within(a,4,0x40006000,56)) pwm_write(&b->sound,a-0x40006000,v);
}
/* Pointer-free suspend record. Host callbacks, memory mappings and the
 * the CPU instance are always rebuilt in the receiving process. */
struct suspended_board {
    uint64_t executed;
    uint32_t pending, exception;
    struct bus bus[2];
    struct camera cam;
    uint8_t peripheral[sizeof(struct board)-offsetof(struct board,lcd)];
};
PIX_EXPORT int pix_suspend_size(void) { return sizeof(struct suspended_board); }
PIX_EXPORT int pix_suspend(struct board *b, struct suspended_board *s)
{
    if(b->codec[0].busy || b->codec[1].busy || b->rtc->active) return 0;
    s->executed=b->g->executed;
    s->pending=b->g->pending_status;
    s->exception=b->g->exception_active;
    memcpy(s->bus,b->bus,sizeof(s->bus));
    memcpy(&s->cam,&b->cam,sizeof(s->cam));
    memcpy(s->peripheral,&b->lcd,sizeof(s->peripheral));
    return 1;
}
PIX_EXPORT uint64_t pix_resume(struct board *b, const struct suspended_board *s)
{
    b->g->executed=s->executed;
    b->g->pending_status=s->pending;
    b->g->exception_active=s->exception;
    memcpy(b->bus,s->bus,sizeof(b->bus));
    memcpy(&b->cam,&s->cam,sizeof(b->cam));
    memcpy(&b->lcd,s->peripheral,sizeof(s->peripheral));
    /* The board snapshot includes SHPR, but the dispatch gate is new.
     * A zero cached priority could let PendSV or SysTick bypass BASEPRI
     * while the interrupted task still owns a critical section. */
    b->g->pend_priority=b->priority[14];
    b->g->tick_priority=b->priority[15];
    b->sound.used=0;
    deadlines(b);
    b->g->force=2;
    return b->ticks;
}
PIX_EXPORT unsigned pix_board_size(void) { return sizeof(struct board); }
PIX_EXPORT void pix_board_init(struct board *b,struct instruction_gate *g,void *cpu,host_fn cb,
    void *sram,void *external,void *vram,const uint64_t *config,struct calendar *rtc,struct nor *nor)
{
    b->g=g; b->cpu=cpu; b->callback=cb; g->board=b;
    b->sram=sram; b->external=external; b->vram=vram;
    b->budget=config[0]; b->hz=config[1]; b->step=config[2]*1000;
    b->scale=config[2]*config[3]; b->xip=config[4]; b->party=config[5];
    b->rtc=rtc; b->nor=nor; b->cam.delay=ceiling(b->hz,b->step*2);
    b->next=b->timer=b->line=UINT64_MAX;
    struct panel *p=&b->lcd;
    p->x0=p->x=2; p->x1=129; p->y0=p->y=p->sleeping=1; p->y1=128;
    p->remaining=PIXELS; p->cycles=12300; p->shown=UINT64_MAX;
    deadlines(b);
}
PIX_EXPORT void pix_board_snapshot(struct board *b)
{
    struct instruction_gate *g=b->g;
    unsigned dst,row,n=b->party?128:PIXELS;
    if(!b->lcd.last||g->read_register(b->cpu,g->r0+4,&dst)||g->read_register(b->cpu,g->r0+5,&row)
       ||row>=128||(row&&!b->party)||!dma_ok(b,dst,2*n,1)) return;
    uint16_t data[PIXELS];
    for(unsigned i=0;i<n;i++) {
        unsigned c=b->lcd.pixels[128*row+i];
        data[i]=b->lcd.last_bgr?swap565(c):c;
    }
    if(g->write_memory(b->cpu,dst,data,n*2)) return;
    dst+=2*n; row=128;
    unsigned pc=b->party?0x10047c0d:0x1003f0db;
    g->write_register(b->cpu,g->r0+4,&dst);
    if(!b->party) g->write_register(b->cpu,g->r0+5,&row);
    g->write_register(b->cpu,g->r0+6,&row);
    g->write_register(b->cpu,g->run->frame->frame_regs[6],&pc);
}
PIX_EXPORT int pix_board_run(struct board *b,uint32_t entry)
{
    struct instruction_gate *g=b->g;
    int status;
    while((status=pix_run_until_irq(b->cpu,g->run,entry))==1) {
        unsigned v=g->exception_active=g->run->vector;
        entry=g->run->handler|1;
        if(v==20) ++b->displays;
        if(v==15) {
            g->pending_status&=~(1u<<26);
            g->buttons=host(b,INPUT,++b->count,NULL,0);
            video_tick(b);
            camera_tick(b);
            deadlines(b);
            if(b->irq) g->force=2;
        } else if(v>=16 && v!=20 && v!=21) {
            uint64_t bit=BIT(v-16);
            b->irq&=~bit;
            b->soft&=~bit;
            if(v==27) {
                camera_line(b);
                deadlines(b); g->force=2;
            }
        }
    }
    nor_commit(b);
    if(b->sound.used) host(b,AUDIO,0,b->sound.samples,b->sound.used*2);
    return status;
}
PIX_EXPORT void pix_calendar(struct calendar *r,uint64_t elapsed) { rtc_tick(r,elapsed); }

PIX_EXPORT uint64_t pix_display_count(struct board *b) { return b->displays; }

/* Host supplies a mapped, validated archive. Only the guest lookup can
 * install it, and only if the original loader left bank 7 empty. */
PIX_EXPORT void pix_asset_lookup(void *cpu,uint64_t address,unsigned size,struct board *b)
{
    uint32_t asset,bank[4]={0},slot=b->party?0x3000e68c:0x3000e480;
    if(b->g->read_register(cpu,b->g->r0+1,&asset)||asset>>12!=7||
       read_mem(b,slot,bank,16)||bank[0]||bank[1]||bank[2]||bank[3]) return;
    if(host(b,12,0,bank,16)==1) b->g->write_memory(cpu,slot,bank,16);
}
