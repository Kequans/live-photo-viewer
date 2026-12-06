/* SPDX-License-Identifier: GPL-3.0-only */
#define COBJMACROS
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <mfplay.h>
#include <mfidl.h>
#include <wincodec.h>
#include <string.h>
#include "browser.h"
#include "frames.h"
#include "animation.h"
#include "ui.h"

/* GDI+ exposes this flat C ABI as well as its C++ wrappers. */
typedef void Picture;
typedef void Graphics;
typedef struct { UINT32 version; void *callback; BOOL no_thread, no_codecs; } GdiStartup;
typedef struct { UINT id, length; unsigned short type; void *value; } ImageProperty;
extern int WINAPI GdiplusStartup(ULONG_PTR *, const GdiStartup *, void *);
extern void WINAPI GdiplusShutdown(ULONG_PTR);
extern int WINAPI GdipLoadImageFromStream(IStream *, Picture **);
extern int WINAPI GdipLoadImageFromFile(const WCHAR *, Picture **);
extern int WINAPI GdipCreateBitmapFromScan0(int,int,int,int,BYTE *,Picture **);
typedef struct { int x,y,width,height; } ImageRect;
typedef struct { UINT width,height; int stride,format; void *pixels; UINT_PTR reserved; } LockedBitmap;
extern int WINAPI GdipBitmapLockBits(Picture *,const ImageRect *,UINT,int,LockedBitmap *);
extern int WINAPI GdipBitmapUnlockBits(Picture *,LockedBitmap *);
extern int WINAPI GdipDisposeImage(Picture *);
extern int WINAPI GdipGetImageWidth(Picture *, UINT *);
extern int WINAPI GdipGetImageHeight(Picture *, UINT *);
extern int WINAPI GdipGetPropertyItemSize(Picture *, UINT, UINT *);
extern int WINAPI GdipGetPropertyItem(Picture *, UINT, UINT, ImageProperty *);
extern int WINAPI GdipImageGetFrameCount(Picture *,const GUID *,UINT *);
extern int WINAPI GdipImageSelectActiveFrame(Picture *,const GUID *,UINT);
extern int WINAPI GdipImageRotateFlip(Picture *, int);
extern int WINAPI GdipCreateFromHDC(HDC, Graphics **);
extern int WINAPI GdipDrawImageRectI(Graphics *, Picture *, int, int, int, int);
extern int WINAPI GdipDeleteGraphics(Graphics *);

const ViewerUI *ui;
enum Playback { NO_MOVIE, LOADING, READY, SEEKING, STARTING, PLAYING, PAUSING, PAUSED };
static HWND window, canvas, video_window, dock, live_button, status;
static HWND sidebar_button, thumbnails, counter, prev_button, next_button;
static HWND speed_button;
static HMENU menu_bar,play_menu,view_menu,speed_menu;
static int window_dpi=96;
static BOOL sidebar, ordinary_video, has_file;
static void layout(void);
static void release_frame_buffer(void);
static BOOL fullscreen, want_play, ended, dragging, priming;
static HWND timeline, time_label;
static FrameTimes frames;
static LONGLONG duration, position, pending_seek=-1, active_seek;
static enum Playback before_seek;
static const GUID media_time={0}; /* MFP_POSITIONTYPE_100NS */
enum { TIMER_PROGRESS=1, TIME_STEPS=10000 };
static WINDOWPLACEMENT placement;
static ULONG_PTR gdiplus;
static Picture *cover;
static IStream *cover_stream;
static IMFPMediaPlayer *player;
static enum Playback playback;
static UINT cover_w, cover_h;
static WCHAR path_buffer[32768];
static const WCHAR app_name[] = L"实况照片灯箱";
static const WCHAR media_filter[] = L"照片和视频\0*.jpg;*.jpeg;*.jfif;*.png;*.apng;*.bmp;*.gif;*.tif;*.tiff;*.webp;*.heic;*.heif;*.avif;*.mp4;*.mov;*.m4v;*.wmv;*.avi;*.mkv;*.webm\0所有文件\0*.*\0";
static const struct { float value; const WCHAR *label; } speeds[] = {
    {0.5f,L"0.5×"},{0.75f,L"0.75×"},{1.0f,L"1×"},{1.25f,L"1.25×"},
    {1.5f,L"1.5×"},{2.0f,L"2×"}
};
enum { NORMAL_RATE=2, RATE_COUNT=sizeof(speeds)/sizeof(*speeds) };
static int wanted_rate=NORMAL_RATE, applied_rate=NORMAL_RATE, pending_rate=-1;
static float slowest,fastest;
static const GUID frame_time={0x6aedbd6d,0x3fb5,0x418a,{0x83,0xa6,0x7f,0x45,0x22,0x9d,0xc8,0x72}};
static int animation_frame=-1,animation_repeats,remaining_repeats;
static ULONGLONG animation_tick;
static Animation *animation;
static const unsigned char *animation_mapping;
static IWICImagingFactory *animation_factory;

static void message(const WCHAR *text) { ui->caption(status, text); }

static int last_step(void) { return frames.count ? frames.count-1 : TIME_STEPS; }

static void display_position(LONGLONG time)
{
    if (!duration) return;
    position=time<0?0:(time>duration?duration:time);
    int frame=frame_at_time(&frames,position);
    int step=frames.count ? frame : (int)((double)position/duration*TIME_STEPS+0.5);
    ui->progress(last_step(),step);
    WCHAR label[112];
    int current=(int)(position/10000%60000), total=(int)(duration/10000%60000);
    int n=wsprintfW(label,L"%d:%02d.%03d / %d:%02d.%03d",
        (int)(position/600000000),current/1000,current%1000,
        (int)(duration/600000000),total/1000,total%1000);
    if (frames.count) wsprintfW(label+n,L"\r\n第 %d / %d 帧",frame+1,frames.count);
    ui->caption(time_label,label);
}

static LONGLONG read_time(BOOL length)
{
    PROPVARIANT value={0};
    HRESULT hr=length ? IMFPMediaPlayer_GetDuration(player,&media_time,&value)
                      : IMFPMediaPlayer_GetPosition(player,&media_time,&value);
    LONGLONG time=SUCCEEDED(hr) && (value.vt==VT_I8 || value.vt==VT_UI8) ? value.hVal.QuadPart : -1;
    PropVariantClear(&value);
    return time;
}

static void reset_timeline(void)
{
    KillTimer(window,TIMER_PROGRESS);
    animation_frame=-1;
    release_frame_buffer();
    applied_rate=NORMAL_RATE;
    pending_rate=-1;
    slowest=fastest=0;
    if (speed_button) ui->caption(speed_button,speeds[applied_rate].label);
    duration=position=0;
    pending_seek=-1;
    want_play=ended=dragging=priming=FALSE;
    if (timeline && GetCapture()==timeline) ReleaseCapture();
    free_frame_times(&frames);
    layout();
}

