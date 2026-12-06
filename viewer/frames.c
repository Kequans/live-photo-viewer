/* SPDX-License-Identifier: GPL-3.0-only */
#include "frames.h"
#include <stdlib.h>
#include <string.h>

typedef struct { const unsigned char *p; size_t n; } Bytes;
static uint32_t be32(const unsigned char *p)
{
    return ((uint32_t)p[0]<<24) | ((uint32_t)p[1]<<16) | ((uint32_t)p[2]<<8) | p[3];
}

static Bytes next_box(Bytes *parent, const char *type)
{
    while (parent->n>=8) {
        const unsigned char *p=parent->p;
        uint64_t n=be32(p);
        size_t header=8;
        if (n==1) {
            if (parent->n<16) break;
            n=((uint64_t)be32(p+8)<<32)|be32(p+12);
            header=16;
        } else if (!n) n=parent->n;
        if (n<header || n>parent->n) break;
        parent->p+=(size_t)n;
        parent->n-=(size_t)n;
        if (!memcmp(p+4,type,4)) return (Bytes){p+header,(size_t)n-header};
    }
    parent->n=0;
    return (Bytes){0};
}

static Bytes child(Bytes parent, const char *type) { return next_box(&parent,type); }
static uint32_t timescale(Bytes header)
{
    if (!header.n || header.p[0]>1) return 0;
    size_t off=header.p[0]?20:12;
    return header.n>=off+4 ? be32(header.p+off) : 0;
}

/* Limit optional metadata work for extremely long or malformed movies. */
enum { MAX_FRAMES=1000000 };
static int sample_count(Bytes table)
{
    if (table.n<8) return 0;
    uint32_t runs=be32(table.p+4);
    if (runs>(table.n-8)/8) return 0;
    int count=0;
    for (uint32_t i=0;i<runs;++i) {
        uint32_t n=be32(table.p+8+8*i);
        if (!n || n>(uint32_t)(MAX_FRAMES-count)) return 0;
        count+=(int)n;
    }
    return count;
}

static int compare_time(const void *a,const void *b)
{
    int64_t x=*(const int64_t *)a,y=*(const int64_t *)b;
    return (x>y)-(x<y);
}

static int64_t ticks(int64_t value,uint32_t scale)
{
    /* Rounding up ensures a seek does not land just before the chosen frame. */
    int64_t sec=value/scale;
    if (sec>=INT64_MAX/10000000) return INT64_MAX;
    return sec*10000000+(value%scale*10000000+scale-1)/scale;
}

static FrameTimes video_frames(Bytes track,Bytes mdia,uint32_t movie_scale)
{
    FrameTimes none={0};
    uint32_t scale=timescale(child(mdia,"mdhd"));
    Bytes edit=child(child(track,"edts"),"elst");
    int64_t end=INT64_MAX, origin=0;
    if (edit.p) {
        /* A single unit-rate edit is common in phone videos. Complex edits
         * use the player's own time-based seek bar. */
        if (edit.n<20 || edit.p[0]!=0 || be32(edit.p+4)!=1 || be32(edit.p+16)!=65536 ||
            !movie_scale || (int32_t)be32(edit.p+12)<0) return none;
        end=ticks(be32(edit.p+8),movie_scale);
        origin=be32(edit.p+12);
    }
    Bytes stbl=child(child(mdia,"minf"),"stbl");
    Bytes stts=child(stbl,"stts"),ctts=child(stbl,"ctts");
    int count=sample_count(stts);
    if (!scale || !count || stts.p[0]!=0 ||
        (ctts.p && (sample_count(ctts)!=count || ctts.p[0]>1))) return none;
    int64_t *starts=malloc((size_t)count*sizeof(*starts));
    if (!starts) return none;
    int out=0;
    int64_t dts=0;
    uint32_t left=0,run=0;
    int64_t offset=0;
    for (uint32_t i=0;i<be32(stts.p+4);++i) {
        uint32_t samples=be32(stts.p+8+8*i),delta=be32(stts.p+12+8*i);
        for (uint32_t j=0;j<samples;++j) {
            if (ctts.p) {
                if (!left) {
                    left=be32(ctts.p+8+8*run);
                    uint32_t raw=be32(ctts.p+12+8*run++);
                    offset=ctts.p[0]?(int64_t)(int32_t)raw:(int64_t)raw;
                }
                --left;
            }
            int64_t pts=dts+offset-origin;
            if (pts>=0) {
                int64_t t=ticks(pts,scale);
                if (t<end) starts[out++]=t;
            }
            dts+=delta;
        }
    }
    if (!out) { free(starts); return none; }
    if (ctts.p) qsort(starts,(size_t)out,sizeof(*starts),compare_time);
    return (FrameTimes){starts,out};
}

FrameTimes mp4_frame_times(const unsigned char *data,size_t size)
{
    FrameTimes result={0};
    if (!data) return result;
    Bytes moov=child((Bytes){data,size},"moov");
    if (child(moov,"mvex").p) return result;
    uint32_t scale=timescale(child(moov,"mvhd"));
    Bytes track;
    while ((track=next_box(&moov,"trak")).p) {
        Bytes mdia=child(track,"mdia"), kind=child(mdia,"hdlr");
        if (kind.n>=12 && !memcmp(kind.p+8,"vide",4)) {
            if (result.count) { free_frame_times(&result); break; }
            result=video_frames(track,mdia,scale);
            if (!result.count) break;
        }
    }
    return result;
}

int frame_at_time(const FrameTimes *frames,int64_t position)
{
    int lo=0,hi=frames->count;
    while (lo<hi) {
        int mid=lo+(hi-lo)/2;
        if (frames->starts[mid]<=position) lo=mid+1;
        else hi=mid;
    }
    return lo ? lo-1 : 0;
}

FrameTimes gif_frame_times(unsigned count,const uint32_t *delays,size_t delay_count,int64_t *duration)
{
    *duration=0;
    if (count<2 || count>1000000) return (FrameTimes){0};
    int64_t *starts=malloc((size_t)count*sizeof(*starts));
    if (!starts) return (FrameTimes){0};
    for (unsigned i=0;i<count;++i) {
        starts[i]=*duration;
        uint32_t delay=delays && i<delay_count ? delays[i] : 0;
        /* GIF delays are unsigned 16-bit centiseconds. */
        *duration+=(delay && delay<=65535 ? delay : 10)*INT64_C(100000);
    }
    return (FrameTimes){starts,(int)count};
}

int64_t animation_advance(int64_t position,int64_t elapsed,int64_t duration,int *repeats_left)
{
    if (duration<=0 || position>=duration) return duration;
    if (elapsed<duration-position) return position+elapsed;
    elapsed-=duration-position;
    int64_t extra=elapsed/duration;
    if (*repeats_left>=0) {
        if (extra>=*repeats_left) { *repeats_left=0; return duration; }
        *repeats_left-=(int)extra+1;
    }
    return elapsed%duration;
}

void free_frame_times(FrameTimes *frames)
{
    free(frames->starts);
    *frames=(FrameTimes){0};
}
