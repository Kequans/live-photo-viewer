/* SPDX-License-Identifier: GPL-3.0-only
 * Honor/Huawei footer handling adapted from Live Photo Box's
 * huawei_conformance.cpp and inspector_huawei.cpp for read-only preview.
 */
#include "motion.h"
#include <string.h>

static uint32_t read_be32(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

/* Follow marker lengths, including embedded thumbnails, progressive scans
 * and entropy-coded byte stuffing. Only the primary EOI ends the poster. */
static size_t jpeg_end(const unsigned char *p, size_t size)
{
    size_t i = 2;
    int scan = 0;
    if (size < 4 || p[0] != 0xff || p[1] != 0xd8) return 0;
    while (i < size) {
        if (scan) {
            const unsigned char *marker = memchr(p + i, 0xff, size - i);
            if (!marker) return 0;
            i = (size_t)(marker - p);
        }
        if (p[i] != 0xff) return 0;
        while (i < size && p[i] == 0xff) ++i;
        if (i == size) return 0;
        unsigned code = p[i++];
        if (code == 0xd9) return i;
        if (scan && (code == 0 || (code >= 0xd0 && code <= 0xd7))) continue;
        if (code == 1) continue;
        if (code == 0 || code == 0xd8 || size - i < 2) return 0;
        size_t length = ((size_t)p[i] << 8) | p[i+1];
        if (length < 2 || length > size - i) return 0;
        i += length;
        scan = code == 0xda;
    }
    return 0;
}

static int footer_length(const unsigned char *field, size_t *length)
{
    size_t n = 0, i = 5;
    while (i < 20 && field[i] >= '0' && field[i] <= '9') {
        unsigned digit = field[i++] - '0';
        if (n > (SIZE_MAX - digit) / 10) return 0;
        n = n * 10 + digit;
    }
    if (n <= 20) return 0;
    while (i < 20) {
        if (field[i] != ' ' && field[i] != 0) return 0;
        ++i;
    }
    *length = n - 20;
    return 1;
}

static size_t movie_extent(const unsigned char *p, size_t limit, int honor)
{
    if (limit < 16 || memcmp(p + 4, "ftyp", 4)) return 0;
    size_t pos = 0;
    int moov = 0, mdat = 0;
    while (pos < limit) {
        const unsigned char *box = p + pos;
        size_t left = limit - pos;
        /* Magic9 writes a private camera record outside the last MP4 box. */
        if (honor && moov && mdat && left >= 5 && !memcmp(box, "model", 5)) break;
        if (left < 8) return 0;
        uint64_t length = read_be32(box);
        unsigned header = 8;
        if (length == 1) {
            if (left < 16) return 0;
            length = ((uint64_t)read_be32(box+8) << 32) | read_be32(box+12);
            header = 16;
        } else if (!length) length = left;
        if (length < header || length > left) return 0;
        if (length > header && !memcmp(box+4, "moov", 4)) moov = 1;
        if (length > header && !memcmp(box+4, "mdat", 4)) mdat = 1;
        pos += (size_t)length;
    }
    return moov && mdat ? pos : 0;
}

PhotoKind inspect_photo(const unsigned char *data, size_t size, PhotoParts *parts)
{
    if (!parts) return PHOTO_INVALID;
    *parts = (PhotoParts){0};
    if (!data || !(parts->cover_size = jpeg_end(data, size))) return PHOTO_INVALID;
    size_t offset = parts->cover_size;
    size_t length = size - offset;
    int honor = size >= 60 && !memcmp(data + size - 20, "LIVE_", 5);
    if (honor) {
        if (!footer_length(data + size - 20, &length) ||
            length > size - 60 || size - 60 - length < offset) return PHOTO_DAMAGED;
        offset = size - 60 - length;
    } else if (length < 8 || memcmp(data + offset + 4, "ftyp", 4)) {
        return PHOTO_STILL;
    }
    size_t extent = movie_extent(data + offset, length, honor);
    if (!extent) return PHOTO_DAMAGED;
    parts->movie_offset = offset;
    parts->movie_size = extent;
    return PHOTO_LIVE;
}