static int decode_patch(const unsigned char *data,size_t size,unsigned width,unsigned height,unsigned char *out)
{
    if (size>UINT32_MAX) return FALSE;
    IStream *stream=SHCreateMemStream(data,(UINT)size);
    IWICBitmapDecoder *decoder=NULL;
    IWICBitmapFrameDecode *frame=NULL;
    IWICFormatConverter *converter=NULL;
    UINT w=0,h=0;
    BOOL ok=stream &&
        SUCCEEDED(IWICImagingFactory_CreateDecoderFromStream(animation_factory,stream,NULL,WICDecodeMetadataCacheOnDemand,&decoder)) &&
        SUCCEEDED(IWICBitmapDecoder_GetFrame(decoder,0,&frame)) && SUCCEEDED(IWICBitmapFrameDecode_GetSize(frame,&w,&h)) &&
        w==width && h==height && SUCCEEDED(IWICImagingFactory_CreateFormatConverter(animation_factory,&converter)) &&
        SUCCEEDED(IWICFormatConverter_Initialize(converter,(IWICBitmapSource *)frame,&GUID_WICPixelFormat32bppPBGRA,
                  WICBitmapDitherTypeNone,NULL,0,WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(IWICFormatConverter_CopyPixels(converter,NULL,width*4,width*height*4,out));
    if (converter) IWICFormatConverter_Release(converter);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (decoder) IWICBitmapDecoder_Release(decoder);
    if (stream) IStream_Release(stream);
    return ok;
}

static BOOL select_animation_frame(int index)
{
    if (!animation) return !GdipImageSelectActiveFrame(cover,&frame_time,index);
    const BYTE *pixels=animation_render(animation,index,decode_patch);
    Picture *image=NULL;
    if (!pixels || GdipCreateBitmapFromScan0(cover_w,cover_h,(int)cover_w*4,0x000e200b,(BYTE *)pixels,&image)) return FALSE;
    if (cover) GdipDisposeImage(cover);
    cover=image;
    return TRUE;
}

static void set_animation_position(LONGLONG time)
{
    int index=frame_at_time(&frames,time);
    if (index!=animation_frame) {
        if (!select_animation_frame(index)) {
            playback=NO_MOVIE;
            reset_timeline();
            ui->enable(live_button,FALSE);
            message(L"动图帧解码失败，请检查文件及系统图像扩展。");
            return;
        }
        animation_frame=index;
        InvalidateRect(canvas,NULL,FALSE);
    }
    display_position(time);
}

static void tick_animation(void)
{
    ULONGLONG now=GetTickCount64();
    LONGLONG elapsed=(LONGLONG)((now-animation_tick)*10000.0*speeds[applied_rate].value);
    animation_tick=now;
    set_animation_position(animation_advance(position,elapsed,duration,&remaining_repeats));
    if (animation_frame<0) return;
    if (position==duration) {
        KillTimer(window,TIMER_PROGRESS);
        playback=READY;
        ended=TRUE;
        want_play=FALSE;
        ui->caption(live_button,L"重播动图");
        message(L"播放结束 · R 重播");
    }
}

static void schedule_animation(void)
{
    LONGLONG end=animation_frame+1<frames.count ? frames.starts[animation_frame+1] : duration;
    UINT ms=(UINT)((end-position)/(10000.0*speeds[applied_rate].value)+0.5);
    SetTimer(window,TIMER_PROGRESS,max(ms,USER_TIMER_MINIMUM),NULL);
}

static void update_animation(void)
{
    if (playback==PLAYING) tick_animation();
    if (animation_frame<0) return;
    applied_rate=wanted_rate;
    ui->caption(speed_button,speeds[applied_rate].label);
    if (ended) return;
    if (want_play && !dragging) {
        animation_tick=GetTickCount64();
        playback=PLAYING;
        schedule_animation();
        ui->caption(live_button,L"暂停动图");
        message(L"动图 · 空格暂停 · R 重播");
    } else {
        KillTimer(window,TIMER_PROGRESS);
        playback=PAUSED;
        ui->caption(live_button,L"继续播放");
        message(L"已暂停 · 空格继续");
    }
}

static void show_cover(void)
{
    ShowWindow(video_window, SW_HIDE);
    InvalidateRect(canvas, NULL, TRUE);
    ui->caption(live_button, ordinary_video ? L"播放视频" : L"播放 LIVE");
}

static BOOL supports_rate(int index)
{
    return index==NORMAL_RATE || fastest<=0 ||
        (speeds[index].value>=slowest && speeds[index].value<=fastest);
}

static void rate_failed(int index)
{
    if (wanted_rate==index) wanted_rate=applied_rate;
    WCHAR text[96];
    wsprintfW(text,L"当前媒体无法使用 %s，当前速度为 %s",speeds[index].label,speeds[applied_rate].label);
    message(text);
}

static void player_error(void)
{
    playback = NO_MOVIE;
    reset_timeline();
    ui->enable(live_button, FALSE);
    show_cover();
    message(L"视频未能播放。请检查 Windows 的 HEVC 视频扩展及媒体组件。");
}

static void release_photo(void)
{
    IMFPMediaPlayer *old = player;
    player = NULL;  /* Ignore delayed callbacks belonging to the previous photo. */
    playback = NO_MOVIE;
    reset_timeline();
    if (old) {
        IMFPMediaPlayer_Shutdown(old);
        IMFPMediaPlayer_Release(old);
    }
    if (cover) GdipDisposeImage(cover);
    animation_close(animation);
    animation=NULL;
    if (animation_mapping) UnmapViewOfFile(animation_mapping);
    animation_mapping=NULL;
    if (animation_factory) IWICImagingFactory_Release(animation_factory);
    animation_factory=NULL;
    if (cover_stream) IStream_Release(cover_stream);
    cover = NULL;
    cover_stream = NULL;
    cover_w = cover_h = 0;
    ui->enable(live_button, FALSE);
    show_cover();
}

/* Serialize MFPlay commands. Inputs can change the desired transport state
 * while an earlier Play, Pause or SetPosition is still in flight. */
static void update_transport(void)
{
    if (animation_frame>=0) { update_animation(); return; }
    if (!player || (playback!=PLAYING && playback!=PAUSED && playback!=READY)) return;
    if (pending_rate>=0) return;
    if (wanted_rate!=applied_rate) {
        if (supports_rate(wanted_rate)) {
            pending_rate=wanted_rate;
            if (SUCCEEDED(IMFPMediaPlayer_SetRate(player,speeds[wanted_rate].value))) return;
            pending_rate=-1;
        }
        rate_failed(wanted_rate);
    }
    BOOL run=want_play && !dragging;
    if (playback==PLAYING && (!run || pending_seek>=0)) {
        playback = PAUSING;
        if (FAILED(IMFPMediaPlayer_Pause(player))) player_error();
    } else if (pending_seek>=0) {
        PROPVARIANT target={0};
        target.vt=VT_I8;
        /* A stopped renderer needs a clock before it can show a paused
         * frame. Prime at zero, then seek to the requested frame on pause. */
        active_seek=playback==READY && !run ? 0 : pending_seek;
        target.hVal.QuadPart=active_seek;
        if (playback!=READY || run) pending_seek=-1;
        before_seek=playback;
        playback=SEEKING;
        if (FAILED(IMFPMediaPlayer_SetPosition(player,&media_time,&target))) player_error();
    } else if (run && playback!=PLAYING) {
        playback=STARTING;
        if (FAILED(IMFPMediaPlayer_Play(player))) player_error();
    }
}

static void play_live(void)
{
    if ((!player && animation_frame<0) || playback==NO_MOVIE || ended) return;
    want_play=!want_play;
    update_transport();
}

static void replay(void)
{
    if ((!player && animation_frame<0) || playback==NO_MOVIE) return;
    ended=dragging=FALSE;
    if (GetCapture()==timeline) ReleaseCapture();
    want_play=TRUE;
    if (animation_frame>=0) {
        remaining_repeats=animation_repeats;
        playback=READY;
        set_animation_position(0);
        if (animation_frame>=0) update_animation();
        return;
    }
    pending_seek=playback==LOADING ? -1 : 0;
    display_position(0);
    update_transport();
}

static HRESULT STDMETHODCALLTYPE callback_query(IMFPMediaPlayerCallback *self, REFIID id, void **out)
{
    static const GUID cb = {0x766c8ffb,0x5fdb,0x4fea,{0xa2,0x8d,0xb9,0x12,0x99,0x6f,0x51,0xbd}};
    static const GUID unknown = {0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    if (!out) return E_POINTER;
    *out = NULL;
    if (memcmp(id,&cb,sizeof(cb)) && memcmp(id,&unknown,sizeof(unknown))) return E_NOINTERFACE;
    *out = self;
    return S_OK;
}

/* The callback has static lifetime and is registered on the window's STA. */
static ULONG STDMETHODCALLTYPE callback_ref(IMFPMediaPlayerCallback *self) { (void)self; return 1; }

static void STDMETHODCALLTYPE media_event(IMFPMediaPlayerCallback *self, MFP_EVENT_HEADER *e)
{
    (void)self;
    if (e->pMediaPlayer != player || !player || playback == NO_MOVIE) return;
    if (e->eEventType==MFP_EVENT_TYPE_RATE_SET) {
        int request=pending_rate;
        if (request<0) return;
        pending_rate=-1;
        if (FAILED(e->hrEvent)) rate_failed(request);
        else {
            float rate=((MFP_RATE_SET_EVENT *)e)->flRate;
            for (int i=0;i<RATE_COUNT;++i) if (speeds[i].value==rate) { applied_rate=i; break; }
            if (wanted_rate==request) wanted_rate=applied_rate;
            ui->caption(speed_button,speeds[applied_rate].label);
        }
        update_transport();
        return;
    }
    if (FAILED(e->hrEvent) || e->eEventType == MFP_EVENT_TYPE_ERROR) { player_error(); return; }
    switch (e->eEventType) {
    case MFP_EVENT_TYPE_MEDIAITEM_CREATED: {
        if (playback != LOADING) break;
        IMFPMediaItem *item = ((MFP_MEDIAITEM_CREATED_EVENT *)e)->pMediaItem;
        BOOL video = FALSE, selected = FALSE;
        if (!item || FAILED(IMFPMediaItem_HasVideo(item,&video,&selected)) || !video || !selected ||
            FAILED(IMFPMediaPlayer_SetMediaItem(player,item))) player_error();
        break;
    }
    case MFP_EVENT_TYPE_MEDIAITEM_SET:
        if (playback != LOADING) break;
        playback = READY;
        if (FAILED(IMFPMediaPlayer_GetSupportedRates(player,TRUE,&slowest,&fastest))) slowest=fastest=0;
        duration=read_time(TRUE);
        if (duration<0) duration=0;
        if (duration) {
            display_position(0);
        }
        layout();
        message(ordinary_video ? L"视频 · 空格播放" : L"实况照片 · 空格播放");
        update_transport();
        break;
    case MFP_EVENT_TYPE_POSITION_SET:
        if (playback == SEEKING) {
            playback=before_seek;
            if (pending_seek<0) display_position(active_seek);
            if (playback==READY) {
                if (!want_play || dragging || pending_seek>=0) {
                    if (pending_seek<0) pending_seek=active_seek;
                    priming=SUCCEEDED(IMFPMediaPlayer_SetMute(player,TRUE));
                }
                playback=STARTING;
                if (FAILED(IMFPMediaPlayer_Play(player))) player_error();
            } else {
                IMFPMediaPlayer_UpdateVideo(player);
                update_transport();
            }
        }
        break;
    case MFP_EVENT_TYPE_PLAY:
        if (playback != STARTING) break;
        playback = PLAYING;
        if (!priming) {
            ShowWindow(video_window, SW_SHOW);
            ui->caption(live_button, ordinary_video ? L"暂停视频" : L"暂停实况");
            message(L"正在播放 · 空格暂停 · R 重播");
            IMFPMediaPlayer_UpdateVideo(player);
        }
        if (duration) SetTimer(window,TIMER_PROGRESS,33,NULL);
        update_transport();
        break;
    case MFP_EVENT_TYPE_PAUSE:
        if (playback == PAUSING) {
            playback = PAUSED;
            KillTimer(window,TIMER_PROGRESS);
            if (priming) { IMFPMediaPlayer_SetMute(player,FALSE); priming=FALSE; }
            ShowWindow(video_window,SW_SHOW);
            if (pending_seek<0 && duration) {
                LONGLONG time=read_time(FALSE);
                if (time>=0) display_position(time);
            }
            ui->caption(live_button,L"继续播放");
            message(L"已暂停 · 空格继续");
            update_transport();
        }
        break;
    case MFP_EVENT_TYPE_PLAYBACK_ENDED:
        if (playback != PLAYING && playback != PAUSING) break;
        KillTimer(window,TIMER_PROGRESS);
        if (priming) { IMFPMediaPlayer_SetMute(player,FALSE); priming=FALSE; }
        playback = READY;
        if (pending_seek>=0) { update_transport(); break; }
        want_play=FALSE;
        ended=TRUE;
        display_position(duration);
        if (!ordinary_video) show_cover();
        ui->caption(live_button,ordinary_video?L"重播视频":L"重播实况");
        message(L"播放结束 · R 重播");
        break;
    default: break;
    }
}

static IMFPMediaPlayerCallbackVtbl callback_methods = {
    callback_query, callback_ref, callback_ref, media_event
};
static IMFPMediaPlayerCallback callback = {&callback_methods};

static void prepare_movie(const BYTE *data, UINT size)
{
    frames=mp4_frame_times(data,size);
    IStream *stream = SHCreateMemStream(data,size);
    IMFByteStream *bytes = NULL;
    HRESULT hr = stream ? MFPCreateMediaPlayer(NULL,FALSE,0,&callback,video_window,&player) : E_OUTOFMEMORY;
    if (SUCCEEDED(hr)) hr = MFCreateMFByteStreamOnStream(stream,&bytes);
    if (SUCCEEDED(hr)) {
        IMFAttributes *attrs = NULL;
        if (SUCCEEDED(IMFByteStream_QueryInterface(bytes,&IID_IMFAttributes,(void **)&attrs))) {
            IMFAttributes_SetString(attrs,&MF_BYTESTREAM_CONTENT_TYPE,L"video/mp4");
            IMFAttributes_Release(attrs);
        }
        playback = LOADING;
        hr = IMFPMediaPlayer_CreateMediaItemFromObject(player,(IUnknown *)bytes,FALSE,0,NULL);
    }
    if (bytes) IMFByteStream_Release(bytes);
    if (stream) IStream_Release(stream);
    if (FAILED(hr)) { player_error(); return; }
    ui->enable(live_button, TRUE);
    message(L"正在准备实况视频…");
}

static void measure_cover(void)
{
    if (!cover) return;
    UINT bytes = 0;
    if (!GdipGetPropertyItemSize(cover,0x112,&bytes) && bytes >= sizeof(ImageProperty)) {
        ImageProperty *orientation = HeapAlloc(GetProcessHeap(),0,bytes);
        if (orientation && !GdipGetPropertyItem(cover,0x112,bytes,orientation) &&
            orientation->type == 3 && orientation->length == 2 && orientation->value) {
            unsigned n = *(unsigned short *)orientation->value;
            static const BYTE transforms[] = {0,0,4,2,6,5,1,7,3};
            if (n >= 2 && n <= 8) GdipImageRotateFlip(cover,transforms[n]);
        }
        if (orientation) HeapFree(GetProcessHeap(),0,orientation);
    }
    GdipGetImageWidth(cover,&cover_w);
    GdipGetImageHeight(cover,&cover_h);
}

static void jpeg_content(const BYTE *data, PhotoKind kind, const PhotoParts *parts)
{
    cover_stream=SHCreateMemStream(data,(UINT)parts->cover_size);
    if (cover_stream) GdipLoadImageFromStream(cover_stream,&cover);
    measure_cover();
    if (kind==PHOTO_LIVE) prepare_movie(data+parts->movie_offset,(UINT)parts->movie_size);
    else message(kind==PHOTO_STILL?L"静态照片":L"实况视频数据不完整，已显示封面。");
    if (!cover_w || !cover_h) message(L"封面解码失败");
}

/* Optional Windows Imaging Component codecs provide HEIF, AVIF and WebP. */
static BOOL load_wic(const WCHAR *path)
{
    IWICImagingFactory *factory=NULL;
    IWICBitmapDecoder *decoder=NULL;
    IWICBitmapFrameDecode *frame=NULL;
    IWICFormatConverter *converter=NULL;
    UINT w=0,h=0;
    Picture *image=NULL;
    BOOL ok=FALSE;
    if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory,NULL,CLSCTX_INPROC_SERVER,&IID_IWICImagingFactory,(void **)&factory))) return FALSE;
    if (FAILED(IWICImagingFactory_CreateDecoderFromFilename(factory,path,NULL,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder)) ||
        FAILED(IWICBitmapDecoder_GetFrame(decoder,0,&frame)) || FAILED(IWICBitmapFrameDecode_GetSize(frame,&w,&h)) ||
        !w || !h || (uint64_t)w*h>0x3fffffff ||
        FAILED(IWICImagingFactory_CreateFormatConverter(factory,&converter)) ||
        FAILED(IWICFormatConverter_Initialize(converter,(IWICBitmapSource *)frame,&GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone,NULL,0,WICBitmapPaletteTypeCustom))) goto done;
    const int format=0x000e200b; /* PixelFormat32bppPARGB */
    if (!GdipCreateBitmapFromScan0(w,h,0,format,NULL,&image)) {
        ImageRect rect={0,0,(int)w,(int)h};
        LockedBitmap bits={0};
        if (!GdipBitmapLockBits(image,&rect,2,format,&bits)) {
            ok=bits.stride>0 && (uint64_t)bits.stride*h<=UINT32_MAX &&
               SUCCEEDED(IWICFormatConverter_CopyPixels(converter,NULL,bits.stride,(UINT)bits.stride*h,bits.pixels));
            GdipBitmapUnlockBits(image,&bits);
        }
    }
done:
    if (ok) cover=image;
    else if (image) GdipDisposeImage(image);
    if (converter) IWICFormatConverter_Release(converter);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (decoder) IWICBitmapDecoder_Release(decoder);
    IWICImagingFactory_Release(factory);
    return ok;
}

