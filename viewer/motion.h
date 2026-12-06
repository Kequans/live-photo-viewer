#ifndef SHIKUANG_MOTION_H
#define SHIKUANG_MOTION_H

#include <stddef.h>
#include <stdint.h>

typedef enum { PHOTO_INVALID, PHOTO_STILL, PHOTO_LIVE, PHOTO_DAMAGED } PhotoKind;
typedef struct {
    size_t cover_size;
    size_t movie_offset;
    size_t movie_size;
} PhotoParts;

PhotoKind inspect_photo(const unsigned char *data, size_t size, PhotoParts *parts);

#endif
