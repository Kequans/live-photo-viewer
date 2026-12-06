/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef SHIKUANG_UI_H
#define SHIKUANG_UI_H
#include <windows.h>

enum { ID_OPEN = 101, ID_LIVE, ID_FULLSCREEN, ID_SIDEBAR, ID_LIST, ID_KEYS,
       ID_PREV, ID_NEXT, ID_TIMELINE, ID_COUNTER, ID_STATUS, ID_TIME, ID_SPEED,
       ID_REPLAY, ID_FRAME_PREV, ID_FRAME_NEXT, ID_DEFAULT_APP, ID_ABOUT, ID_EXIT,
       ID_REFRESH, ID_RATE_FIRST=200 };
enum { WM_SEEK_BEGIN=WM_APP+10, WM_SEEK_TO, WM_SEEK_END, WM_SELECT_ROW, WM_REQUEST_THUMB };

/* The WinForms dock and MFPlay share the same STA and window message loop. */
typedef struct {
    HWND (WINAPI *create)(HWND owner);
    HWND (WINAPI *control)(int id);
    void (WINAPI *caption)(HWND control,const WCHAR *text);
    void (WINAPI *enable)(HWND control,BOOL enabled);
    int (WINAPI *measure)(int width,BOOL fullscreen,BOOL seek,BOOL sidebar);
    void (WINAPI *progress)(int maximum,int value);
    void (WINAPI *folder)(const void *entries,int count,int selected);
    void (WINAPI *select)(int index);
    void (WINAPI *thumbnail)(int index,HBITMAP bitmap,BOOL live);
    int (WINAPI *shortcuts)(const BYTE *keys);
    void (WINAPI *desktop_action)(int command,const WCHAR *patterns);
} ViewerUI;
extern const ViewerUI *ui;
#endif
