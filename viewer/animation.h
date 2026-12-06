/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef SHIKUANG_ANIMATION_H
#define SHIKUANG_ANIMATION_H
#include "frames.h"

typedef struct Animation Animation;
/* The encoded input must outlive the animation. Colors are premultiplied BGRA. */
typedef int (*DecodePatch)(const unsigned char *,size_t,unsigned,unsigned,unsigned char *);
Animation *animation_open(const unsigned char *data,size_t size,FrameTimes *times,
                          int64_t *duration,unsigned *width,unsigned *height,int *repeats);
const unsigned char *animation_render(Animation *animation,int index,DecodePatch decode);
void animation_close(Animation *animation);
#endif
