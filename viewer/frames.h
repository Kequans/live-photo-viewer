#ifndef SHIKUANG_FRAMES_H
#define SHIKUANG_FRAMES_H
#include <stdint.h>
#include <stddef.h>

/* Frame start times in presentation order, in Media Foundation's 100 ns units. */
typedef struct { int64_t *starts; int count; } FrameTimes;
FrameTimes mp4_frame_times(const unsigned char *data, size_t size);
FrameTimes gif_frame_times(unsigned count,const uint32_t *delays,size_t delay_count,int64_t *duration);
int64_t animation_advance(int64_t position,int64_t elapsed,int64_t duration,int *repeats_left);
int frame_at_time(const FrameTimes *frames, int64_t position);
void free_frame_times(FrameTimes *frames);
#endif
