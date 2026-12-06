/* SPDX-License-Identifier: GPL-3.0-only */
#define COBJMACROS
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include "browser.h"
#include "ui.h"
#include <shlobj.h>
#include <shlwapi.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

typedef struct {
    HWND owner;
    LONG generation;
    WCHAR *opened;
    Entry *items;
    int count, capacity;
    BOOL complete;
} FolderIndex;

typedef struct {
    HWND owner;
    LONG generation;
    int index;
    WCHAR *path;
    enum MediaType type;
    BOOL live;
    HBITMAP image;
} ThumbJob;

static HWND host, listbox, counter, previous_button, next_button;
static DisplayMedia display_media;
static volatile LONG generation;
static FolderIndex *folder;
static WCHAR *displayed_path;
static int selected = -1;
static BOOL thumb_busy;

static void *allocate(size_t bytes) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, bytes); }
static void discard(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

static WCHAR *joined(const WCHAR *prefix, size_t n, const WCHAR *name)
{
    size_t tail = (size_t)lstrlenW(name) + 1;
    WCHAR *path = allocate((n + tail) * sizeof(*path));
    if (path) {
        memcpy(path, prefix, n * sizeof(*path));
        memcpy(path+n, name, tail * sizeof(*path));
    }
    return path;
}

enum MediaType media_type(const WCHAR *path)
{
    static const WCHAR *const photos[] = {L".png",L".apng",L".bmp",L".gif",L".tif",L".tiff",L".webp",L".heic",L".heif",L".avif"};
    static const WCHAR *const videos[] = {L".mp4",L".mov",L".m4v",L".wmv",L".avi",L".mkv",L".webm"};
    const WCHAR *ext = PathFindExtensionW(path);
    if (!lstrcmpiW(ext,L".jpg") || !lstrcmpiW(ext,L".jpeg") || !lstrcmpiW(ext,L".jfif")) return MEDIA_JPEG;
    for (size_t i=0;i<sizeof(photos)/sizeof(*photos);++i) if (!lstrcmpiW(ext,photos[i])) return MEDIA_IMAGE;
    for (size_t i=0;i<sizeof(videos)/sizeof(*videos);++i) if (!lstrcmpiW(ext,videos[i])) return MEDIA_VIDEO;
    return MEDIA_UNKNOWN;
}

PhotoKind read_jpeg(const WCHAR *path, void (*consume)(const BYTE *, PhotoKind, const PhotoParts *))
{
    HANDLE file = CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file == INVALID_HANDLE_VALUE) return PHOTO_INVALID;
    LARGE_INTEGER size;
    PhotoKind kind = PHOTO_INVALID;
    if (GetFileSizeEx(file,&size) && size.QuadPart > 0 && size.QuadPart <= 0xffffffffLL) {
        HANDLE map = CreateFileMappingW(file,NULL,PAGE_READONLY,0,0,NULL);
        if (map) {
            const BYTE *data = MapViewOfFile(map,FILE_MAP_READ,0,0,0);
            if (data) {
                PhotoParts parts;
                kind = inspect_photo(data,(size_t)size.QuadPart,&parts);
                if (consume && kind != PHOTO_INVALID) consume(data,kind,&parts);
                UnmapViewOfFile(data);
            }
            CloseHandle(map);
        }
    }
    CloseHandle(file);
    return kind;
}

static void free_folder(FolderIndex *f)
{
    if (!f) return;
    for (int i=0;i<f->count;++i) discard(f->items[i].path);
    discard(f->items);
    discard(f->opened);
    discard(f);
}

static BOOL append(FolderIndex *f, size_t prefix, const WCHAR *name, enum MediaType type)
{
    if (f->count == f->capacity) {
        if (f->capacity > INT_MAX/2) return FALSE;
        int cap = f->capacity ? f->capacity*2 : 64;
        size_t bytes = (size_t)cap*sizeof(Entry);
        Entry *items = f->items ? HeapReAlloc(GetProcessHeap(),0,f->items,bytes) : allocate(bytes);
        if (!items) return FALSE;
        f->items = items;
        f->capacity = cap;
    }
    WCHAR *path = joined(f->opened,prefix,name);
    if (!path) return FALSE;
    f->items[f->count++] = (Entry){path,type};
    return TRUE;
}

