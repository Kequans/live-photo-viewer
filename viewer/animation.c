/* SPDX-License-Identifier: GPL-3.0-only */
#include "animation.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    const unsigned char *first,*end;
    unsigned x,y,w,h,dispose,over;
    int64_t delay;
} Patch;

struct Animation {
    unsigned w,h;
    int png,count,capacity,current,repeats;
    uint32_t background;
    const unsigned char *header,*palette,*alpha;
    size_t palette_bytes,alpha_bytes;
    Patch *patches;
    uint32_t *pixels,*previous;
};

static uint32_t be(const unsigned char *p)
{ return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3]; }
static uint32_t le24(const unsigned char *p)
{ return p[0] | (unsigned)p[1]<<8 | (unsigned)p[2]<<16; }
static uint32_t le(const unsigned char *p) { return le24(p) | (uint32_t)p[3]<<24; }
static void put_be(unsigned char *p,uint32_t n)
{ p[0]=(unsigned char)(n>>24); p[1]=(unsigned char)(n>>16); p[2]=(unsigned char)(n>>8); p[3]=(unsigned char)n; }
static void put_le(unsigned char *p,uint32_t n)
{ p[0]=(unsigned char)n; p[1]=(unsigned char)(n>>8); p[2]=(unsigned char)(n>>16); p[3]=(unsigned char)(n>>24); }

static int dimensions(unsigned w,unsigned h) { return w && h && (uint64_t)w*h<=32000000; }
static int append(Animation *a,Patch f)
{
    if (!dimensions(f.w,f.h) || f.w>a->w || f.h>a->h || f.x>a->w-f.w || f.y>a->h-f.h ||
        f.dispose>2 || f.over>1 || a->count>=100000) return 0;
    if (a->count==a->capacity) {
        int cap=a->capacity?a->capacity*2:16;
        Patch *list=realloc(a->patches,(size_t)cap*sizeof(*list));
        if (!list) return 0;
        a->patches=list;
        a->capacity=cap;
    }
    a->patches[a->count++]=f;
    return 1;
}

static int parse_png(Animation *a,const unsigned char *data,size_t size)
{
    if (size<33 || memcmp(data,"\x89PNG\r\n\x1a\n",8) || be(data+8)!=13 || memcmp(data+12,"IHDR",4)) return 0;
    a->png=1; a->header=data+16; a->w=be(a->header); a->h=be(a->header+4);
    if (!dimensions(a->w,a->h)) return 0;
    uint32_t expected=0,sequence=0;
    int saw_idat=0,first_uses_idat=0;
    for (size_t pos=33;size-pos>=12;) {
        const unsigned char *chunk=data+pos,*tag=chunk+4,*p=chunk+8;
        size_t n=be(chunk);
        if (n>size-pos-12) return 0;
        pos+=12+n;
        if (!memcmp(tag,"acTL",4)) {
            if (expected || saw_idat || n!=8 || !(expected=be(p)) || expected>100000) return 0;
            uint32_t plays=be(p+4);
            a->repeats=plays?(int)(plays>INT32_MAX?INT32_MAX:plays)-1:-1;
        } else if (!memcmp(tag,"fcTL",4)) {
            if (!expected || n!=26 || be(p)!=sequence++ || (a->count && !a->patches[a->count-1].first)) return 0;
            Patch f={0};
            f.w=be(p+4); f.h=be(p+8); f.x=be(p+12); f.y=be(p+16);
            unsigned num=(unsigned)p[20]*256+p[21],den=(unsigned)p[22]*256+p[23];
            f.delay=num?(int64_t)num*10000000/(den?den:100):100000;
            f.dispose=p[24]; f.over=p[25];
            if (!a->count) first_uses_idat=!saw_idat;
            if (!append(a,f)) return 0;
        } else if (!memcmp(tag,"IDAT",4) || !memcmp(tag,"fdAT",4)) {
            int idat=tag[0]=='I';
            if (idat) {
                if (!expected) return 0; /* Static PNG. */
                saw_idat=1;
                if (!a->count) continue; /* Default image excluded from animation. */
                if (a->count!=1 || !first_uses_idat) return 0;
            } else if (!saw_idat || !a->count || n<4 || be(p)!=sequence++ || (a->count==1 && first_uses_idat)) return 0;
            Patch *f=&a->patches[a->count-1];
            if (!f->first) f->first=chunk;
            f->end=data+pos;
        } else if (!memcmp(tag,"PLTE",4)) {
            if (saw_idat || n>768) return 0;
            a->palette=chunk; a->palette_bytes=n+12;
        } else if (!memcmp(tag,"tRNS",4)) {
            if (saw_idat || n>256) return 0;
            a->alpha=chunk; a->alpha_bytes=n+12;
        } else if (!memcmp(tag,"IEND",4)) {
            return !n && a->count && expected==(unsigned)a->count && a->patches[a->count-1].first;
        }
    }
    return 0;
}

