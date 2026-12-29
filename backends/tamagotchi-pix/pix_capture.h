// SPDX-License-Identifier: GPL-3.0-or-later
static int image_ram(unsigned a,unsigned n)
{
    return within(a,n,0x18000000,0x40000)||within(a,n,0x30000000,0x800000);
}
static unsigned split_addr(struct board *b,unsigned a)
{
    return (reg32(b,a)&65535)|(reg32(b,a+4)<<16);
}
static void rgb_to_yuyv(uint8_t *p,unsigned n)
{
    for(unsigned i=0;i<n;i+=4,p+=4) {
        int u=257,v=257;
        for(int j=0;j<4;j+=2) {
            unsigned c=word(p+j);
            int r=c>>11,g=(c>>5)&63,blue=c&31;
            r=(r<<3)|(r>>2); g=(g<<2)|(g>>4); blue=(blue<<3)|(blue>>2);
            p[j]=((66*r+129*g+25*blue+128)>>8)+16;
            u+=(-38*r-74*g+112*blue+128)>>8;
            v+=(112*r-94*g-18*blue+128)>>8;
        }
        p[1]=u/2; p[3]=v/2;
    }
}
static void camera_line(struct board *b)
{
    struct camera *c=&b->cam;
    if(!c->rows) return;
    if(!(c->row%c->rows)) {
        unsigned a=reg32(b,CAP+4),n=c->width*2*c->rows;
        if(image_ram(a,n)) b->g->write_memory(b->cpu,a,c->frames[!c->bank]+c->row*c->width*2,n);
    }
    if(++c->row==c->height) {
        c->row=c->offset=0;
        c->bank=!c->bank;
        c->sw=c->width; c->sh=c->height;
        b->irq|=BIT(10);
    } else b->line=b->g->executed+c->delay;
}
static void camera_tick(struct board *b)
{
    struct camera *c=&b->cam;
    unsigned ctl=reg32(b,CSC),mode=ctl&0xf100,cap=reg32(b,CAP);
    int offline=mode==0xf100||(mode==0xe100&&!(ctl&64));
    int on=(cap&0x9000)==0x9000;
    if(!offline) c->used=c->photo=0;
    if(offline||(c->id&&c->sw)) for(unsigned i=0;i<2;++i) {
        unsigned port=CSC+256+i*16,a=reg32(b,port),n=reg32(b,port+4),dma=reg32(b,port+8);
        if(!(dma&1)) continue;
        if(offline) {
            if(dma&8) a=split_addr(b,CSC+24+8*i);
            if(!n||!image_ram(a,n)) continue;
            if(!i) {
                if((n&3)||n>65536-c->used) continue;
                uint8_t *out=c->fifo+c->used;
                if(read_mem(b,a,out,n)) continue;
                int placeholder=c->sw&&a==0x18005100&&n==2048&&reg32(b,CSC+40)==128;
                for(unsigned j=0;placeholder&&j<n;j+=2) placeholder=word(out+j)==0x2965;
                if(mode==0xe100) pix_yuyv565(out,n);
                else if(placeholder) {
                    pix_scale_yuyv(c->frames[c->bank],IMAGE_SIZE,out,c->sw,c->sh,128,128,c->photo,8);
                    c->photo=(c->photo+8)%128;
                } else rgb_to_yuyv(out,n);
                c->used+=n;
            } else {
                if(n>c->used) continue;
                b->g->write_memory(b->cpu,a,c->fifo,n);
                c->used-=n; memmove(c->fifo,c->fifo+n,c->used);
            }
        } else if(i) {
            unsigned w=reg32(b,CSC+44),h=reg32(b,CSC+48);
            if(!n||!image_ram(a,n)||w<2||w>640||h>480||n%(2*w)||
               !pix_scale_yuyv(c->frames[c->bank],IMAGE_SIZE,c->scaled,c->sw,c->sh,w,h,c->offset,n/(2*w))) {
                if(!on) put32(b,port+8,dma&~1u);
                continue;
            }
            if(mode==0xe100) pix_yuyv565(c->scaled,n);
            b->g->write_memory(b->cpu,a,c->scaled,n);
            c->offset+=n/(2*w);
        }
        put32(b,port+8,dma&~1u); b->irq|=BIT(50+i);
    }
    if(!c->id) return;
    if(c->active!=on) { c->active=on; host(b,ACTIVE,on,NULL,0); }
    if(!on) {
        c->row=0; b->line=UINT64_MAX; b->irq&=~(BIT(10)|BIT(11)); return;
    }
    if(c->row||(b->irq&(BIT(10)|BIT(11)))||b->ticks<c->next) return;
    unsigned w=reg32(b,CAP+16),n=reg32(b,CAP+0x114),rows=cap&512?8:16;
    if(!(reg32(b,CAP+0x118)&1)||!w||(w&1)||w>640||!n||n>960*w||n%(2*w*rows)) return;
    c->height=n/(2*w); c->width=w; c->rows=rows;
    host(b,CAPTURE,w,c->frames[!c->bank],n);
    c->next=b->ticks+33;
    b->irq|=BIT(11);
}
static void codec_write(struct board *b,unsigned a,unsigned v)
{
    unsigned base=a&~4095u,off=a-base,id=base==0x40028000;
    struct codec *c=b->codec+id;
    if(off==16) {
        if((c->ctrl&2048)&&c->pos<128) c->table[c->pos++]=v;
        return;
    }
    b->g->force=2;
    if(!off) {
        if((v&2048)&&!(c->ctrl&2048)) c->pos=0;
        if((c->ctrl^v)&32768) {
            if(v&32768) put32(b,a+4,reg32(b,a+4)&~32768u);
            else {
                c->used=c->busy=c->size=c->offset=c->length=0;
                c->output=NULL;
                b->irq&=~(id?(BIT(13)|BIT(14)):(BIT(12)|BIT(55)|BIT(56)));
                host(b,RESET_CODEC,id,NULL,0);
            }
        }
        c->ctrl=v;
        return;
    }
    if(!(v&1)||!(c->ctrl&32768)) return;
    unsigned addr=reg32(b,a-8),n=reg32(b,a-4);
    if(!n) return;
    if(off==264&&!c->busy&&n<=JPEG_SIZE-c->used&&dma_ok(b,addr,n,0)) {
        if(read_mem(b,addr,c->input+c->used,n)) return;
        if(id&&!c->used) host(b,HEADER,addr,c->input,n);
        c->used+=n; c->busy=1;
    } else if(off==280&&(c->ctrl&4096)&&dma_ok(b,addr,n,1)) {
        if(!id&&!c->output&&!host(b,HEADER,addr,NULL,0)) return;
        c->dst=addr; c->size=n;
    }
}
static void codec_service(struct board *b,unsigned id)
{
    unsigned base=id?0x40028000:0x40027000,irq=id?13:55;
    struct codec *c=b->codec+id;
    if(c->busy) {
        c->busy=0; put32(b,base+264,reg32(b,base+264)&~1u);
        b->irq|=BIT(irq);
    }
    if(!c->size||(!id&&!(c->ctrl&1024))) return;
    if(!c->output) {
        int64_t n=host(b,CODEC,id,c->input,c->used);
        if(n<0) return;
        c->length=n;
        c->output=(const uint8_t *)(uintptr_t)host(b,RESULT,id,NULL,0);
    }
    if(!c->output||c->offset>=c->length) return;
    unsigned n=c->length-c->offset;
    if(id&&n<c->size) return;
    if(n>c->size) n=c->size;
    b->g->write_memory(b->cpu,c->dst,c->output+c->offset,n);
    if(!id) put32(b,base+276,n);
    c->offset+=n; c->size=0;
    put32(b,base+280,reg32(b,base+280)&~1u);
    b->irq|=BIT(irq+1);
    if(c->offset==c->length) {
        put32(b,base+4,reg32(b,base+4)|32768);
        if(!id) b->irq|=BIT(12);
    }
}
