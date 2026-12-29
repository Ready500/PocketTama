
static uint16_t word(const uint8_t *p) { return p[0] | p[1]<<8; }
static unsigned swap565(unsigned c) { return (c>>11) | (c&2016) | ((c&31)<<11); }
static int coord(unsigned v) { return (int)((v&1023)^512)-512; }

static void lcd_transfer(struct panel *p, unsigned mode, unsigned data)
{
    unsigned v=data&255;
    if (mode==5) {
        p->cmd=v; p->count=0;
        if (v==16 || v==40) p->next_scan=p->ready=0;
        if (v==16 || v==17) p->sleeping=v==16;
        if (v==40 || v==41) p->on=v==41;
        if (v==44) { p->x=p->x0; p->y=p->y0; }
        return;
    }
    uint8_t *a=p->params, rgb[3];
    if (mode==7) {
        if (p->count>=4) p->count=0;
        a[p->count++]=v;
        switch (p->cmd) {
        case 0xb1:
            if (p->count<3) return;
            p->cycles=(40+2*(a[0]&15))*(130+(a[1]&63)+(a[2]&63)); p->next_scan=0;
            break;
        case 42: case 43:
            if (p->count<4) return;
            if (p->cmd==42) { p->x0=a[0]*256+a[1]; p->x1=a[2]*256+a[3]; }
            else { p->y0=a[0]*256+a[1]; p->y1=a[2]*256+a[3]; }
            break;
        case 54: p->flags=v; break;
        case 58: p->mode=v&7; break;
        case 44: case 60:
            if (p->mode==5 && p->count==2) data=a[0]*256+a[1];
            else if (p->mode!=6 || p->count!=3) return;
            goto paint;
        default: return;
        }
        p->cmd=0;
        return;
    }
    if (mode!=15 || p->mode!=5 || (p->cmd!=44 && p->cmd!=60)) return;
paint:
    p->count=0;
    if (p->x1<p->x0 || p->y1<p->y0) return;
    if (p->mode==5) {
        uint16_t color=data;
        pix_rgb888(&color,rgb,1,p->flags&8);
    } else for (int i=0;i<3;i++) rgb[p->flags&8?2-i:i]=(a[i]&252)|(a[i]>>6);
    int x=(int)(p->flags&32?p->y:p->x)-2, y=(int)(p->flags&32?p->x:p->y)-1;
    if (p->flags&64) x=127-x;
    if (p->flags&128) y=127-y;
    if ((unsigned)x<128 && (unsigned)y<128) {
        unsigned pos=128*y+x;
        if (!p->seen[pos]) { p->seen[pos]=1; --p->remaining; }
        memcpy(p->rgb+3*pos,rgb,3);
        ++p->written;
    }
    if (p->x<p->x1) ++p->x;
    else { p->x=p->x0; p->y=p->y<p->y1?p->y+1:p->y0; }
}

static void put_pixel(struct panel *p, unsigned pos, unsigned top, int sprite, unsigned alpha)
{
    unsigned value=top;
    if (alpha<16 && !(sprite && p->sprite[pos])) {
        unsigned prev=p->raw[pos], inv=16-alpha;
        unsigned rb=(top&0xf81f)*alpha+(prev&0xf81f)*inv;
        unsigned g=(top&0x7e0)*alpha+(prev&0x7e0)*inv;
        value=((rb>>4)&0xf81f)|((g>>4)&0x7e0);
    }
    p->pixels[pos]=value; p->raw[pos]=top; p->sprite[pos]=sprite;
}

