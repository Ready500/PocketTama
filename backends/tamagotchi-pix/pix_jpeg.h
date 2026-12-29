// SPDX-License-Identifier: GPL-3.0-or-later
/* Baseline 4:2:2 scan writer. Header and Huffman tables come from guest RAM. */
#include <math.h>
struct bits {
    uint8_t *data;
    unsigned limit,used,word,count;
};
static int emit_bits(struct bits *s,unsigned value,unsigned count)
{
    s->word=(s->word<<count)|value;
    s->count+=count;
    while(s->count>=8) {
        s->count-=8;
        uint8_t v=s->word>>s->count;
        if(s->used+2>s->limit) return 0;
        s->data[s->used++]=v;
        if(v==255) s->data[s->used++]=0;
    }
    return 1;
}
static int emit_coeff(struct bits *s,unsigned *table,unsigned run,int v)
{
    unsigned n=0;
    for(unsigned a=abs(v);a;a>>=1) n++;
    if(n>15||run>15) return 0;
    unsigned code=table[run*16+n];
    return code&&emit_bits(s,code>>8,code&255)&&emit_bits(s,v<0?v+(1<<n)-1:v,n);
}
/* Preserve low bits before rounding coefficients at half-integer boundaries. */
static void accumulate(double *sum,double *error,double term)
{
    double next=*sum+term;
    *error+=fabs(*sum)>=fabs(term)?(*sum-next)+term:(term-next)+*sum;
    *sum=next;
}
static unsigned big16(const uint8_t *p) { return 256*p[0]+p[1]; }
PIX_EXPORT unsigned pix_encode(const uint8_t *p,unsigned n,const uint8_t *header,
                               unsigned length,uint8_t *out,unsigned capacity)
{
    if(length<4||big16(header)!=0xffd8||capacity<2) return 0;
    const uint8_t *q[4]={0},*frame=NULL,*scan=NULL;
    unsigned codes[32][256]={0};
    for(unsigned pos=2;pos<=length-4;) {
        unsigned tag=big16(header+pos),size=big16(header+pos+2);
        if(size<2||size>length-pos-2) return 0;
        const uint8_t *a=header+pos+4;
        pos+=size+2; size-=2;
        if(tag==0xffdb) {
            while(size) {
                if(size<65||*a>3||memchr(a+1,0,64)) return 0;
                q[*a]=a+1; a+=65; size-=65;
            }
        } else if(tag==0xffc4) {
            while(size) {
                if(size<17||*a>=32) return 0;
                unsigned *table=codes[*a],code=0;
                memset(table,0,256*sizeof(unsigned));
                const uint8_t *sizes=a; a+=17; size-=17;
                for(unsigned i=1;i<=16;i++) {
                    if(sizes[i]>size||code+sizes[i]>(1u<<i)) return 0;
                    for(unsigned k=0;k<sizes[i];k++) table[*a++]=(code++<<8)|i;
                    size-=sizes[i]; code<<=1;
                }
            }
        } else if(tag==0xffc0&&size==15&&*a==8) frame=a;
        else if(tag==0xffdd&&(size!=2||big16(a))) return 0;
        else if(tag==0xffda&&size==10) { scan=a; break; }
    }
    if(!frame||!scan||frame[5]!=3||scan[0]!=3||scan[7]||scan[8]!=63||scan[9]) return 0;
    unsigned w=big16(frame+3),h=big16(frame+1);
    if(!w||w>640||(w&1)||!h||h>480||n!=2*w*h) return 0;
    for(unsigned i=0;i<3;i++) {
        unsigned index=frame[8+3*i];
        if(index>3||!q[index]||frame[6+3*i]!=scan[1+2*i]||frame[7+3*i]!=(i?17:33)) return 0;
    }
    double basis[8][8];
    unsigned zz[64],z=0;
    for(int d=0;d<15;d++) for(int k=0;k<8;k++) {
        int y=d%2?k:7-k,x=d-y;
        if(x>=0&&x<8) zz[z++]=8*y+x;
    }
    for(int i=0;i<8;i++) for(int j=0;j<8;j++)
        basis[i][j]=cos((2*j+1)*i*3.141592653589793/16)*(i?0.5:sqrt(0.125));
    struct bits s={out,capacity,0,0,0};
    int prev[3]={0};
    for(unsigned y=0;y<h;y+=8) for(unsigned x=0;x<w;x+=16) for(unsigned k=0;k<4;k++) {
        unsigned channel=k?k-1:0,sel=scan[2+2*channel],*ac=codes[16+(sel&15)],run=0;
        const uint8_t *qt=q[frame[8+3*channel]];
        double rows[8][8];
        for(unsigned j=0;j<8;j++) {
            const uint8_t *row=p+2*w*(y+j<h?y+j:h-1);
            int samples[8];
            for(unsigned i=0;i<8;i++) {
                unsigned col=x+(channel?2*i:k*8+i);
                if(col>=w) col=w-(channel?2:1);
                int raw=row[2*col+(channel?2*channel-1:0)];
                int v=channel?(int)nearbyint((raw-128)*255.0/224):(int)nearbyint((raw-16)*255.0/219)-128;
                samples[i]=v<-128?-128:v>127?127:v;
            }
            for(int u=0;u<8;u++) {
                double sum=0,error=0;
                for(int i=0;i<8;i++) accumulate(&sum,&error,samples[i]*basis[u][i]);
                rows[j][u]=sum+error;
            }
        }
        for(unsigned i=0;i<64;i++) {
            double sum=0,error=0;
            for(int j=0;j<8;j++) accumulate(&sum,&error,rows[j][zz[i]%8]*basis[zz[i]/8][j]);
            int value=(int)nearbyint((sum+error)/qt[i]);
            if(!i) {
                if(!emit_coeff(&s,codes[sel>>4],0,value-prev[channel])) return 0;
                prev[channel]=value;
            } else if(!value) run++;
            else {
                while(run>=16) { if(!emit_coeff(&s,ac,15,0)) return 0; run-=16; }
                if(!emit_coeff(&s,ac,run,value)) return 0;
                run=0;
            }
        }
        if(run&&!emit_coeff(&s,ac,0,0)) return 0;
    }
    unsigned pad=(8-s.count)%8;
    if(!emit_bits(&s,(1u<<pad)-1,pad)||s.used>capacity-2) return 0;
    out[s.used++]=255; out[s.used++]=217;
    return s.used;
}