static int webp_frame_data(const unsigned char *p,size_t n)
{
    int alpha=0,image=0;
    while (n>=8) {
        size_t size=le(p+4),padded=size+(size&1);
        if (padded>n-8) return 0;
        if (!memcmp(p,"ALPH",4)) {
            if (alpha || image) return 0;
            alpha=1;
        } else if (!memcmp(p,"VP8 ",4) || !memcmp(p,"VP8L",4)) {
            if (image || (alpha && p[3]=='L')) return 0;
            image=1;
        } else if (!image) return 0;
        p+=8+padded; n-=8+padded;
    }
    return image && !n;
}

static int parse_webp(Animation *a,const unsigned char *data,size_t size)
{
    if (size<30 || memcmp(data,"RIFF",4) || memcmp(data+8,"WEBP",4) ||
        le(data+4)<22 || le(data+4)>size-8 || memcmp(data+12,"VP8X",4) || le(data+16)!=10 || !(data[20]&2)) return 0;
    size=(size_t)le(data+4)+8;
    a->w=le24(data+24)+1; a->h=le24(data+27)+1;
    if (!dimensions(a->w,a->h)) return 0;
    int control=0;
    for (size_t pos=30;pos<size;) {
        if (size-pos<8) return 0;
        const unsigned char *tag=data+pos,*p=tag+8;
        size_t n=le(tag+4),padded=n+(n&1);
        if (padded>size-pos-8) return 0;
        pos+=8+padded;
        if (!memcmp(tag,"ANIM",4)) {
            if (control || n!=6) return 0;
            control=1;
            unsigned plays=p[4]+p[5]*256;
            a->repeats=plays?(int)plays-1:-1;
            unsigned alpha=p[3];
            a->background=(uint32_t)alpha<<24 | (p[2]*alpha/255)<<16 | (p[1]*alpha/255)<<8 | p[0]*alpha/255;
        } else if (!memcmp(tag,"ANMF",4)) {
            if (!control || n<24 || !webp_frame_data(p+16,n-16)) return 0;
            Patch f={0};
            f.x=le24(p)*2; f.y=le24(p+3)*2; f.w=le24(p+6)+1; f.h=le24(p+9)+1;
            f.dispose=p[15]&1; f.over=!(p[15]&2);
            f.delay=(int64_t)le24(p+12)*10000;
            if (!f.delay) f.delay=100000;
            f.first=p+16; f.end=p+n;
            if (!append(a,f)) return 0;
        }
    }
    return a->count>0;
}

Animation *animation_open(const unsigned char *data,size_t size,FrameTimes *times,int64_t *duration,
                          unsigned *width,unsigned *height,int *repeats)
{
    Animation *a=calloc(1,sizeof(*a));
    if (!a) return NULL;
    if (!data || !(size && data[0]==0x89?parse_png(a,data,size):parse_webp(a,data,size))) goto failed;
    a->pixels=calloc((size_t)a->w*a->h,sizeof(*a->pixels));
    if (!a->pixels) goto failed;
    int64_t *starts=malloc((size_t)a->count*sizeof(*starts));
    if (!starts) goto failed;
    int64_t total=0;
    for (int i=0;i<a->count;++i) { starts[i]=total; total+=a->patches[i].delay; }
    *times=(FrameTimes){starts,a->count}; *duration=total; *width=a->w; *height=a->h; *repeats=a->repeats;
    a->current=-1;
    return a;
failed:
    animation_close(a);
    return NULL;
}

/* Rewrap a frame as an ordinary PNG or WebP so the system decoder can
 * handle the compressed image. Both containers store frame rectangles. */
static unsigned char *png_chunk(unsigned char *out,const char *name,const unsigned char *bytes,size_t n)
{
    put_be(out,(uint32_t)n); memcpy(out+4,name,4);
    if (n) memcpy(out+8,bytes,n);
    static const uint32_t nibble[16]={
        0x00000000,0x1db71064,0x3b6e20c8,0x26d930ac,0x76dc4190,0x6b6b51f4,0x4db26158,0x5005713c,
        0xedb88320,0xf00f9344,0xd6d6a3e8,0xcb61b38c,0x9b64c2b0,0x86d3d2d4,0xa00ae278,0xbdbdf21c
    };
    uint32_t crc=UINT32_MAX;
    for (size_t i=4;i<n+8;++i) {
        crc^=out[i];
        crc=(crc>>4)^nibble[crc&15];
        crc=(crc>>4)^nibble[crc&15];
    }
    put_be(out+8+n,~crc);
    return out+n+12;
}