static const unsigned depths[]={2,4,0,8};
static void layer(struct board *b, uint32_t *r, unsigned n, unsigned alpha)
{
    struct panel *p=&b->lcd;
    uint32_t *t=r+1+n*9;
    unsigned attr=t[2], ctl=t[3], size=(ctl>>8)&3, bits=ctl&8?16:depths[attr&3];
    if (size==3 || !bits) return;
    unsigned tw=8<<((attr>>4)&3), th=8<<((attr>>6)&3), bytes=tw*th*bits/8;
    unsigned width=512<<size, scroll=t[0]&(width-1), height=width/2;
    int scale=ctl&64?r[34]&7:0;
    int offset=scale && scale<4 ? ((int)((r[35]&2047)^1024)-1024)>>1 : 0;
    uint64_t nums=2ull*t[4]-0x40051000u, attrs=2ull*t[5]-0x40051000u;
    unsigned pattern=(t[8]<<16)|(t[7]&65535);
    const uint8_t *pal=b->vram+0x3000+512*n+1024*((r[0]>>(5+n))&1);
    for (unsigned y=0;y<128;++y) {
        if ((t[6]&0x3fffffff) && !(t[6]&(1u<<(y/8)))) continue;
        int sy=(int)y-offset;
        sy=((scale>=4?sy/2:sy*(scale+1))+t[1])&(height-1);
        unsigned row=sy%th;
        if (attr&8) row=th-1-row;
        int bitmap=ctl&1;
        for (int x=bitmap?0:-(int)(scroll%tw);x<128;x+=bitmap?128:tw) {
            unsigned cell=ctl&4?0:bitmap?(unsigned)sy:(sy/th)*(width/tw)+((x+scroll)%width)/tw;
            const uint8_t *num=ram(b,nums+2*cell,2), *at=ram(b,attrs+cell,1);
            if (!num) continue;
            unsigned bank=(attr>>8)&15, blend=ctl&128, shift=0;
            const uint8_t *data;
            if (bitmap) {
                if (!at) continue;
                unsigned base=((r[36]>>(16*n))<<24)|(*at<<16)|word(num);
                shift=(scroll*bits%8)/bits;
                data=ram(b,(uint64_t)base+scroll*bits/8,((128+shift)*bits+7)/8);
            } else {
                if (!(ctl&2) && at) { bank=*at&15; blend=*at&64; }
                data=ram(b,pattern+(uint64_t)word(num)*bytes,bytes);
                if (data) data+=row*tw*bits/8;
            }
            if (!data) continue;
            for (int i=x<0?-x:0;i<(bitmap?128:(int)tw) && x+i<128;++i) {
                unsigned k=bitmap?i+shift:attr&4?tw-1-i:(unsigned)i, c;
                if (bits==16) {
                    c=word(data+2*k);
                    if (c==65535) continue;
                    if (bitmap && (p->flags&8)) c=swap565(c);
                } else {
                    unsigned idx=(data[k*bits/8]>>((k*bits)&7))&((1u<<bits)-1);
                    c=word(pal+2*(idx+(bits==8?0:bank*16)));
                    if (c&32768) continue;
                    c=((c&0x7fe0)<<1)|((c&512)>>4)|(c&31);
                }
                put_pixel(p,y*128+x+i,c,0,blend?alpha:16);
            }
        }
    }
}

static void render_ppu(struct board *b)
{
    struct panel *p=&b->lcd;
    uint32_t r[61];
    read_mem(b,PPU,r,sizeof r);
    if (!(r[0]&16)) { p->ready=0; host(b,CLEAR,0,NULL,0); return; }
    unsigned alpha=r[27]&31;
    if (alpha>16) alpha=16;
    memset(p->sprite,0,PIXELS);
    for (unsigned i=0;i<PIXELS;++i) p->raw[i]=p->pixels[i]=r[28];
    for (unsigned depth=0;depth<4;++depth) {
        if (!(r[0]&8)) {
            for (unsigned n=0;n<2;++n)
                if ((r[0]&(1<<n)) && ((r[3+9*n]>>12)&3)==depth) layer(b,r,n,alpha);
        } else if (p->valid && ((r[60]>>12)&3)==depth) {
            for (unsigned i=0;i<PIXELS;++i) {
                unsigned c=p->slices[p->page][i];
                if (c!=65535) put_pixel(p,i,c,0,16);
            }
        }
        if (!(r[0]&4)) continue;
        for (int i=0;i<256;++i) {
            const uint8_t *s=b->vram+0x5800+i*8;
            unsigned a=word(s+6), u=word(s+2), v=word(s+4), bits=depths[a&3];
            if (!(a&32768) || ((a>>12)&3)!=depth || !bits) continue;
            unsigned w=8<<((v>>10)&7), h=8<<(v>>13);
            if (w>256 || h>256) continue;
            static const int scales[]={1,2,8,4};
            int scale=a&128?scales[(a>>4)&3]:1;
            int x=64+coord(u)-(int)w*scale/2, y=64-coord(v)-(int)h*scale/2;
            if (x>=128 || y>=128 || x<=-(int)w*scale || y<=-(int)h*scale) continue;
            unsigned bytes=w*h*bits/8;
            const uint8_t *data=ram(b,((r[20]<<16)|(r[19]&65535))+(uint64_t)word(s)*bytes,bytes);
            if (!data) continue;
            const uint8_t *pal=b->vram+0x3800+((a>>8)&15)*(bits==8?512:32);
            int32_t matrix[6];
            if (a&128) {
                const uint8_t *m=b->vram+0x6000+(u>>10)*16;
                for (int j=0;j<4;++j) matrix[j]=(int16_t)word(m+2*j);
                memcpy(matrix+4,m+8,8);
            }
            unsigned len=sprite_runs(p->runs,data,pal,x,y,w,h,bits,a,a&128?matrix:NULL,scale);
            for (unsigned j=0;j<len;) {
                unsigned pos=word(p->runs+j), count=p->runs[j+2];
                j+=4;
                for (;count;--count,j+=2) put_pixel(p,pos++,word(p->runs+j),1,a&0x4000?alpha:16);
            }
        }
    }
    pix_brightness(p->pixels,r[29],r[30],r[31],r[32],r[33]);
    p->last_bgr=p->flags&8;
    pix_rgb888(p->pixels,p->scan,PIXELS,p->last_bgr);
    memcpy(p->pending,p->scan,sizeof p->scan);
    p->last=p->ready=1;
}