static FrameTimes file_frame_times(const WCHAR *path)
{
    FrameTimes result={0};
    const WCHAR *ext=PathFindExtensionW(path);
    if (lstrcmpiW(ext,L".mp4") && lstrcmpiW(ext,L".mov") && lstrcmpiW(ext,L".m4v")) return result;
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                            NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file==INVALID_HANDLE_VALUE) return result;
    LARGE_INTEGER size;
    if (GetFileSizeEx(file,&size) && size.QuadPart>0) {
        HANDLE map=CreateFileMappingW(file,NULL,PAGE_READONLY,0,0,NULL);
        if (map) {
            const BYTE *data=MapViewOfFile(map,FILE_MAP_READ,0,0,0);
            if (data) { result=mp4_frame_times(data,(size_t)size.QuadPart); UnmapViewOfFile(data); }
            CloseHandle(map);
        }
    }
    CloseHandle(file);
    return result;
}

static ImageProperty *gif_property(UINT id,UINT max_payload)
{
    UINT size=0;
    if (GdipGetPropertyItemSize(cover,id,&size) || size<sizeof(ImageProperty) ||
        size>sizeof(ImageProperty)+max_payload) return NULL;
    ImageProperty *p=HeapAlloc(GetProcessHeap(),0,size);
    if (p && (GdipGetPropertyItem(cover,id,size,p) || !p->value || p->length>size-sizeof(*p))) {
        HeapFree(GetProcessHeap(),0,p);
        return NULL;
    }
    return p;
}

