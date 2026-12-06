#ifndef SHIKUANG_BROWSER_H
#define SHIKUANG_BROWSER_H
#include <windows.h>
#include "motion.h"

enum MediaType { MEDIA_UNKNOWN, MEDIA_JPEG, MEDIA_IMAGE, MEDIA_VIDEO };
enum { WM_FOLDER_READY = WM_APP + 1, WM_THUMB_READY };
typedef struct { WCHAR *path; enum MediaType type; } Entry;
typedef void (*DisplayMedia)(const WCHAR *, enum MediaType);
enum MediaType media_type(const WCHAR *path);
PhotoKind read_jpeg(const WCHAR *path, void (*consume)(const BYTE *, PhotoKind, const PhotoParts *));
void browser_init(HWND owner, HWND list, HWND progress, HWND previous, HWND next, DisplayMedia display);
void browser_open(const WCHAR *path);
void browser_refresh(void);
void browser_step(int delta);
void browser_select(int index);
void browser_request_thumbnail(int index);
void browser_event(UINT msg, LPARAM arg);
void browser_close(void);
#endif