static void video_tick(struct board *b)
{
    struct panel *p=&b->lcd;
    uint64_t t=b->ticks;
    p->ppu=!!(reg32(b,PPU+192)&256);
    p->blank=0;
    if (!p->ppu) p->refresh=0;
    else if (!p->refresh) p->refresh=t+9;
    else if (t>=p->refresh) {
        p->refresh=t+9;
        p->blank=1;
        b->irq|=BIT(4);
        if (p->on && !p->sleeping && host(b,DUE,0,NULL,0)) render_ppu(b);
    }
    if (!p->text3) b->irq&=~BIT(5);
    else {
        uint32_t r[5];
        read_mem(b,PPU+256,r,sizeof r);
        int h=r[3], w=r[4], slice=(reg32(b,PPU+240)&1)?16:8;
        if (!(r[0]&1) || w<1 || w>1280 || h<1 || h>720) p->slicing=p->rows=p->valid=0;
        else {
            if (!p->slicing) { p->start=t-1; p->slicing=1; }
            if (h>128) h=128;
            if (p->rows<h && (unsigned)(p->rows/slice)<(t-p->start)*((h+slice-1)/slice)/9) {
                unsigned base=r[1+((p->rows/slice)&1)], bytes=w>128?256:w*2;
                uint16_t *dst=p->slices[!p->page];
                if (!p->rows) memset(dst,255,2*PIXELS);
                for (int i=0;i<slice && p->rows<h;i++,p->rows++) {
                    const uint8_t *src=ram(b,(uint64_t)base+i*w*2,bytes);
                    if (src) memcpy(dst+128*p->rows,src,bytes);
                }
                if (p->rows==h) { p->page=!p->page; p->valid=1; p->rows=0; p->start+=9; }
                b->irq|=BIT(5);
            }
        }
    }
    if (p->sleeping || !p->on) {
        p->next_scan=p->ready=0;
        p->shown=UINT64_MAX;
        host(b,CLEAR,0,NULL,0);
        return;
    }
    if (p->ppu) p->shown=UINT64_MAX;
    else if ((!p->remaining || p->last) && p->shown!=p->written && host(b,DUE,0,NULL,0)) {
        p->shown=p->written;
        p->ready=!!p->written;
        if (p->ready) memcpy(p->pending,p->rgb,sizeof p->rgb);
        else host(b,CLEAR,0,NULL,0);
    }
    uint64_t now=t*850;
    if (!p->next_scan) p->next_scan=now+p->cycles;
    if (now>=p->next_scan) {
        p->next_scan+=((now-p->next_scan)/p->cycles+1)*p->cycles;
        if (p->ready) host(b,FRAME,0,p->pending,sizeof p->pending);
        p->ready=0;
    }
}