static void open_gif(void)
{
    UINT count=0;
    if (GdipImageGetFrameCount(cover,&frame_time,&count) || count<2) return;
    ImageProperty *delays=gif_property(0x5100,4000000);
    frames=gif_frame_times(count,delays && delays->type==4 ? delays->value : NULL,
                           delays ? delays->length/4 : 0,&duration);
    if (delays) HeapFree(GetProcessHeap(),0,delays);
    if (!frames.count) { message(L"无法建立 GIF 帧时间表"); return; }
    ImageProperty *loop=gif_property(0x5101,16);
    animation_repeats=0;
    if (loop && loop->type==3 && loop->length==2) {
        unsigned short n=*(unsigned short *)loop->value;
        animation_repeats=n ? n : -1;
    }
    if (loop) HeapFree(GetProcessHeap(),0,loop);
}

static BOOL open_chunk_animation(const WCHAR *path)
{
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file==INVALID_HANDLE_VALUE) return FALSE;
    LARGE_INTEGER size;
    if (GetFileSizeEx(file,&size) && size.QuadPart>0) {
        HANDLE mapping=CreateFileMappingW(file,NULL,PAGE_READONLY,0,0,NULL);
        if (mapping) {
            animation_mapping=MapViewOfFile(mapping,FILE_MAP_READ,0,0,0);
            CloseHandle(mapping);
        }
    }
    CloseHandle(file);
    if (!animation_mapping) return FALSE;
    animation=animation_open(animation_mapping,(size_t)size.QuadPart,&frames,&duration,&cover_w,&cover_h,&animation_repeats);
    if (!animation) {
        UnmapViewOfFile(animation_mapping); animation_mapping=NULL;
        return FALSE;
    }
    if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory,NULL,CLSCTX_INPROC_SERVER,&IID_IWICImagingFactory,(void **)&animation_factory)) ||
        !select_animation_frame(0)) {
        reset_timeline();
        message(L"无法解码动图，请检查文件。WebP 需要 Windows WebP 图像扩展。");
    } else if (frames.count==1) {
        reset_timeline();
        message(L"静态照片");
    }
    return TRUE;
}