static int compare_entries(const void *a, const void *b)
{
    const WCHAR *x=PathFindFileNameW(((const Entry *)a)->path), *y=PathFindFileNameW(((const Entry *)b)->path);
    int order = StrCmpLogicalW(x,y);
    return order ? order : lstrcmpW(x,y);
}

static BOOL current(LONG value) { return value == InterlockedCompareExchange(&generation,0,0); }

static DWORD WINAPI scan_folder(void *arg)
{
    FolderIndex *f = arg;
    size_t prefix = (size_t)(PathFindFileNameW(f->opened)-f->opened);
    WCHAR *pattern = joined(f->opened,prefix,L"*");
    WIN32_FIND_DATAW item;
    HANDLE search = pattern ? FindFirstFileW(pattern,&item) : INVALID_HANDLE_VALUE;
    if (pattern && search==INVALID_HANDLE_VALUE && GetLastError()==ERROR_FILE_NOT_FOUND) f->complete=TRUE;
    discard(pattern);
    if (search != INVALID_HANDLE_VALUE) {
        for (;;) {
            if (!current(f->generation)) break;
            if (!(item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                enum MediaType type = media_type(item.cFileName);
                if (type != MEDIA_UNKNOWN && !append(f,prefix,item.cFileName,type)) break;
            }
            if (!FindNextFileW(search,&item)) {
                f->complete = GetLastError() == ERROR_NO_MORE_FILES;
                break;
            }
        }
        FindClose(search);
    }
    if (current(f->generation)) {
        if (f->count > 1) qsort(f->items,(size_t)f->count,sizeof(Entry),compare_entries);
        if (PostMessageW(f->owner,WM_FOLDER_READY,0,(LPARAM)f)) return 0;
    }
    free_folder(f);
    return 0;
}

static void clear_list(void)
{
    ui->enable(previous_button,FALSE);
    ui->enable(next_button,FALSE);
    ui->folder(NULL,0,-1);
    selected = -1;
    free_folder(folder);
    folder = NULL;
}

static void progress(void)
{
    WCHAR text[100];
    ui->enable(previous_button,selected>0);
    ui->enable(next_button,folder && selected+1<folder->count);
    if (selected >= 0) {
        wsprintfW(text,folder->complete ? L"%d / %d" : L"%d / %d · 索引不完整",selected+1,folder->count);
        ui->caption(counter,text);
    } else ui->caption(counter,folder && !folder->complete ? L"索引不完整" :
                       folder && !folder->count ? L"目录中没有照片或视频" : L"当前文件未收录");
}

static void show_folder(FolderIndex *f)
{
    if (!current(f->generation)) { free_folder(f); return; }
    if (!f->complete && folder) {
        free_folder(f);
        ui->caption(counter,L"刷新失败，已保留原索引");
        return;
    }
    free_folder(folder);
    folder = f;
    selected = -1;
    for (int i=0;i<f->count;++i) {
        if (!lstrcmpW(f->items[i].path,displayed_path)) { selected=i; break; }
    }
    if (selected<0) {
        for (int i=0;i<f->count;++i) if (!lstrcmpiW(f->items[i].path,displayed_path)) { selected=i; break; }
    }
    ui->folder(f->items,f->count,selected);
    progress();
}

void browser_init(HWND owner, HWND list, HWND progress_label, HWND previous, HWND next, DisplayMedia display)
{
    host=owner; listbox=list; counter=progress_label; display_media=display;
    previous_button=previous; next_button=next;
    ui->enable(previous_button,FALSE);
    ui->enable(next_button,FALSE);
}

void browser_open(const WCHAR *path)
{
    enum MediaType type = media_type(path);
    if (type == MEDIA_UNKNOWN) {
        MessageBoxW(host,L"请选择支持的照片或视频文件。",L"打开媒体",MB_OK|MB_ICONINFORMATION);
        return;
    }
    DWORD needed=GetFullPathNameW(path,0,NULL,NULL);
    WCHAR *full=needed ? allocate((size_t)needed*sizeof(WCHAR)) : NULL;
    DWORD n=full ? GetFullPathNameW(path,needed,full,NULL) : 0;
    if (!n || n>=needed) { discard(full); ui->caption(counter,L"无法读取路径"); return; }
    clear_list();
    discard(displayed_path);
    displayed_path=full;
    browser_refresh();
    display_media(full,type);
}

void browser_refresh(void)
{
    if (!displayed_path) return;
    LONG version=InterlockedIncrement(&generation);
    FolderIndex *f=allocate(sizeof(*f));
    if (f) {
        f->opened=joined(L"",0,displayed_path);
        f->owner=host; f->generation=version;
        if (f->opened && QueueUserWorkItem(scan_folder,f,WT_EXECUTEDEFAULT)) {
            ui->caption(counter,folder ? L"正在刷新索引…" : L"正在索引…");
            return;
        }
        free_folder(f);
    }
    ui->caption(counter,folder ? L"刷新失败，已保留原索引" : L"无法建立目录索引");
}

void browser_select(int index)
{
    if (!folder || index<0 || index>=folder->count || index==selected) return;
    WCHAR *path=joined(L"",0,folder->items[index].path);
    if (!path) { ui->caption(counter,L"无法读取路径"); return; }
    discard(displayed_path);
    displayed_path=path;
    selected=index;
    ui->select(index);
    progress();
    display_media(displayed_path,folder->items[index].type);
}

void browser_step(int delta) { browser_select(selected+delta); }

static void free_job(ThumbJob *j)
{
    if (j->image) DeleteObject(j->image);
    discard(j->path);
    discard(j);
}

static DWORD WINAPI load_thumb(void *arg)
{
    ThumbJob *j=arg;
    if (j->type==MEDIA_JPEG) j->live = read_jpeg(j->path,NULL)==PHOTO_LIVE;
    HRESULT hr=CoInitializeEx(NULL,COINIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        IShellItemImageFactory *factory=NULL;
        if (SUCCEEDED(SHCreateItemFromParsingName(j->path,NULL,&IID_IShellItemImageFactory,(void **)&factory))) {
            SIZE size={144,96};
            IShellItemImageFactory_GetImage(factory,size,SIIGBF_THUMBNAILONLY,&j->image);
            IShellItemImageFactory_Release(factory);
        }
        CoUninitialize();
    }
    if (!PostMessageW(j->owner,WM_THUMB_READY,0,(LPARAM)j)) free_job(j);
    return 0;
}

void browser_request_thumbnail(int index)
{
    if (thumb_busy || !folder || index<0 || index>=folder->count || !IsWindowVisible(listbox)) return;
    ThumbJob *job=allocate(sizeof(*job));
    if (!job) return;
    job->owner=host;
    job->generation=folder->generation;
    job->index=index;
    job->type=folder->items[index].type;
    job->path=joined(L"",0,folder->items[index].path);
    if (job->path && QueueUserWorkItem(load_thumb,job,WT_EXECUTEDEFAULT)) thumb_busy=TRUE;
    else free_job(job);
}

void browser_event(UINT msg, LPARAM arg)
{
    if (msg==WM_FOLDER_READY) { show_folder((FolderIndex *)arg); return; }
    if (msg==WM_THUMB_READY) {
        ThumbJob *job=(ThumbJob *)arg;
        thumb_busy=FALSE;
        if (folder && folder->generation==job->generation) ui->thumbnail(job->index,job->image,job->live);
        free_job(job);
        InvalidateRect(listbox,NULL,FALSE);
    }
}

void browser_close(void)
{
    InterlockedIncrement(&generation);
    clear_list();
    discard(displayed_path);
    displayed_path=NULL;
}