static int decode_patch(const Animation *a,const Patch *f,DecodePatch decode,unsigned char *pixels)
{
    size_t n=(size_t)(f->end-f->first);
    if (n>UINT32_MAX-2048u) return 0;
    unsigned char *file=malloc(n+128+a->palette_bytes+a->alpha_bytes);
    if (!file) return 0;
    unsigned char *out=file;
    if (a->png) {
        unsigned char header[13];
        memcpy(header,a->header,13); put_be(header,f->w); put_be(header+4,f->h);
        memcpy(out,"\x89PNG\r\n\x1a\n",8); out=png_chunk(out+8,"IHDR",header,13);
        if (a->palette) { memcpy(out,a->palette,a->palette_bytes); out+=a->palette_bytes; }
        if (a->alpha) { memcpy(out,a->alpha,a->alpha_bytes); out+=a->alpha_bytes; }
        for (const unsigned char *p=f->first;p<f->end;) {
            size_t len=be(p);
            if (!memcmp(p+4,"IDAT",4)) { memcpy(out,p,len+12); out+=len+12; }
            else if (!memcmp(p+4,"fdAT",4)) out=png_chunk(out,"IDAT",p+12,len-4);
            p+=len+12;
        }
        out=png_chunk(out,"IEND",NULL,0);
    } else {
        memcpy(file,"RIFF",4); memcpy(file+8,"WEBP",4); out=file+12;
        if (!memcmp(f->first,"ALPH",4)) {
            memcpy(out,"VP8X",4); put_le(out+4,10); put_le(out+8,16);
            put_le(out+12,f->w-1); put_le(out+15,f->h-1); out+=18;
        }
        memcpy(out,f->first,n); out+=n; put_le(file+4,(uint32_t)(out-file-8));
    }
    int ok=decode(file,(size_t)(out-file),f->w,f->h,pixels);
    free(file);
    return ok;
}

static void dispose_patch(Animation *a,const Patch *f)
{
    if (!f->dispose) return;
    for (unsigned y=0;y<f->h;++y) {
        uint32_t *row=a->pixels+(size_t)(f->y+y)*a->w+f->x;
        if (f->dispose==2) memcpy(row,a->previous+(size_t)y*f->w,f->w*4);
        else for (unsigned x=0;x<f->w;++x) row[x]=a->background;
    }
    free(a->previous); a->previous=NULL;
}

static uint32_t over(uint32_t src,uint32_t dst)
{
    unsigned inv=255-(src>>24);
    if (!inv) return src;
    uint32_t result=0;
    for (int shift=0;shift<=24;shift+=8) {
        unsigned c=((src>>shift)&255)+(((dst>>shift)&255)*inv+127)/255;
        result|=(c>255?255:c)<<shift;
    }
    return result;
}

const unsigned char *animation_render(Animation *a,int index,DecodePatch decode)
{
    if (!a || !decode || index<0 || index>=a->count) return NULL;
    if (index<a->current) a->current=-1;
    /* A full replacement frame can be decoded directly on a long seek.
     * Restore-previous frames still need their predecessor's canvas. */
    int start=a->current+1;
    for (int i=index;i>start;--i) {
        const Patch *f=&a->patches[i];
        if (!f->over && f->dispose!=2 && f->w==a->w && f->h==a->h) {
            start=i;
            free(a->previous); a->previous=NULL;
            a->current=-1;
            break;
        }
    }
    if (a->current<0) {
        free(a->previous); a->previous=NULL;
        for (size_t i=0;i<(size_t)a->w*a->h;++i) a->pixels[i]=a->background;
    }
    for (int i=start;i<=index;++i) {
        const Patch *f=&a->patches[i];
        size_t bytes=(size_t)f->w*f->h*4;
        uint32_t *pixels=malloc(bytes);
        if (!pixels) return NULL;
        if (!decode_patch(a,f,decode,(unsigned char *)pixels)) { free(pixels); return NULL; }
        if (a->current>=0) dispose_patch(a,&a->patches[a->current]);
        if (f->dispose==2 && !(a->previous=malloc(bytes))) {
            free(pixels); a->current=-1; return NULL;
        }
        for (unsigned y=0;y<f->h;++y) {
            uint32_t *row=a->pixels+(size_t)(y+f->y)*a->w+f->x,*src=pixels+(size_t)y*f->w;
            if (f->dispose==2) memcpy(a->previous+(size_t)y*f->w,row,f->w*4);
            if (!f->over) memcpy(row,src,f->w*4);
            else for (unsigned x=0;x<f->w;++x) row[x]=over(src[x],row[x]);
        }
        free(pixels); a->current=i;
    }
    return (const unsigned char *)a->pixels;
}

void animation_close(Animation *a)
{
    if (a) { free(a->previous); free(a->pixels); free(a->patches); free(a); }
}