static void start_animation(void)
{
    animation_frame=0;
    remaining_repeats=animation_repeats;
    want_play=TRUE;
    playback=READY;
    layout();
    display_position(0);
    ui->enable(live_button,TRUE);
    update_animation();
}

static void display_file(const WCHAR *path, enum MediaType type)
{
    ordinary_video=type==MEDIA_VIDEO;
    release_photo();
    has_file=TRUE;
    SetWindowTextW(window,PathFindFileNameW(path));
    if (ordinary_video) {
        playback=LOADING;
        want_play=TRUE;
        frames=file_frame_times(path);
        HRESULT hr=MFPCreateMediaPlayer(NULL,FALSE,0,&callback,video_window,&player);
        if (SUCCEEDED(hr)) hr=IMFPMediaPlayer_CreateMediaItemFromURL(player,path,FALSE,0,NULL);
        if (FAILED(hr)) player_error();
        else { ui->enable(live_button,TRUE); message(L"正在打开视频…"); }
    } else if (type==MEDIA_JPEG) {
        if (read_jpeg(path,jpeg_content)==PHOTO_INVALID) message(L"无法读取 JPEG 文件");
    } else {
        const WCHAR *ext=PathFindExtensionW(path);
        BOOL chunks=!lstrcmpiW(ext,L".png") || !lstrcmpiW(ext,L".apng") || !lstrcmpiW(ext,L".webp");
        if (!chunks || !open_chunk_animation(path)) {
            if (GdipLoadImageFromFile(path,&cover)) load_wic(path);
            measure_cover();
            message(cover_w && cover_h ? L"静态照片" : L"无法解码照片，请检查文件及系统图像扩展。");
            if (cover_w && cover_h && !lstrcmpiW(ext,L".gif")) open_gif();
        }
        if (frames.count) start_animation();
    }
    InvalidateRect(canvas,NULL,TRUE);
}

static void choose_photo(void)
{
    OPENFILENAMEW dialog = {0};
    path_buffer[0] = 0;
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window;
    dialog.lpstrFilter = media_filter;
    dialog.lpstrFile = path_buffer;
    dialog.nMaxFile = sizeof(path_buffer)/sizeof(path_buffer[0]);
    dialog.Flags = OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&dialog)) { browser_open(path_buffer); SetFocus(window); }
}

static void toggle_fullscreen(void)
{
    if (!fullscreen) {
        MONITORINFO monitor = {sizeof(monitor)};
        if (!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor)) return;
        placement.length = sizeof(placement);
        GetWindowPlacement(window,&placement);
        fullscreen = TRUE;
        SetMenu(window,NULL);
        SetWindowLongPtrW(window,GWL_STYLE,WS_POPUP|WS_VISIBLE|WS_CLIPCHILDREN);
        RECT r = monitor.rcMonitor;
        SetWindowPos(window,HWND_TOP,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_FRAMECHANGED|SWP_NOCOPYBITS);
    } else {
        fullscreen = FALSE;
        SetWindowLongPtrW(window,GWL_STYLE,WS_OVERLAPPEDWINDOW|WS_VISIBLE|WS_CLIPCHILDREN);
        SetMenu(window,menu_bar);
        SetWindowPlacement(window,&placement);
        SetWindowPos(window,NULL,0,0,0,0,SWP_FRAMECHANGED|SWP_NOCOPYBITS|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER);
    }
    SetFocus(window);
}

/* Reuse a display-sized bitmap while the animation is playing. Both the
 * black margins and the scaled, possibly transparent image belong to a frame. */
static HDC frame_dc;
static HBITMAP frame_bitmap;
static SIZE frame_size;

static void release_frame_buffer(void)
{
    if (frame_dc) DeleteDC(frame_dc);
    if (frame_bitmap) DeleteObject(frame_bitmap);
    frame_dc=NULL;
    frame_bitmap=NULL;
}

static HDC frame_buffer(HDC display,int width,int height)
{
    if (frame_dc && frame_size.cx==width && frame_size.cy==height) return frame_dc;
    release_frame_buffer();
    frame_dc=CreateCompatibleDC(display);
    if (frame_dc) frame_bitmap=CreateCompatibleBitmap(display,width,height);
    if (!frame_bitmap || !SelectObject(frame_dc,frame_bitmap)) {
        release_frame_buffer();
        return NULL;
    }
    frame_size=(SIZE){width,height};
    return frame_dc;
}

static BOOL draw_cover(HDC dc,RECT *r)
{
    if (!FillRect(dc,r,(HBRUSH)GetStockObject(BLACK_BRUSH))) return FALSE;
    if (cover && cover_w && cover_h) {
        double scale=min((double)r->right/cover_w,(double)r->bottom/cover_h);
        int width=max(1,(int)(cover_w*scale)), height=max(1,(int)(cover_h*scale));
        Graphics *graphics=NULL;
        if (GdipCreateFromHDC(dc,&graphics)) return FALSE;
        int error=GdipDrawImageRectI(graphics,cover,(r->right-width)/2,(r->bottom-height)/2,width,height);
        GdipDeleteGraphics(graphics);
        return !error;
    }
    if (!has_file) {
        SetTextColor(dc,RGB(215,215,215));
        SetBkMode(dc,TRANSPARENT);
        DrawTextW(dc,L"将照片或视频拖到此处",-1,r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
    }
    return TRUE;
}

static void paint_cover(HDC display,RECT *r,BOOL animated)
{
    if (r->right<=0 || r->bottom<=0) return;
    HDC buffer=animated ? frame_buffer(display,r->right,r->bottom) : NULL;
    if (buffer) {
        if (!draw_cover(buffer,r)) return;
        if (BitBlt(display,0,0,r->right,r->bottom,buffer,0,0,SRCCOPY)) return;
        release_frame_buffer();
    }
    draw_cover(display,r);
}

static LRESULT CALLBACK canvas_proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (hwnd==canvas && msg==WM_ERASEBKGND) return 1;
    if (hwnd==canvas && (msg==WM_DESTROY || msg==WM_DISPLAYCHANGE)) release_frame_buffer();
    if (msg == WM_LBUTTONDOWN) { SetFocus(window); play_live(); return 0; }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd,&ps);
        RECT r;
        GetClientRect(hwnd,&r);
        if (hwnd == video_window && player) {
            if (ended) FillRect(dc,&r,(HBRUSH)GetStockObject(BLACK_BRUSH));
            IMFPMediaPlayer_UpdateVideo(player);
        }
        else paint_cover(dc,&r,hwnd==canvas && animation_frame>=0);
        EndPaint(hwnd,&ps);
        return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

static void layout(void)
{
    if (!dock || !thumbnails || !IsWindow(dock)) return;
    RECT r;
    GetClientRect(window,&r);
    int bar=ui->measure(r.right,fullscreen,duration>0,sidebar);
    int side=sidebar ? min(r.right/3,MulDiv(288,window_dpi,96)) : 0;
    int height=r.bottom>bar?r.bottom-bar:0;
    /* The entire centered picture moves when its viewport grows. Copying the
     * old client pixels leaves the former small cover in the paint clip. */
    UINT flags=SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOCOPYBITS;
    SetWindowPos(canvas,NULL,side,0,r.right-side,height,flags);
    SetWindowPos(video_window,NULL,side,0,r.right-side,height,flags);
    MoveWindow(thumbnails,0,0,side,height,TRUE);
    ShowWindow(thumbnails,sidebar?SW_SHOW:SW_HIDE);
    MoveWindow(dock,0,height,r.right,bar,TRUE);
    ShowWindow(dock,bar?SW_SHOW:SW_HIDE);
    HWND surface=IsWindowVisible(video_window)?video_window:canvas;
    RedrawWindow(surface,NULL,NULL,RDW_INVALIDATE|RDW_UPDATENOW);
}

static void seek_step(int step)
{
    if (!duration || (!player && animation_frame<0)) return;
    if (step<0) step=0;
    if (step>last_step()) step=last_step();
    LONGLONG time=frames.count ? frames.starts[step] :
        (duration-1)/TIME_STEPS*step + (duration-1)%TIME_STEPS*step/TIME_STEPS;
    if (time>=duration) time=duration-1;
    if (animation_frame>=0) {
        if (ended) remaining_repeats=animation_repeats;
        ended=FALSE;
        playback=PAUSED;
        set_animation_position(time);
        if (animation_frame>=0) update_animation();
        return;
    }
    ended=FALSE;
    display_position(time);
    if (playback==SEEKING && active_seek==time && before_seek==PAUSED) pending_seek=-1;
    else pending_seek=time;
    update_transport();
}

enum { KEY_PREV, KEY_NEXT, KEY_PLAY, KEY_SIDEBAR, KEY_COUNT };
static const WCHAR *const key_labels[]={L"上一项",L"下一项",L"播放 / 暂停",L"缩略图"};
static const BYTE default_keys[KEY_COUNT]={'A','D','P','T'};
static BYTE keys[KEY_COUNT]={'A','D','P','T'};
static int binding=-1;
static const WCHAR settings_path[]=L"Software\\ShikuangViewer";

static BOOL bindable(UINT vk)
{
    return (vk>='A' && vk<='Z' && vk!='R') || (vk>='0' && vk<='9') ||
        (vk>=VK_F1 && vk<=VK_F10) || vk==VK_F12;
}

static void load_keys(void)
{
    BYTE saved[KEY_COUNT];
    DWORD size=sizeof(saved);
    if (RegGetValueW(HKEY_CURRENT_USER,settings_path,L"Keys",RRF_RT_REG_BINARY,NULL,saved,&size)!=ERROR_SUCCESS ||
        size!=sizeof(saved)) return;
    for (int i=0;i<KEY_COUNT;++i) {
        if (!bindable(saved[i]) && saved[i]!='R') return;
        for (int j=0;j<i;++j) if (saved[i]==saved[j]) return;
    }
    for (int i=0;i<KEY_COUNT;++i) if (saved[i]=='R') {
        BYTE key=default_keys[i];
        if (memchr(saved,key,KEY_COUNT))
            for (key='A'; key=='R' || memchr(saved,key,KEY_COUNT); ++key) {}
        saved[i]=key;
    }
    memcpy(keys,saved,sizeof(keys));
}

static void save_keys(void)
{
    LONG error=RegSetKeyValueW(HKEY_CURRENT_USER,settings_path,L"Keys",REG_BINARY,keys,sizeof(keys));
    message(error==ERROR_SUCCESS ? L"快捷键已保存" : L"快捷键已应用；本次设置无法保存");
}

static void shortcuts_menu(void)
{
    int choice=ui->shortcuts(keys);
    if (choice==KEY_COUNT+1) { memcpy(keys,default_keys,sizeof(keys)); save_keys(); }
    else if (choice>0 && choice<=KEY_COUNT) {
        binding=choice-1;
        WCHAR prompt[120];
        wsprintfW(prompt,L"为「%s」按一个字母、数字或功能键，Esc 取消",key_labels[binding]);
        message(prompt);
    }
    SetFocus(window);
}

static void change_binding(UINT key)
{
    if (key==VK_ESCAPE) { binding=-1; message(L"已取消设置"); return; }
    if (key=='R') { message(L"R 用于从头重播，请换一个键"); return; }
    if (!bindable(key) || GetKeyState(VK_CONTROL)<0 || GetKeyState(VK_SHIFT)<0 || GetKeyState(VK_MENU)<0) {
        message(L"请选择单个字母、数字、F1–F10 或 F12；Esc 取消");
        return;
    }
    for (int i=0;i<KEY_COUNT;++i) if (i!=binding && keys[i]==key) {
        message(L"此键已分配给其他操作，请换一个键"); return;
    }
    keys[binding]=(BYTE)key;
    binding=-1;
    save_keys();
}

static void toggle_sidebar(void)
{
    sidebar=!sidebar;
    ui->caption(sidebar_button,sidebar?L"收起缩略图":L"缩略图");
    layout();
    SetFocus(window);
}

static HMENU submenu(HMENU parent,const WCHAR *name)
{
    HMENU menu=CreatePopupMenu();
    AppendMenuW(parent,MF_POPUP,(UINT_PTR)menu,name);
    return menu;
}

static void create_menus(void)
{
    menu_bar=CreateMenu();
    HMENU file=submenu(menu_bar,L"文件(&F)");
    AppendMenuW(file,MF_STRING,ID_OPEN,L"打开文件…\tCtrl+O");
    AppendMenuW(file,MF_SEPARATOR,0,NULL);
    AppendMenuW(file,MF_STRING,ID_EXIT,L"退出\tEsc");
    play_menu=submenu(menu_bar,L"播放(&P)");
    AppendMenuW(play_menu,MF_STRING,ID_LIVE,L"播放 / 暂停\t空格");
    AppendMenuW(play_menu,MF_STRING,ID_REPLAY,L"从头重播\tR");
    speed_menu=submenu(play_menu,L"播放速度");
    for (int i=0;i<RATE_COUNT;++i) AppendMenuW(speed_menu,MF_STRING,ID_RATE_FIRST+i,speeds[i].label);
    AppendMenuW(play_menu,MF_SEPARATOR,0,NULL);
    AppendMenuW(play_menu,MF_STRING,ID_FRAME_PREV,L"后退一步");
    AppendMenuW(play_menu,MF_STRING,ID_FRAME_NEXT,L"前进一步");
    view_menu=submenu(menu_bar,L"浏览(&V)");
    AppendMenuW(view_menu,MF_STRING,ID_PREV,L"上一项\t←");
    AppendMenuW(view_menu,MF_STRING,ID_NEXT,L"下一项\t→");
    AppendMenuW(view_menu,MF_SEPARATOR,0,NULL);
    AppendMenuW(view_menu,MF_STRING,ID_SIDEBAR,L"缩略图");
    AppendMenuW(view_menu,MF_STRING,ID_REFRESH,L"刷新目录索引\tF5");
    AppendMenuW(view_menu,MF_STRING,ID_FULLSCREEN,L"全屏\tF11");
    HMENU settings=submenu(menu_bar,L"设置(&S)");
    AppendMenuW(settings,MF_STRING,ID_KEYS,L"自定义快捷键…");
    AppendMenuW(settings,MF_STRING,ID_DEFAULT_APP,L"设置为默认播放程序…");
    HMENU help=submenu(menu_bar,L"帮助(&H)");
    AppendMenuW(help,MF_STRING,ID_ABOUT,L"关于实况照片灯箱…");
}

static void refresh_menu(HMENU menu)
{
    if (menu==speed_menu) {
        for (int i=0;i<RATE_COUNT;++i)
            EnableMenuItem(menu,ID_RATE_FIRST+i,playback>LOADING && supports_rate(i)?MF_ENABLED:MF_GRAYED);
        CheckMenuRadioItem(menu,ID_RATE_FIRST,ID_RATE_FIRST+RATE_COUNT-1,ID_RATE_FIRST+applied_rate,MF_BYCOMMAND);
    } else if (menu==play_menu) {
        const WCHAR *action=ended ? L"重播" : want_play ? L"暂停\t空格" : playback==PAUSED ? L"继续播放\t空格" : L"播放\t空格";
        ModifyMenuW(menu,ID_LIVE,MF_BYCOMMAND|MF_STRING,ID_LIVE,action);
        EnableMenuItem(menu,ID_LIVE,playback!=NO_MOVIE?MF_ENABLED:MF_GRAYED);
        EnableMenuItem(menu,ID_REPLAY,playback!=NO_MOVIE?MF_ENABLED:MF_GRAYED);
        EnableMenuItem(menu,ID_FRAME_PREV,duration?MF_ENABLED:MF_GRAYED);
        EnableMenuItem(menu,ID_FRAME_NEXT,duration?MF_ENABLED:MF_GRAYED);
    } else if (menu==view_menu) {
        ModifyMenuW(menu,ID_REFRESH,MF_BYCOMMAND|MF_STRING|(has_file?MF_ENABLED:MF_GRAYED),ID_REFRESH,
            memchr(keys,VK_F5,KEY_COUNT)?L"刷新目录索引\tCtrl+R":L"刷新目录索引\tF5 / Ctrl+R");
        CheckMenuItem(menu,ID_SIDEBAR,sidebar?MF_CHECKED:MF_UNCHECKED);
        EnableMenuItem(menu,ID_PREV,IsWindowEnabled(prev_button)?MF_ENABLED:MF_GRAYED);
        EnableMenuItem(menu,ID_NEXT,IsWindowEnabled(next_button)?MF_ENABLED:MF_GRAYED);
    }
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_FOLDER_READY: case WM_THUMB_READY:
        browser_event(msg,l); return 0;
    case WM_SELECT_ROW: browser_select((int)w); return 0;
    case WM_REQUEST_THUMB: browser_request_thumbnail((int)w); return 0;
    case WM_SIZE: if (canvas) layout(); return 0;
    case WM_INITMENUPOPUP:
        if (!HIWORD(l)) { refresh_menu((HMENU)w); return 0; }
        break;
    case WM_TIMER:
        if (w==TIMER_PROGRESS && animation_frame>=0 && playback==PLAYING) {
            tick_animation();
            if (playback==PLAYING) schedule_animation();
            return 0;
        }
        if (w==TIMER_PROGRESS && player && playback==PLAYING && !dragging && duration) {
            LONGLONG time=read_time(FALSE);
            if (time>=0 && time!=position) display_position(time);
        }
        return 0;
    case WM_SEEK_BEGIN:
        if (duration) { dragging=TRUE; update_transport(); }
        return 0;
    case WM_SEEK_TO: seek_step((int)w); return 0;
    case WM_SEEK_END:
        if (dragging) { dragging=FALSE; update_transport(); }
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *limits = (MINMAXINFO *)l;
        limits->ptMinTrackSize.x = MulDiv(480,window_dpi,96);
        limits->ptMinTrackSize.y = MulDiv(260,window_dpi,96);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(w)>=ID_RATE_FIRST && LOWORD(w)<ID_RATE_FIRST+RATE_COUNT) {
            if ((player || animation_frame>=0) && playback>LOADING) {
                wanted_rate=LOWORD(w)-ID_RATE_FIRST;
                update_transport();
            }
            return 0;
        }
        switch (LOWORD(w)) {
        case ID_SPEED: {
            RECT button;
            GetWindowRect(speed_button,&button);
            TrackPopupMenu(speed_menu,TPM_BOTTOMALIGN|TPM_RIGHTALIGN,button.right,button.top,0,window,NULL);
            break;
        }
        case ID_FRAME_PREV: case ID_FRAME_NEXT:
            if (duration) {
                int step=frames.count?frame_at_time(&frames,position):(int)((double)position/duration*TIME_STEPS+0.5);
                seek_step(step+(LOWORD(w)==ID_FRAME_PREV?-1:1));
            }
            break;
        case ID_REPLAY: replay(); break;
        case ID_DEFAULT_APP: case ID_ABOUT:
            ui->desktop_action(LOWORD(w),media_filter+lstrlenW(media_filter)+1); break;
        case ID_EXIT: DestroyWindow(hwnd); break;
        case ID_OPEN: choose_photo(); break;
        case ID_REFRESH: browser_refresh(); break;
        case ID_SIDEBAR: toggle_sidebar(); break;
        case ID_KEYS: shortcuts_menu(); break;
        case ID_PREV: browser_step(-1); SetFocus(window); break;
        case ID_NEXT: browser_step(1); SetFocus(window); break;
        case ID_LIVE: if (ended) replay(); else play_live(); break;
        case ID_FULLSCREEN: toggle_fullscreen(); break;
        }
        return 0;
    case WM_DROPFILES:
        if (DragQueryFileW((HDROP)w,0,path_buffer,32768)) { browser_open(path_buffer); SetFocus(window); }
        DragFinish((HDROP)w);
        return 0;
    case WM_DESTROY:
        if (fullscreen && menu_bar) DestroyMenu(menu_bar);
        browser_close();
        release_photo();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

static int run(void)
{
    HINSTANCE instance = GetModuleHandleW(NULL);
    HDC screen=GetDC(NULL);
    if (screen) { window_dpi=GetDeviceCaps(screen,LOGPIXELSX); ReleaseDC(NULL,screen); }
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance,MAKEINTRESOURCEW(32512));
    wc.hCursor = LoadCursorW(NULL,IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = L"ShikuangViewer";
    if (!RegisterClassW(&wc)) return 1;
    wc.lpfnWndProc = canvas_proc;
    wc.style = CS_HREDRAW|CS_VREDRAW;
    wc.lpszClassName = L"ShikuangPhotoCanvas";
    wc.hbrBackground = NULL;
    if (!RegisterClassW(&wc)) return 1;
    create_menus();
    window = CreateWindowExW(0,L"ShikuangViewer",app_name,WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
                             CW_USEDEFAULT,CW_USEDEFAULT,1040,700,NULL,menu_bar,instance,NULL);
    if (!window) return 1;
    canvas = CreateWindowExW(0,wc.lpszClassName,L"",WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS,0,0,0,0,
                             window,NULL,instance,NULL);
    video_window = CreateWindowExW(0,wc.lpszClassName,L"",WS_CHILD|WS_CLIPSIBLINGS,0,0,0,0,
                                   window,NULL,instance,NULL);
    SetWindowPos(video_window,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE);
    dock=ui->create(window);
    if (!dock) { DestroyWindow(window); return 1; }
    sidebar_button=ui->control(ID_SIDEBAR);
    prev_button=ui->control(ID_PREV);
    next_button=ui->control(ID_NEXT);
    live_button=ui->control(ID_LIVE);
    counter=ui->control(ID_COUNTER);
    status=ui->control(ID_STATUS);
    timeline=ui->control(ID_TIMELINE);
    time_label=ui->control(ID_TIME);
    speed_button=ui->control(ID_SPEED);
    thumbnails=ui->control(ID_LIST);
    browser_init(window,thumbnails,counter,prev_button,next_button,display_file);
    load_keys();
    ui->enable(live_button,FALSE);
    DragAcceptFiles(window,TRUE);
    layout();
    ShowWindow(window,SW_SHOW);
    int count = 0;
    WCHAR **args = CommandLineToArgvW(GetCommandLineW(),&count);
    if (args && count > 1) browser_open(args[1]);
    if (args) LocalFree(args);
    MSG m;
    while (GetMessageW(&m,NULL,0,0) > 0) {
        if (m.message == WM_KEYDOWN || (m.message==WM_SYSKEYDOWN && m.wParam==VK_F10 && GetKeyState(VK_MENU)>=0)) {
            if (binding>=0) { if (!(m.lParam&(1L<<30))) change_binding((UINT)m.wParam); continue; }
            BOOL plain=GetKeyState(VK_CONTROL)>=0 && GetKeyState(VK_MENU)>=0 && GetKeyState(VK_SHIFT)>=0;
            if (plain) {
                if (m.wParam==VK_RETURN && GetFocus()!=dock && IsChild(dock,GetFocus())) {
                    if (!(m.lParam&(1L<<30))) DispatchMessageW(&m);
                    continue;
                }
                if (m.wParam=='R') { if (!(m.lParam&(1L<<30))) replay(); continue; }
                if (duration && GetFocus()==timeline && (m.wParam==VK_LEFT || m.wParam==VK_RIGHT ||
                    m.wParam==VK_HOME || m.wParam==VK_END || m.wParam==VK_PRIOR || m.wParam==VK_NEXT)) {
                    DispatchMessageW(&m);
                    continue;
                }
                if (m.wParam==VK_LEFT || m.wParam==VK_UP || m.wParam==keys[KEY_PREV]) { browser_step(-1); continue; }
                if (m.wParam==VK_RIGHT || m.wParam==VK_DOWN || m.wParam==keys[KEY_NEXT]) { browser_step(1); continue; }
                if (m.wParam==keys[KEY_SIDEBAR]) { if (!(m.lParam&(1L<<30))) toggle_sidebar(); continue; }
                if (m.wParam==keys[KEY_PLAY]) { if (!(m.lParam&(1L<<30))) play_live(); continue; }
                if (m.wParam==VK_F5) { if (!(m.lParam&(1L<<30))) browser_refresh(); continue; }
            }
            if (m.wParam=='R' && GetKeyState(VK_CONTROL)<0 && GetKeyState(VK_MENU)>=0 && GetKeyState(VK_SHIFT)>=0) {
                if (!(m.lParam&(1L<<30))) browser_refresh();
                continue;
            }
            if (m.wParam == VK_F11 || m.wParam == VK_ESCAPE || m.wParam == VK_SPACE ||
                (m.wParam == 'O' && GetKeyState(VK_CONTROL)<0)) {
                if (m.lParam & (1L<<30)) continue;
                if (m.wParam == VK_F11 || (m.wParam == VK_ESCAPE && fullscreen)) toggle_fullscreen();
                else if (m.wParam == VK_ESCAPE) DestroyWindow(window);
                else if (m.wParam == VK_SPACE) play_live();
                else choose_photo();
                continue;
            }
        }
        if (m.message==WM_SYSKEYDOWN || m.message==WM_SYSKEYUP || m.message==WM_SYSCHAR ||
            !IsDialogMessageW(window,&m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    return 0;
}

__declspec(dllexport) int WINAPI RunViewer(const ViewerUI *controls)
{
    ui=controls;
    GdiStartup gdi = {1,NULL,FALSE,FALSE};
    SetProcessDPIAware();
    int result = 1;
    if (SUCCEEDED(CoInitializeEx(NULL,COINIT_APARTMENTTHREADED))) {
        if (!GdiplusStartup(&gdiplus,&gdi,NULL)) {
            result = run();
            GdiplusShutdown(gdiplus);
        }
        CoUninitialize();
    }
    if (result) MessageBoxW(NULL,L"无法初始化照片灯箱。",app_name,MB_OK|MB_ICONERROR);
    return result;
}
