#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <sddl.h>
#include <oleauto.h>
#include <stdio.h>
#include <wchar.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "schedule.h"
#include "wmp_events.h"
#include "translations.inc"
#define CAP 128
#define PATH_CAP 32768
#define TRAY_MESSAGE (WM_APP+1)
#ifndef CHIMELOOP_SETTINGS_KEY
#define CHIMELOOP_SETTINGS_KEY L"Software\\WanWuoAlarm\\SettingsItems"
#endif
#define KEY CHIMELOOP_SETTINGS_KEY
#ifndef CHIMELOOP_PREFERENCES_KEY
#define CHIMELOOP_PREFERENCES_KEY L"Software\\chimeloop"
#endif
enum { ADD=100, EDIT, DELETE_ITEM, STOP, VOLUME, ABOUT, EXIT_APP, LIST, NAME, START, INTERVAL, PATH_EDIT, BROWSE,
       ABOUT_PRODUCT, ABOUT_DESCRIPTION, LANGUAGE_LABEL, LANGUAGE_PICKER,
       NAME_LABEL, START_LABEL, INTERVAL_LABEL, AUDIO_LABEL };
typedef struct Item { wchar_t name[256], path[PATH_CAP]; SYSTEMTIME start; long long interval, due; unsigned id; int playback_failed; } Item;
static HINSTANCE instance;
static HANDLE activation_event;
static HWND main_window, list, buttons[6], slider;
typedef struct WindowScale { UINT dpi; HFONT font, bold; } WindowScale;
static WindowScale main_scale;
static Item items[CAP];
static unsigned queue[CAP];
static int count, queued, cursor, volume=100, bw, bh, rtl, ticking;
static unsigned next_id=1;
static wchar_t language[LOCALE_NAME_MAX_LENGTH];
static NOTIFYICONDATAW tray;
static UINT taskbar_created;
static IDispatch *player, *controls, *settings;
static ULONGLONG deadline, pause_until;
static WmpEvents *play_events;

static void update_main_language(HWND window);

static int language_index(const wchar_t *tag)
{
    size_t i;
    for(i=0;i<ARRAYSIZE(supported_languages);i++)
        if(!_wcsicmp(tag,supported_languages[i])) return (int)i;
    return -1;
}

static const wchar_t *lookup(const wchar_t *lang, const wchar_t *key)
{
    size_t i;
    for(i=0;i<sizeof(translations)/sizeof(translations[0]);i++)
        if(!_wcsicmp(lang,translations[i].language) && !wcscmp(key,translations[i].key)) return translations[i].value;
    return NULL;
}
static const wchar_t *tr(const wchar_t *key)
{
    wchar_t lang[LOCALE_NAME_MAX_LENGTH], *dash;
    const wchar_t *s=lookup(language,key);
    if(s) return s;
    wcscpy(lang,language);
    while((dash=wcsrchr(lang,L'-'))!=NULL) { *dash=0; if((s=lookup(lang,key))) return s; }
    s=lookup(L"",key); return s?s:key;
}
static void update_reading_direction(void)
{
    DWORD reading=0;
    GetLocaleInfoEx(language,LOCALE_IREADINGLAYOUT|LOCALE_RETURN_NUMBER,(LPWSTR)&reading,sizeof(reading)/sizeof(wchar_t));
    rtl=reading==1;
}
static void language_init(void)
{
    wchar_t saved[LOCALE_NAME_MAX_LENGTH];
    DWORD bytes=sizeof(saved);
    int argc,i; LPWSTR *argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    GetUserDefaultLocaleName(language,LOCALE_NAME_MAX_LENGTH);
    if(RegGetValueW(HKEY_CURRENT_USER,CHIMELOOP_PREFERENCES_KEY,L"Language",RRF_RT_REG_SZ,NULL,saved,&bytes)==ERROR_SUCCESS &&
       language_index(saved)>=0) wcscpy(language,saved);
    for(i=1;i<argc;i++) {
        const wchar_t *arg=argv[i], *value=NULL;
        if(!_wcsicmp(arg,L"--lang") || !_wcsicmp(arg,L"--language") || !_wcsicmp(arg,L"-l")) { if(i+1<argc) value=argv[++i]; }
        else if(!_wcsnicmp(arg,L"--lang=",7)) value=arg+7;
        else if(!_wcsnicmp(arg,L"--language=",11)) value=arg+11;
        else if(!_wcsnicmp(arg,L"/lang:",6)) value=arg+6;
        else if(!_wcsnicmp(arg,L"/language:",10)) value=arg+10;
        if(value && *value && wcslen(value)<LOCALE_NAME_MAX_LENGTH && IsValidLocaleName(value)) { wcscpy(language,value); break; }
    }
    LocalFree(argv);
    update_reading_direction();
}
static HANDLE open_log_in(const wchar_t *directory)
{
    wchar_t path[PATH_CAP];
    static const wchar_t filename[]=L"\\chimeloop.log";
    if(!directory || !*directory || wcslen(directory)+ARRAYSIZE(filename)>ARRAYSIZE(path))
        return INVALID_HANDLE_VALUE;
    wcscpy(path,directory);
    wcscat(path,filename);
    return CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
}
static HANDLE open_log(const wchar_t *exe_directory)
{
    static const wchar_t subdir[]=L"\\chimeloop";
    wchar_t local[PATH_CAP];
    HANDLE file=open_log_in(exe_directory);
    DWORD length;
    if(file!=INVALID_HANDLE_VALUE) return file;
    length=GetEnvironmentVariableW(L"LOCALAPPDATA",local,ARRAYSIZE(local));
    if(!length || length>ARRAYSIZE(local)-ARRAYSIZE(subdir)) return INVALID_HANDLE_VALUE;
    wcscat(local,subdir);
    if(!CreateDirectoryW(local,NULL) && GetLastError()!=ERROR_ALREADY_EXISTS) return INVALID_HANDLE_VALUE;
    return open_log_in(local);
}
static void log_text(const wchar_t *message)
{
    wchar_t path[PATH_CAP],line[2048]; char utf8[8192]; DWORD written; HANDLE file; SYSTEMTIME now; wchar_t *slash;
    DWORD length=GetModuleFileNameW(NULL,path,ARRAYSIZE(path));
    slash=length && length<ARRAYSIZE(path) ? wcsrchr(path,L'\\') : NULL;
    if(slash) *slash=0;
    file=open_log(slash ? path : NULL);
    if(file==INVALID_HANDLE_VALUE) return;
    GetLocalTime(&now);
    _snwprintf(line,2048,L"[%04u-%02u-%02u %02u:%02u:%02u.%03u] %.1800ls\r\n",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond,now.wMilliseconds,message);
    { int n=WideCharToMultiByte(CP_UTF8,0,line,-1,utf8,sizeof(utf8),NULL,NULL);
      if(n>0) WriteFile(file,utf8,(DWORD)n-1,&written,NULL);
      CloseHandle(file); }
}
static void format_message(wchar_t *text,size_t capacity,const wchar_t *key,const wchar_t *a,const wchar_t *b)
{
    size_t n=0;
    const wchar_t *p=tr(key);
    while(*p && n+1<capacity) {
        const wchar_t *v=NULL;
        if(p[0]==L'{' && p[1] && p[2]==L'}') { if(p[1]==L'0') v=a; if(p[1]==L'1') v=b; }
        if(v) { while(*v && n+1<capacity) text[n++]=*v++; p+=3; } else text[n++]=*p++;
    }
    text[n]=0;
}
static void error_message(const wchar_t *key, const wchar_t *a, const wchar_t *b, const wchar_t *title)
{
    wchar_t text[40000];
    format_message(text,ARRAYSIZE(text),key,a,b);
    log_text(text); MessageBoxW(main_window,text,tr(title),MB_OK|MB_ICONWARNING|(rtl?MB_RTLREADING:0));
}
static long long civil(const SYSTEMTIME *s)
{
    FILETIME f; ULARGE_INTEGER u;
    if(!SystemTimeToFileTime(s,&f)) return -1;
    u.LowPart=f.dwLowDateTime; u.HighPart=f.dwHighDateTime; return (long long)(u.QuadPart/10000);
}
static long long time_part(const SYSTEMTIME *s) { return ((s->wHour*60LL+s->wMinute)*60+s->wSecond)*1000+s->wMilliseconds; }
static long long now_ms(void) { SYSTEMTIME s; GetLocalTime(&s); return civil(&s); }
static void reschedule(Item *item, long long now)
{
    chimeloop_due due;
    long long tod=now%CHIMELOOP_DAY_MS;
    if(chimeloop_next_due(tod,time_part(&item->start),item->interval,&due)) item->due=now-tod+due.day_offset*CHIMELOOP_DAY_MS+due.milliseconds;
    else item->due=now-tod+CHIMELOOP_DAY_MS+time_part(&item->start);
}
/* Compare civil time with elapsed time so a rollback during sleep is also
 * detected. Allow for the different resolutions of the two Windows clocks. */
static void observe_clock(long long now,ULONGLONG uptime)
{
    static long long last_local;
    static ULONGLONG last_uptime;
    if(last_local && (now<last_local || (long long)(uptime-last_uptime)>(now-last_local)+1000)) {
        int i;
        for(i=0;i<count;i++) reschedule(&items[i],now);
    }
    last_local=now;
    last_uptime=uptime;
}
static int contains(unsigned id) { int i; for(i=0;i<queued;i++) if(queue[i]==id) return 1; return 0; }
static int compare_items(const void *a,const void *b)
{
    const Item *x=a,*y=b; int active=contains(y->id)-contains(x->id); int cmp;
    if(active) return active;
    cmp=CompareStringEx(language,0,x->name,-1,y->name,-1,NULL,NULL,0);
    if(cmp && cmp!=CSTR_EQUAL) return cmp-CSTR_EQUAL;
    return (x->id>y->id)-(x->id<y->id);
}
static int selected(void) { int i=(int)SendMessageW(list,LB_GETCURSEL,0,0); return i>=0 && i<count?i:-1; }
static void refresh(unsigned select_id)
{
    int i,sel=selected(),target=0; wchar_t text[260];
    if(!select_id && sel>=0) select_id=items[sel].id;
    qsort(items,(size_t)count,sizeof(Item),compare_items);
    SendMessageW(list,WM_SETREDRAW,FALSE,0); SendMessageW(list,LB_RESETCONTENT,0,0);
    for(i=0;i<count;i++) {
        if(items[i].playback_failed)
            _snwprintf(text,ARRAYSIZE(text)-1,L"\x26a0 %ls - %ls",items[i].name,tr(L"PlaybackErrorTitle"));
        else
            _snwprintf(text,ARRAYSIZE(text)-1,L"%ls%ls",contains(items[i].id)?L"\x23f0":L"",items[i].name);
        text[ARRAYSIZE(text)-1]=0;
        SendMessageW(list,LB_ADDSTRING,0,(LPARAM)text);
        if(items[i].id==select_id) target=i;
    }
    if(count) SendMessageW(list,LB_SETCURSEL,target,0);
    SendMessageW(list,WM_SETREDRAW,TRUE,0); InvalidateRect(list,NULL,TRUE);
    EnableWindow(buttons[1],count>0); EnableWindow(buttons[2],count>0); EnableWindow(buttons[3],queued>0);
}
static HRESULT invoke(IDispatch *object,const wchar_t *name,WORD flags,VARIANT *arg,VARIANT *result)
{
    DISPID id,put=DISPID_PROPERTYPUT; DISPPARAMS params={0}; EXCEPINFO exception={0}; HRESULT hr; VARIANT ignored; LPOLESTR method=(LPOLESTR)name;
    if(!object) return E_POINTER;
    hr=IDispatch_GetIDsOfNames(object,&IID_NULL,&method,1,LOCALE_USER_DEFAULT,&id); if(FAILED(hr)) return hr;
    if(arg) { params.rgvarg=arg; params.cArgs=1; }
    if(flags==DISPATCH_PROPERTYPUT) { params.rgdispidNamedArgs=&put; params.cNamedArgs=1; }
    VariantInit(&ignored); if(result) VariantInit(result);
    hr=IDispatch_Invoke(object,id,&IID_NULL,LOCALE_USER_DEFAULT,flags,&params,result?result:&ignored,&exception,NULL);
    SysFreeString(exception.bstrSource); SysFreeString(exception.bstrDescription); SysFreeString(exception.bstrHelpFile); VariantClear(&ignored); return hr;
}
static IDispatch *property_object(IDispatch *object,const wchar_t *key)
{
    VARIANT v; IDispatch *out=NULL;
    if(SUCCEEDED(invoke(object,key,DISPATCH_PROPERTYGET,NULL,&v))) { if(V_VT(&v)==VT_DISPATCH) {out=V_DISPATCH(&v); IDispatch_AddRef(out);} VariantClear(&v); } return out;
}
static HRESULT make_player(IDispatch **out) { CLSID cls; HRESULT hr=CLSIDFromProgID(L"WMPlayer.OCX",&cls); if(FAILED(hr)) return hr; return CoCreateInstance(&cls,NULL,CLSCTX_INPROC_SERVER,&IID_IDispatch,(void **)out); }
static void release_player(void)
{
    /* Disconnect first: stop/close can themselves raise PlayStateChange. */
    wmp_disconnect(play_events);
    play_events=NULL;
    if(controls) { invoke(controls,L"stop",DISPATCH_METHOD,NULL,NULL); IDispatch_Release(controls); controls=NULL; }
    if(settings) { IDispatch_Release(settings); settings=NULL; }
    if(player) { invoke(player,L"close",DISPATCH_METHOD,NULL,NULL); IDispatch_Release(player); player=NULL; }
}
static void set_volume(void) { VARIANT v; VariantInit(&v); V_VT(&v)=VT_I4; V_I4(&v)=volume; if(settings) invoke(settings,L"volume",DISPATCH_PROPERTYPUT,&v,NULL); }
static void stop_all(void) { release_player(); queued=cursor=0; pause_until=0; refresh(0); log_text(L"Playlist stopped and cleared."); }
static int supported(const wchar_t *path) { const wchar_t *e=wcsrchr(path,L'.'); return e && (!_wcsicmp(e,L".wav")||!_wcsicmp(e,L".mp3")||!_wcsicmp(e,L".aac")||!_wcsicmp(e,L".m4a")||!_wcsicmp(e,L".flac")); }
static int enqueue_reminder(Item *item)
{
    if(queued>=CAP || contains(item->id) || !supported(item->path)) return 0;
    queue[queued++]=item->id;
    item->playback_failed=0;
    return 1;
}

static void remove_queued_at(int index)
{
    if(index==cursor && player) {
        release_player();
        pause_until=GetTickCount64()+1000;
    } else if(index<cursor) cursor--;
    queued--;
    memmove(queue+index,queue+index+1,(size_t)(queued-index)*sizeof(queue[0]));
    if(cursor>=queued) cursor=0;
}

static void remove_queued_id(unsigned id)
{
    int i;
    for(i=0;i<queued;i++) {
        if(queue[i]==id) { remove_queued_at(i); return; }
    }
}

static Item *current_reminder(void)
{
    int i;
    if(!queued) return NULL;
    for(i=0;i<count;i++) if(items[i].id==queue[cursor]) return &items[i];
    return NULL;
}

static void apply_sound_edit(const Item *original,Item *edited)
{
    edited->playback_failed=original->playback_failed;
    if(!wcscmp(original->path,edited->path)) return;
    edited->playback_failed=0;
    if(player && queued && queue[cursor]==original->id) {
        release_player();
        pause_until=0;
    }
}

static HRESULT start_playback(const wchar_t *path)
{
    HRESULT hr;
    VARIANT value;
    hr=make_player(&player);
    if(FAILED(hr)) return hr;
    settings=property_object(player,L"settings");
    controls=property_object(player,L"controls");
    if(!settings || !controls) return E_NOINTERFACE;
    hr=wmp_listen(player,&play_events);
    if(FAILED(hr)) return hr;
    VariantInit(&value);
    V_VT(&value)=VT_BOOL;
    V_BOOL(&value)=VARIANT_FALSE;
    hr=invoke(settings,L"enableErrorDialogs",DISPATCH_PROPERTYPUT,&value,NULL);
    if(FAILED(hr)) return hr;
    hr=invoke(settings,L"autoStart",DISPATCH_PROPERTYPUT,&value,NULL);
    if(FAILED(hr)) return hr;
    set_volume();
    V_VT(&value)=VT_BSTR;
    V_BSTR(&value)=SysAllocString(path);
    if(!V_BSTR(&value)) return E_OUTOFMEMORY;
    hr=invoke(player,L"URL",DISPATCH_PROPERTYPUT,&value,NULL);
    VariantClear(&value);
    if(FAILED(hr)) return hr;
    return invoke(controls,L"play",DISPATCH_METHOD,NULL,NULL);
}

static void report_playback_failure(const Item *item)
{
    wchar_t message[40000];
    format_message(message,ARRAYSIZE(message),L"PlaybackFailed",item->path,tr(L"StartPlaybackFailed"));
    log_text(message);
    if(IsIconic(main_window)) {
        NOTIFYICONDATAW notice=tray;
        notice.uFlags=NIF_INFO;
        notice.dwInfoFlags=NIIF_WARNING;
        lstrcpynW(notice.szInfoTitle,tr(L"PlaybackErrorTitle"),ARRAYSIZE(notice.szInfoTitle));
        lstrcpynW(notice.szInfo,message,ARRAYSIZE(notice.szInfo));
        Shell_NotifyIconW(NIM_MODIFY,&notice);
    }
}

static void playback_tick(void)
{
    ULONGLONG now=GetTickCount64();
    WmpState state;
    Item *item;
    if(!queued || now<pause_until) return;
    item=current_reminder();
    if(!item) { remove_queued_at(cursor); return; }
    if(!player) {
        deadline=now+10000;
        if(FAILED(start_playback(item->path))) goto failed;
        log_text(item->path);
    }
    state=wmp_state(play_events);
    if(state==WMP_FAILED || (state==WMP_OPENING && now>=deadline)) goto failed;
    if(state==WMP_FINISHED) {
        release_player();
        cursor=(cursor+1)%queued;
        pause_until=now+1000;
    }
    return;
failed:
    item->playback_failed=1;
    report_playback_failure(item);
    remove_queued_at(cursor);
    pause_until=0;
    refresh(0);
}
static void registry_error(LSTATUS status,const wchar_t *key)
{
    wchar_t message[512]; if(!FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,NULL,(DWORD)status,0,message,512,NULL)) _snwprintf(message,512,L"Windows error %ld",status);
    error_message(key,message,L"",L"ErrorTitle");
}
static LSTATUS read_string(HKEY key,const wchar_t *name,wchar_t *value,DWORD capacity)
{
    DWORD bytes=capacity*sizeof(wchar_t);
    return RegGetValueW(key,NULL,name,RRF_RT_REG_SZ,NULL,value,&bytes);
}

static const wchar_t *const snapshot_names[]={L"Snapshot0",L"Snapshot1"};

static LSTATUS active_snapshot(HKEY root,DWORD *slot)
{
    DWORD bytes=sizeof(*slot);
    LSTATUS status=RegGetValueW(root,NULL,L"ActiveSnapshot",RRF_RT_REG_DWORD,NULL,slot,&bytes);
    if(status==ERROR_SUCCESS && (bytes!=sizeof(*slot) || *slot>=ARRAYSIZE(snapshot_names)))
        return ERROR_INVALID_DATA;
    return status;
}

static LSTATUS read_item(HKEY key,Item *item,int legacy)
{
    BYTE data[16];
    DWORD bytes,type;
    SYSTEMTIME time;
    LSTATUS status;
    memset(item,0,sizeof(*item));
    GetLocalTime(&item->start);
    item->interval=60000;
    status=read_string(key,L"Name",item->name,ARRAYSIZE(item->name));
    if(status!=ERROR_SUCCESS && !(legacy && status==ERROR_FILE_NOT_FOUND)) return status;
    status=read_string(key,L"WavPath",item->path,ARRAYSIZE(item->path));
    if(status!=ERROR_SUCCESS && !(legacy && status==ERROR_FILE_NOT_FOUND)) return status;

    bytes=sizeof(data);
    status=RegQueryValueExW(key,L"StartTime",NULL,&type,data,&bytes);
    if(status==ERROR_SUCCESS && type==REG_BINARY && bytes==sizeof(time)) {
        memcpy(&time,data,sizeof(time));
        if(civil(&time)>=0) item->start=time;
        else if(!legacy) return ERROR_INVALID_DATA;
    } else if(legacy && status==ERROR_SUCCESS && type==REG_QWORD && bytes==8) {
        ULARGE_INTEGER value; uint64_t binary; FILETIME ft;
        memcpy(&binary,data,8);
        value.QuadPart=binary & UINT64_C(0x3fffffffffffffff);
        if(value.QuadPart>=UINT64_C(504911232000000000)) {
            value.QuadPart-=UINT64_C(504911232000000000);
            ft.dwLowDateTime=value.LowPart; ft.dwHighDateTime=value.HighPart;
            if(binary>>63) {
                SYSTEMTIME utc;
                if(FileTimeToSystemTime(&ft,&utc)) SystemTimeToTzSpecificLocalTime(NULL,&utc,&item->start);
            } else FileTimeToSystemTime(&ft,&item->start);
        }
    } else if(!legacy || (status!=ERROR_SUCCESS && status!=ERROR_FILE_NOT_FOUND)) {
        return status==ERROR_SUCCESS ? ERROR_INVALID_DATA : status;
    }

    /* New snapshots store the duration directly, including imported intervals
     * outside the time picker's 24-hour range. */
    if(!legacy) {
        bytes=sizeof(item->interval);
        return RegGetValueW(key,NULL,L"IntervalMilliseconds",RRF_RT_REG_QWORD,NULL,&item->interval,&bytes);
    }
    bytes=sizeof(time);
    status=RegQueryValueExW(key,L"IntervalTime",NULL,&type,(BYTE *)&time,&bytes);
    if(status==ERROR_SUCCESS && type==REG_BINARY && bytes==sizeof(time) && civil(&time)>=0) {
        item->interval=time_part(&time);
    } else {
        long long ticks;
        if(status!=ERROR_SUCCESS && status!=ERROR_FILE_NOT_FOUND) return status;
        bytes=sizeof(ticks);
        status=RegGetValueW(key,NULL,L"IntervalTicks",RRF_RT_REG_QWORD,NULL,&ticks,&bytes);
        if(status==ERROR_SUCCESS) item->interval=ticks/10000;
        else if(status!=ERROR_FILE_NOT_FOUND) return status;
    }
    return ERROR_SUCCESS;
}

static LSTATUS load_items(void)
{
    HKEY root,source,key;
    DWORD slot,limit=CAP,bytes=sizeof(limit),i;
    int legacy;
    long long now=now_ms();
    LSTATUS status=RegOpenKeyExW(HKEY_CURRENT_USER,KEY,0,KEY_READ,&root);
    count=0;
    if(status==ERROR_FILE_NOT_FOUND) return ERROR_SUCCESS;
    if(status!=ERROR_SUCCESS) return status;
    source=root;
    status=active_snapshot(root,&slot);
    legacy=status==ERROR_FILE_NOT_FOUND;
    if(!legacy) {
        if(status==ERROR_SUCCESS) status=RegOpenKeyExW(root,snapshot_names[slot],0,KEY_READ,&source);
        RegCloseKey(root);
        if(status!=ERROR_SUCCESS) return status;
        status=RegGetValueW(source,NULL,L"Count",RRF_RT_REG_DWORD,NULL,&limit,&bytes);
        if(status==ERROR_SUCCESS && (bytes!=sizeof(limit) || limit>CAP)) status=ERROR_INVALID_DATA;
    } else status=ERROR_SUCCESS;
    for(i=0;status==ERROR_SUCCESS && i<limit;i++) {
        wchar_t name[8];
        swprintf(name,ARRAYSIZE(name),L"%04lu",(unsigned long)i);
        status=RegOpenKeyExW(source,name,0,KEY_READ,&key);
        if(legacy && status==ERROR_FILE_NOT_FOUND) { status=ERROR_SUCCESS; break; }
        if(status!=ERROR_SUCCESS) break;
        status=read_item(key,&items[i],legacy);
        RegCloseKey(key);
        if(status!=ERROR_SUCCESS) break;
        items[i].id=next_id++;
        reschedule(&items[i],now);
        count++;
    }
    RegCloseKey(source);
    if(status!=ERROR_SUCCESS) count=0;
    return status;
}

static LSTATUS write_item(HKEY snapshot,DWORD index,const Item *item)
{
    wchar_t name[8];
    HKEY key;
    LSTATUS status;
    swprintf(name,ARRAYSIZE(name),L"%04lu",(unsigned long)index);
    status=RegCreateKeyExW(snapshot,name,0,NULL,0,KEY_SET_VALUE,NULL,&key,NULL);
    if(status!=ERROR_SUCCESS) return status;
    status=RegSetValueExW(key,L"Name",0,REG_SZ,(const BYTE *)item->name,(DWORD)((wcslen(item->name)+1)*sizeof(wchar_t)));
    if(!status) status=RegSetValueExW(key,L"WavPath",0,REG_SZ,(const BYTE *)item->path,(DWORD)((wcslen(item->path)+1)*sizeof(wchar_t)));
    if(!status) status=RegSetValueExW(key,L"StartTime",0,REG_BINARY,(const BYTE *)&item->start,sizeof(item->start));
    if(!status) status=RegSetValueExW(key,L"IntervalMilliseconds",0,REG_QWORD,(const BYTE *)&item->interval,sizeof(item->interval));
    RegCloseKey(key);
    return status;
}

/* Save the proposed add (index == count), edit, or delete (replacement ==
 * NULL) before changing the live list. Only the final DWORD selects the new
 * generation, so an interrupted write leaves the previous one readable. */
static LSTATUS save_change(int index,const Item *replacement)
{
    HKEY root,snapshot;
    DWORD slot=0,written=0;
    int i;
    LSTATUS status;
    if(index<0 || index>count || (index==count && (!replacement || count>=CAP))) return ERROR_INVALID_PARAMETER;
    status=RegCreateKeyExW(HKEY_CURRENT_USER,KEY,0,NULL,0,KEY_READ|KEY_WRITE|DELETE,NULL,&root,NULL);
    if(status!=ERROR_SUCCESS) return status;
    status=active_snapshot(root,&slot);
    if(status==ERROR_SUCCESS) slot^=1;
    else if(status==ERROR_FILE_NOT_FOUND) { slot=0; status=ERROR_SUCCESS; }
    if(status==ERROR_SUCCESS) {
        status=RegDeleteTreeW(root,snapshot_names[slot]);
        if(status==ERROR_FILE_NOT_FOUND) status=ERROR_SUCCESS;
    }
    if(status==ERROR_SUCCESS) status=RegCreateKeyExW(root,snapshot_names[slot],0,NULL,0,KEY_WRITE,NULL,&snapshot,NULL);
    if(status==ERROR_SUCCESS) {
        for(i=0;i<count && status==ERROR_SUCCESS;i++) {
            const Item *item=(i==index) ? replacement : &items[i];
            if(item) status=write_item(snapshot,written++,item);
        }
        if(status==ERROR_SUCCESS && index==count && replacement) status=write_item(snapshot,written++,replacement);
        if(status==ERROR_SUCCESS) status=RegSetValueExW(snapshot,L"Count",0,REG_DWORD,(const BYTE *)&written,sizeof(written));
        RegCloseKey(snapshot);
        if(status==ERROR_SUCCESS) status=RegSetValueExW(root,L"ActiveSnapshot",0,REG_DWORD,(const BYTE *)&slot,sizeof(slot));
    }
    RegCloseKey(root);
    return status;
}
/* Resolve per-monitor APIs at runtime so system-DPI-aware Windows versions
 * can still start the same executable. Layout coordinates below are at 96 DPI. */
static UINT system_dpi(void)
{
    HDC dc=GetDC(NULL);
    int dpi=GetDeviceCaps(dc,LOGPIXELSY);
    ReleaseDC(NULL,dc);
    return dpi>0 ? (UINT)dpi : 96;
}

static UINT window_dpi(HWND window)
{
    typedef UINT (WINAPI *GetDpi)(HWND);
    GetDpi get_dpi=(GetDpi)(void *)GetProcAddress(GetModuleHandleW(L"user32"),"GetDpiForWindow");
    UINT dpi=get_dpi ? get_dpi(window) : 0;
    return dpi ? dpi : system_dpi();
}

static int pixels(int units,UINT dpi)
{
    return MulDiv(units,(int)dpi,96);
}

static void adjust_frame(RECT *bounds,DWORD style,DWORD ex,UINT dpi)
{
    typedef BOOL (WINAPI *AdjustFrame)(LPRECT,DWORD,BOOL,DWORD,UINT);
    AdjustFrame adjust=(AdjustFrame)(void *)GetProcAddress(GetModuleHandleW(L"user32"),"AdjustWindowRectExForDpi");
    if(!adjust || !adjust(bounds,style,FALSE,ex,dpi))
        AdjustWindowRectEx(bounds,style,FALSE,ex);
}

static void set_suggested_bounds(HWND window,const RECT *r)
{
    SetWindowPos(window,NULL,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);
}

static void free_fonts(WindowScale *scale)
{
    if(scale->font) DeleteObject(scale->font);
    if(scale->bold) DeleteObject(scale->bold);
    scale->font=scale->bold=NULL;
}

static void update_fonts(HWND window,WindowScale *scale,UINT dpi)
{
    typedef BOOL (WINAPI *GetParameters)(UINT,UINT,PVOID,UINT,UINT);
    GetParameters get_parameters=(GetParameters)(void *)GetProcAddress(GetModuleHandleW(L"user32"),"SystemParametersInfoForDpi");
    NONCLIENTMETRICSW metrics={0};
    HFONT normal,bold=NULL;
    HWND child;
    scale->dpi=dpi;
    metrics.cbSize=sizeof(metrics);
    if(!get_parameters || !get_parameters(SPI_GETNONCLIENTMETRICS,sizeof(metrics),&metrics,0,dpi)) {
        if(!SystemParametersInfoW(SPI_GETNONCLIENTMETRICS,sizeof(metrics),&metrics,0)) return;
        metrics.lfMessageFont.lfHeight=MulDiv(metrics.lfMessageFont.lfHeight,dpi,system_dpi());
    }
    normal=CreateFontIndirectW(&metrics.lfMessageFont);
    if(!normal) return;
    if(GetDlgItem(window,ABOUT_PRODUCT)) {
        metrics.lfMessageFont.lfWeight=FW_BOLD;
        bold=CreateFontIndirectW(&metrics.lfMessageFont);
    }
    for(child=GetWindow(window,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)) {
        HFONT chosen=bold && GetDlgCtrlID(child)==ABOUT_PRODUCT ? bold : normal;
        SendMessageW(child,WM_SETFONT,(WPARAM)chosen,TRUE);
    }
    free_fonts(scale);
    scale->font=normal;
    scale->bold=bold;
}

static HWND control(HWND parent,const wchar_t *cls,const wchar_t *text,DWORD style,int id)
{
    return CreateWindowExW(0,cls,text,WS_CHILD|WS_VISIBLE|style,0,0,0,0,parent,(HMENU)(INT_PTR)id,instance,NULL);
}

typedef struct Dialog { Item *item; int done,result,about; HWND name,start,interval,path; WindowScale scale; } Dialog;
typedef struct ControlLayout { int id,x,y,width,height; } ControlLayout;

static int caption_width(HDC dc,const wchar_t *key)
{
    const wchar_t *caption=tr(key);
    SIZE size={0};
    GetTextExtentPoint32W(dc,caption,(int)wcslen(caption),&size);
    return size.cx;
}

static void layout_editor(HWND window,const WindowScale *scale)
{
    static const struct { int id; const wchar_t *key; int y; } labels[]={
        {NAME_LABEL,L"NameLabel",18}, {START_LABEL,L"StartTimeLabel",55},
        {INTERVAL_LABEL,L"IntervalLabel",92}, {AUDIO_LABEL,L"AudioFileLabel",129}
    };
    UINT dpi=scale->dpi;
    HDC dc=GetDC(window);
    HGDIOBJ previous=SelectObject(dc,scale->font);
    int label_width=pixels(82,dpi),button_padding=pixels(18,dpi);
    int browse_width=max(pixels(64,dpi),caption_width(dc,L"BrowseButton")+button_padding);
    int ok_width=max(pixels(72,dpi),caption_width(dc,L"OkButton")+button_padding);
    int cancel_width=max(pixels(72,dpi),caption_width(dc,L"CancelButton")+button_padding);
    int margin=pixels(14,dpi),field_x,width,field_width,browse_x,action_x;
    RECT client;
    size_t i;
    for(i=0;i<ARRAYSIZE(labels);i++) {
        int measured=caption_width(dc,labels[i].key)+pixels(6,dpi);
        if(label_width<measured) label_width=measured;
    }
    SelectObject(dc,previous);
    ReleaseDC(window,dc);

    field_x=margin+label_width;
    width=max(field_x+pixels(264,dpi),3*margin+ok_width+cancel_width);
    width=max(width,field_x+pixels(136,dpi)+browse_width);
    GetClientRect(window,&client);
    if(width>client.right) {
        RECT outer;
        int extra=width-client.right;
        GetWindowRect(window,&outer);
        SetWindowPos(window,NULL,outer.left-extra/2,outer.top,outer.right-outer.left+extra,
                     outer.bottom-outer.top,SWP_NOZORDER|SWP_NOACTIVATE);
    } else width=client.right;

    field_width=width-field_x-pixels(34,dpi);
    browse_x=width-pixels(20,dpi)-browse_width;
    action_x=(width-ok_width-margin-cancel_width)/2;
    for(i=0;i<ARRAYSIZE(labels);i++)
        MoveWindow(GetDlgItem(window,labels[i].id),margin,pixels(labels[i].y,dpi),label_width,pixels(24,dpi),TRUE);
    MoveWindow(GetDlgItem(window,NAME),field_x,pixels(14,dpi),field_width,pixels(24,dpi),TRUE);
    MoveWindow(GetDlgItem(window,START),field_x,pixels(51,dpi),field_width,pixels(24,dpi),TRUE);
    MoveWindow(GetDlgItem(window,INTERVAL),field_x,pixels(88,dpi),field_width,pixels(24,dpi),TRUE);
    MoveWindow(GetDlgItem(window,PATH_EDIT),field_x,pixels(125,dpi),browse_x-field_x-pixels(6,dpi),pixels(24,dpi),TRUE);
    MoveWindow(GetDlgItem(window,BROWSE),browse_x,pixels(124,dpi),browse_width,pixels(27,dpi),TRUE);
    MoveWindow(GetDlgItem(window,IDOK),action_x,pixels(170,dpi),ok_width,pixels(28,dpi),TRUE);
    MoveWindow(GetDlgItem(window,IDCANCEL),action_x+ok_width+margin,pixels(170,dpi),cancel_width,pixels(28,dpi),TRUE);
}

static void layout_dialog(HWND window,Dialog *d)
{
    static const ControlLayout about[]={
        {ABOUT_PRODUCT,18,18,344,20}, {ABOUT_DESCRIPTION,18,45,344,64},
        {LANGUAGE_LABEL,18,112,344,20}, {LANGUAGE_PICKER,18,134,344,240},
        {IDOK,154,174,72,28}
    };
    UINT dpi=d->scale.dpi;
    size_t i;
    if(!d->about) { layout_editor(window,&d->scale); return; }
    for(i=0;i<ARRAYSIZE(about);i++) {
        const ControlLayout *c=&about[i];
        MoveWindow(GetDlgItem(window,c->id),pixels(c->x,dpi),pixels(c->y,dpi),
                   pixels(c->width,dpi),pixels(c->height,dpi),TRUE);
    }
}
static void fill_language_picker(HWND picker)
{
    wchar_t tag[LOCALE_NAME_MAX_LENGTH], *dash;
    int selected_language;
    size_t i;
    wcscpy(tag,language);
    while((selected_language=language_index(tag))<0) {
        dash=wcsrchr(tag,L'-');
        if(!dash) { selected_language=language_index(L"en"); break; }
        *dash=0;
    }
    for(i=0;i<ARRAYSIZE(supported_languages);i++) {
        const wchar_t *code=supported_languages[i];
        wchar_t name[256], entry[256+LOCALE_NAME_MAX_LENGTH+4];
        LRESULT index;
        if(GetLocaleInfoEx(code,LOCALE_SNATIVEDISPLAYNAME,name,ARRAYSIZE(name)))
            swprintf(entry,ARRAYSIZE(entry),L"%ls (%ls)",name,code);
        else wcscpy(entry,code);
        index=SendMessageW(picker,CB_ADDSTRING,0,(LPARAM)entry);
        if(index<0) continue;
        SendMessageW(picker,CB_SETITEMDATA,index,(LPARAM)i);
        if((int)i==selected_language) SendMessageW(picker,CB_SETCURSEL,index,0);
    }
}

static BOOL CALLBACK set_window_direction(HWND window,LPARAM unused)
{
    LONG_PTR style=GetWindowLongPtrW(window,GWL_EXSTYLE);
    LONG_PTR desired=rtl ? style|WS_EX_LAYOUTRTL : style&~(LONG_PTR)WS_EX_LAYOUTRTL;
    (void)unused;
    if(style!=desired) {
        SetWindowLongPtrW(window,GWL_EXSTYLE,desired);
        SetWindowPos(window,NULL,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
    return TRUE;
}

static void change_language(HWND dialog,HWND picker)
{
    LRESULT selected_item=SendMessageW(picker,CB_GETCURSEL,0,0);
    LRESULT index=SendMessageW(picker,CB_GETITEMDATA,selected_item,0);
    int old_rtl=rtl;
    LSTATUS status;
    if(index<0 || (size_t)index>=ARRAYSIZE(supported_languages)) return;
    if(!_wcsicmp(language,supported_languages[index])) return;
    wcscpy(language,supported_languages[index]);
    update_reading_direction();
    if(old_rtl!=rtl) {
        COMBOBOXINFO info={0};
        set_window_direction(main_window,0);
        EnumChildWindows(main_window,set_window_direction,0);
        set_window_direction(dialog,0);
        EnumChildWindows(dialog,set_window_direction,0);
        info.cbSize=sizeof(info);
        if(GetComboBoxInfo(picker,&info)) set_window_direction(info.hwndList,0);
    }
    update_main_language(main_window);
    refresh(0);
    SetWindowTextW(dialog,tr(L"AboutDialogTitle"));
    SetDlgItemTextW(dialog,ABOUT_PRODUCT,tr(L"AboutProduct"));
    SetDlgItemTextW(dialog,ABOUT_DESCRIPTION,tr(L"AboutDescription"));
    SetDlgItemTextW(dialog,LANGUAGE_LABEL,tr(L"LanguageLabel"));
    SetDlgItemTextW(dialog,IDOK,tr(L"OkButton"));
    RedrawWindow(main_window,NULL,NULL,RDW_INVALIDATE|RDW_FRAME|RDW_ALLCHILDREN);
    RedrawWindow(dialog,NULL,NULL,RDW_INVALIDATE|RDW_FRAME|RDW_ALLCHILDREN);
    status=RegSetKeyValueW(HKEY_CURRENT_USER,CHIMELOOP_PREFERENCES_KEY,L"Language",REG_SZ,language,(DWORD)((wcslen(language)+1)*sizeof(wchar_t)));
    if(status!=ERROR_SUCCESS) log_text(L"Could not save the interface language.");
}

static int validate_editor_audio(HWND window,const wchar_t *path)
{
    if(supported(path)) return 1;
    MessageBoxW(window,tr(L"UnsupportedAudioFile"),tr(L"WarningTitle"),MB_OK|MB_ICONWARNING|(rtl?MB_RTLREADING:0));
    return 0;
}

static LRESULT CALLBACK dialog_proc(HWND window,UINT message,WPARAM wp,LPARAM lp)
{
    Dialog *d=(Dialog*)GetWindowLongPtrW(window,GWLP_USERDATA);
    if(message==WM_CREATE) {
        SYSTEMTIME st; d=((CREATESTRUCTW*)lp)->lpCreateParams; SetWindowLongPtrW(window,GWLP_USERDATA,(LONG_PTR)d);
        if(d->about) {
            HWND picker;
            control(window,L"STATIC",tr(L"AboutProduct"),0,ABOUT_PRODUCT);
            control(window,L"STATIC",tr(L"AboutDescription"),0,ABOUT_DESCRIPTION);
            control(window,L"STATIC",tr(L"LanguageLabel"),0,LANGUAGE_LABEL);
            picker=control(window,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP,LANGUAGE_PICKER);
            fill_language_picker(picker);
            control(window,L"BUTTON",tr(L"OkButton"),WS_TABSTOP|BS_DEFPUSHBUTTON,IDOK);
        } else {
            control(window,L"STATIC",tr(L"NameLabel"),0,NAME_LABEL);
            d->name=control(window,L"EDIT",d->item->name,WS_BORDER|WS_TABSTOP|ES_AUTOHSCROLL,NAME); SendMessageW(d->name,EM_SETLIMITTEXT,16,0);
            control(window,L"STATIC",tr(L"StartTimeLabel"),0,START_LABEL);
            d->start=control(window,DATETIMEPICK_CLASSW,L"",WS_TABSTOP|DTS_UPDOWN|DTS_TIMEFORMAT,START);
            GetLocalTime(&st); st.wHour=d->item->start.wHour; st.wMinute=d->item->start.wMinute; st.wSecond=d->item->start.wSecond; st.wMilliseconds=d->item->start.wMilliseconds;
            SendMessageW(d->start,DTM_SETFORMATW,0,(LPARAM)L"HH:mm:ss"); SendMessageW(d->start,DTM_SETSYSTEMTIME,GDT_VALID,(LPARAM)&st);
            control(window,L"STATIC",tr(L"IntervalLabel"),0,INTERVAL_LABEL);
            d->interval=control(window,DATETIMEPICK_CLASSW,L"",WS_TABSTOP|DTS_UPDOWN|DTS_TIMEFORMAT,INTERVAL);
            GetLocalTime(&st); st.wHour=(WORD)(d->item->interval/3600000); st.wMinute=(WORD)(d->item->interval/60000%60); st.wSecond=(WORD)(d->item->interval/1000%60); st.wMilliseconds=(WORD)(d->item->interval%1000);
            SendMessageW(d->interval,DTM_SETFORMATW,0,(LPARAM)L"HH:mm:ss"); SendMessageW(d->interval,DTM_SETSYSTEMTIME,GDT_VALID,(LPARAM)&st);
            control(window,L"STATIC",tr(L"AudioFileLabel"),0,AUDIO_LABEL);
            d->path=control(window,L"EDIT",d->item->path,WS_BORDER|WS_TABSTOP|ES_READONLY|ES_AUTOHSCROLL,PATH_EDIT);
            control(window,L"BUTTON",tr(L"BrowseButton"),WS_TABSTOP,BROWSE);
            control(window,L"BUTTON",tr(L"OkButton"),WS_TABSTOP|BS_DEFPUSHBUTTON,IDOK);
            control(window,L"BUTTON",tr(L"CancelButton"),WS_TABSTOP,IDCANCEL);
            EnableWindow(GetDlgItem(window,IDOK),d->item->path[0]!=0);
        }
        update_fonts(window,&d->scale,window_dpi(window));
        layout_dialog(window,d);
        return 0;
    }
    if(message==WM_DPICHANGED && d) {
        update_fonts(window,&d->scale,HIWORD(wp));
        set_suggested_bounds(window,(const RECT *)lp);
        layout_dialog(window,d);
        return 0;
    }
    if(message==WM_NCDESTROY && d) free_fonts(&d->scale);
    if(message==DM_GETDEFID) return MAKELRESULT(IDOK,DC_HASDEFID);
    if(message==WM_CLOSE) { d->done=1; return 0; }
    if(message==WM_COMMAND && d) {
        if(LOWORD(wp)==LANGUAGE_PICKER && HIWORD(wp)==CBN_SELCHANGE) {
            change_language(window,(HWND)lp);
            return 0;
        }
        if(LOWORD(wp)==IDCANCEL) {d->done=1;return 0;}
        if(LOWORD(wp)==IDOK && IsWindowEnabled(GetDlgItem(window,IDOK))) {
            if(!d->about) { SYSTEMTIME st; wchar_t path[PATH_CAP];
                GetWindowTextW(d->path,path,PATH_CAP);
                if(!validate_editor_audio(window,path)) return 0;
                wcscpy(d->item->path,path); GetWindowTextW(d->name,d->item->name,256);
                SendMessageW(d->start,DTM_GETSYSTEMTIME,0,(LPARAM)&st); d->item->start.wHour=st.wHour;d->item->start.wMinute=st.wMinute;d->item->start.wSecond=st.wSecond;d->item->start.wMilliseconds=st.wMilliseconds;
                SendMessageW(d->interval,DTM_GETSYSTEMTIME,0,(LPARAM)&st); d->item->interval=time_part(&st); }
            d->result=d->done=1;return 0;
        }
        if(LOWORD(wp)==BROWSE) {
            OPENFILENAMEW ofn={0}; wchar_t path[PATH_CAP],filter[1024]; size_t i;
            GetWindowTextW(d->path,path,PATH_CAP); wcsncpy(filter,tr(L"AudioFileFilter"),1022); filter[1022]=0;
            for(i=0;filter[i];i++) { if(filter[i]==L'|') filter[i]=0; }
            filter[i+1]=0;
            ofn.lStructSize=sizeof(ofn);ofn.hwndOwner=window;ofn.lpstrFilter=filter;ofn.lpstrFile=path;ofn.nMaxFile=PATH_CAP;ofn.lpstrDefExt=L"m4a";ofn.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_EXPLORER;
            if(GetOpenFileNameW(&ofn) && validate_editor_audio(window,path)) {
                SetWindowTextW(d->path,path);
                EnableWindow(GetDlgItem(window,IDOK),TRUE);
            }
            return 0;
        }
    }
    return DefWindowProcW(window,message,wp,lp);
}
static RECT dialog_bounds(int about,DWORD style,DWORD ex,UINT dpi)
{
    RECT parent,bounds={0,0,pixels(about?380:360,dpi),pixels(about?220:210,dpi)};
    adjust_frame(&bounds,style,ex,dpi);
    GetWindowRect(main_window,&parent);
    OffsetRect(&bounds,(parent.left+parent.right-bounds.left-bounds.right)/2,
               (parent.top+parent.bottom-bounds.top-bounds.bottom)/2);
    return bounds;
}
static int show_dialog(Item *item,const wchar_t *title)
{
    Dialog d={0}; HWND window; MSG msg;
    DWORD style=WS_CAPTION|WS_SYSMENU|WS_POPUP,ex=WS_EX_DLGMODALFRAME|(rtl?WS_EX_LAYOUTRTL:0);
    RECT bounds;
    d.item=item; d.about=item==NULL;
    bounds=dialog_bounds(d.about,style,ex,main_scale.dpi);
    window=CreateWindowExW(ex,L"ChimeloopDialog",tr(title),style,bounds.left,bounds.top,
                           bounds.right-bounds.left,bounds.bottom-bounds.top,main_window,NULL,instance,&d);
    if(!window) return 0;
    if(d.scale.dpi!=main_scale.dpi) {
        bounds=dialog_bounds(d.about,style,ex,d.scale.dpi);
        set_suggested_bounds(window,&bounds);
        layout_dialog(window,&d);
    }
    EnableWindow(main_window,FALSE); ShowWindow(window,SW_SHOW); SetFocus(d.about?GetDlgItem(window,IDOK):d.name);
    while(!d.done && IsWindow(window)) {
        BOOL result=GetMessageW(&msg,NULL,0,0);
        if(result<=0) {
            if(result==0) PostQuitMessage((int)msg.wParam);
            break;
        }
        if(!IsDialogMessageW(window,&msg)) {TranslateMessage(&msg);DispatchMessageW(&msg);}
    }
    if(IsWindow(main_window)) EnableWindow(main_window,TRUE);
    if(IsWindow(window)) DestroyWindow(window);
    if(IsWindow(main_window)) SetActiveWindow(main_window);
    return d.result;
}
static void edit_item(int add)
{
    int index=selected(),i; Item *copy; unsigned id;
    LSTATUS status;
    if(add && count>=CAP) {error_message(L"ListFullMessage",L"",L"",L"WarningTitle");return;}
    if(!add && index<0) return;
    copy=calloc(1,sizeof(*copy)); if(!copy) return;
    if(add) { wcscpy(copy->name,tr(L"DefaultItemName")); copy->start.wYear=2026;copy->start.wMonth=4;copy->start.wDay=26;copy->start.wHour=9;copy->interval=60000; }
    else *copy=items[index];
    if(show_dialog(copy,add?L"AddDialogTitle":L"ModifyDialogTitle")) {
        if(add) index=count;
        else {
            for(i=0;i<count && items[i].id!=copy->id;i++) {}
            if(i==count) { free(copy); return; }
            index=i;
        }
        status=save_change(index,copy);
        if(status!=ERROR_SUCCESS) { free(copy); registry_error(status,L"SaveSettingsFailed"); return; }
        if(add) { copy->id=next_id++; count++; }
        else apply_sound_edit(&items[index],copy);
        reschedule(copy,now_ms()); items[index]=*copy; id=copy->id; refresh(id); log_text(add?L"Added reminder.":L"Modified reminder.");
    } free(copy);
}
static void layout(HWND window)
{
    RECT r;
    int margin=pixels(10,main_scale.dpi),gap=pixels(2,main_scale.dpi);
    int x,y,i;
    GetClientRect(window,&r);
    x=r.right-margin-bw;
    MoveWindow(list,margin,margin,max(0,x-2*margin),max(0,r.bottom-2*margin),TRUE);
    y=margin;
    for(i=0;i<4;i++) { MoveWindow(buttons[i],x,y,bw,bh,TRUE); y+=bh+gap; }
    MoveWindow(slider,x,y,bw,bh,TRUE);
    MoveWindow(buttons[5],x,r.bottom-margin-bh,bw,bh,TRUE);
    MoveWindow(buttons[4],x,r.bottom-margin-gap-2*bh,bw,bh,TRUE);
}
static void update_main_language(HWND window)
{
    static const wchar_t *const keys[]={L"MainAddButton",L"MainModifyButton",L"MainDeleteButton",L"MainStopButton",L"MainAboutButton",L"MainExitButton"};
    HDC dc=GetDC(window);
    HGDIOBJ previous=SelectObject(dc,main_scale.font);
    int padding=pixels(22,main_scale.dpi);
    SIZE size;
    size_t i;
    GetTextExtentPoint32W(dc,L"xxxxxxxxx/vDelete(&D)",20,&size);
    bw=size.cx+padding;
    bh=size.cy+pixels(12,main_scale.dpi);
    for(i=0;i<ARRAYSIZE(keys);i++) {
        const wchar_t *caption=tr(keys[i]);
        SetWindowTextW(buttons[i],caption);
        GetTextExtentPoint32W(dc,caption,(int)wcslen(caption),&size);
        if(size.cx+padding>bw) bw=size.cx+padding;
    }
    SelectObject(dc,previous);
    ReleaseDC(window,dc);
    SetWindowTextW(window,tr(L"AppName"));
    lstrcpynW(tray.szTip,tr(L"AppName"),ARRAYSIZE(tray.szTip));
    if(IsIconic(window)) Shell_NotifyIconW(NIM_MODIFY,&tray);
    layout(window);
}
/* The user SID scopes the event to one account across login sessions. Holding
 * its first handle reserves the scheduler before the UI or registry is opened.
 * A second launch can signal even while the first window is still starting. */
static DWORD claim_instance(const wchar_t *application,HANDLE *owner)
{
    struct { TOKEN_USER user; BYTE sid[SECURITY_MAX_SID_SIZE]; } token_info;
    HANDLE token,event;
    DWORD size,status;
    wchar_t *sid=NULL,name[256];
    *owner=NULL;
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token)) return GetLastError();
    status=GetTokenInformation(token,TokenUser,&token_info,sizeof(token_info),&size)
        ? ERROR_SUCCESS : GetLastError();
    CloseHandle(token);
    if(status!=ERROR_SUCCESS) return status;
    if(!ConvertSidToStringSidW(token_info.user.User.Sid,&sid)) return GetLastError();
    swprintf(name,ARRAYSIZE(name),L"Global\\%ls-%ls",application,sid);
    LocalFree(sid);
    SetLastError(ERROR_SUCCESS);
    event=CreateEventExW(NULL,name,0,EVENT_MODIFY_STATE|SYNCHRONIZE);
    if(!event) return GetLastError();
    if(GetLastError()==ERROR_ALREADY_EXISTS) {
        status=SetEvent(event) ? ERROR_SUCCESS : GetLastError();
        CloseHandle(event);
        return status;
    }
    *owner=event;
    return ERROR_SUCCESS;
}

static void restore(void)
{
    HWND popup;
    Shell_NotifyIconW(NIM_DELETE,&tray);
    if(IsIconic(main_window) || !IsWindowVisible(main_window)) ShowWindow(main_window,SW_RESTORE);
    popup=GetLastActivePopup(main_window);
    SetForegroundWindow(IsWindowVisible(popup) ? popup : main_window);
}
static LRESULT CALLBACK main_proc(HWND window,UINT message,WPARAM wp,LPARAM lp)
{
    int i;
    if(message==WM_TIMER && activation_event && WaitForSingleObject(activation_event,0)==WAIT_OBJECT_0) restore();
    if(message==taskbar_created && taskbar_created) {if(!IsWindowVisible(window)) Shell_NotifyIconW(NIM_ADD,&tray);return 0;}
    switch(message) {
    case WM_CREATE: {
        int ids[]={ADD,EDIT,DELETE_ITEM,STOP,ABOUT,EXIT_APP};
        main_window=window;
        list=control(window,L"LISTBOX",L"",WS_BORDER|WS_VSCROLL|WS_TABSTOP|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,LIST);
        for(i=0;i<6;i++) buttons[i]=control(window,L"BUTTON",L"",WS_TABSTOP,ids[i]);
        slider=control(window,TRACKBAR_CLASSW,L"",WS_TABSTOP|TBS_NOTICKS,VOLUME);SendMessageW(slider,TBM_SETRANGE,TRUE,MAKELPARAM(0,100));SendMessageW(slider,TBM_SETPOS,TRUE,100);
        tray.cbSize=sizeof(tray);tray.hWnd=window;tray.uID=1;tray.uFlags=NIF_ICON|NIF_TIP|NIF_MESSAGE;tray.uCallbackMessage=TRAY_MESSAGE;tray.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));
        update_fonts(window,&main_scale,window_dpi(window));
        update_main_language(window);
        {
            LSTATUS status=load_items();
            if(status!=ERROR_SUCCESS) { registry_error(status,L"LoadSettingsFailed"); return -1; }
        }
        refresh(0);observe_clock(now_ms(),GetTickCount64());SetTimer(window,1,100,NULL);return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *limits=(MINMAXINFO *)lp;
        UINT dpi=main_scale.dpi ? main_scale.dpi : window_dpi(window);
        RECT minimum={0,0,pixels(244,dpi),bh*9};
        adjust_frame(&minimum,WS_OVERLAPPEDWINDOW,(DWORD)GetWindowLongPtrW(window,GWL_EXSTYLE),dpi);
        limits->ptMinTrackSize.x=minimum.right-minimum.left;
        limits->ptMinTrackSize.y=minimum.bottom-minimum.top;
        return 0;
    }
    case WM_DPICHANGED:
        update_fonts(window,&main_scale,HIWORD(wp));
        update_main_language(window);
        set_suggested_bounds(window,(const RECT *)lp);
        return 0;
    case WM_NCDESTROY:free_fonts(&main_scale);break;
    case WM_SIZE: if(wp==SIZE_MINIMIZED) {if(Shell_NotifyIconW(NIM_ADD,&tray))ShowWindow(window,SW_HIDE);}else layout(window);return 0;
    case WM_HSCROLL: volume=(int)SendMessageW(slider,TBM_GETPOS,0,0);set_volume();return 0;
    case WM_COMMAND:
        switch(LOWORD(wp)) {
        case ADD:edit_item(1);break;
        case EDIT:edit_item(0);break;
        case LIST:if(HIWORD(wp)==LBN_DBLCLK)edit_item(0);break;
        case DELETE_ITEM: {
            int index=selected();if(index>=0){unsigned id=items[index].id;
                LSTATUS status=save_change(index,NULL);
                if(status!=ERROR_SUCCESS) { registry_error(status,L"SaveSettingsFailed"); break; }
                remove_queued_id(id);
                memmove(items+index,items+index+1,(size_t)(count-index-1)*sizeof(Item));count--;refresh(0);}break;
        }
        case STOP:stop_all();break;
        case ABOUT:show_dialog(NULL,L"AboutDialogTitle");break;
        case EXIT_APP:SendMessageW(window,WM_CLOSE,0,0);break;
        }return 0;
    case WM_TIMER:
        if(!ticking){long long now=now_ms();int changed=0;ticking=1;
            observe_clock(now,GetTickCount64());
            for(i=0;i<count;i++)if(items[i].due<=now){if(enqueue_reminder(&items[i])) changed=1;reschedule(&items[i],now);}
            if(changed) refresh(0);
            playback_tick(); ticking=0;}return 0;
    case TRAY_MESSAGE:
        if(lp==WM_LBUTTONUP||lp==WM_LBUTTONDBLCLK)restore();
        if(lp==WM_RBUTTONUP){HMENU menu=CreatePopupMenu();POINT p;UINT command;AppendMenuW(menu,MF_STRING,1,tr(L"TrayShow"));AppendMenuW(menu,MF_SEPARATOR,0,NULL);AppendMenuW(menu,MF_STRING,2,tr(L"TrayExit"));GetCursorPos(&p);SetForegroundWindow(window);command=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON|(rtl?TPM_LAYOUTRTL:0),p.x,p.y,0,window,NULL);DestroyMenu(menu);if(command==1)restore();if(command==2)SendMessageW(window,WM_CLOSE,0,0);PostMessageW(window,WM_NULL,0,0);}return 0;
    case WM_CLOSE:DestroyWindow(window);return 0;
    case WM_DESTROY:KillTimer(window,1);Shell_NotifyIconW(NIM_DELETE,&tray);release_player();PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(window,message,wp,lp);
}
int WINAPI wWinMain(HINSTANCE inst,HINSTANCE previous,LPWSTR command,int show)
{
    WNDCLASSW wc={0}; INITCOMMONCONTROLSEX common={sizeof(common),ICC_WIN95_CLASSES|ICC_DATE_CLASSES}; int width,height;UINT dpi;MSG msg;HRESULT hr;IDispatch *probe=NULL;ACCEL accel[6];HACCEL shortcuts;int i;const WORD ids[]={ADD,EDIT,DELETE_ITEM,STOP,ABOUT,EXIT_APP};const WORD keys[]={L'A',L'M',L'D',L'S',L'O',L'Q'};
    DWORD status;
    (void)previous;(void)command;instance=inst;
    status=claim_instance(L"chimeloop", &activation_event);
    if(status!=ERROR_SUCCESS) {
        wchar_t detail[512];
        language_init();
        if(!FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,NULL,status,0,detail,ARRAYSIZE(detail),NULL))
            swprintf(detail,ARRAYSIZE(detail),L"Windows error %lu",(unsigned long)status);
        MessageBoxW(NULL,detail,tr(L"ErrorTitle"),MB_OK|MB_ICONWARNING);
        return 1;
    }
    if(!activation_event) return 0;
    language_init();hr=CoInitializeEx(NULL,COINIT_APARTMENTTHREADED);
    if(FAILED(hr)){CloseHandle(activation_event);return 1;}
    if(FAILED(make_player(&probe))){error_message(L"WindowsMediaPlayerUnavailable",L"",L"",L"AppName");CoUninitialize();CloseHandle(activation_event);return 1;}IDispatch_Release(probe);
    InitCommonControlsEx(&common);
    dpi=system_dpi(); width=pixels(600,dpi); height=pixels(400,dpi);
    wc.hInstance=inst;wc.hCursor=LoadCursorW(NULL,IDC_ARROW);wc.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);wc.hIcon=LoadIconW(inst,MAKEINTRESOURCEW(1));wc.lpszClassName=L"ChimeloopMain";wc.lpfnWndProc=main_proc;RegisterClassW(&wc);wc.lpszClassName=L"ChimeloopDialog";wc.lpfnWndProc=dialog_proc;RegisterClassW(&wc);taskbar_created=RegisterWindowMessageW(L"TaskbarCreated");
    main_window=CreateWindowExW(rtl?WS_EX_LAYOUTRTL:0,L"ChimeloopMain",tr(L"AppName"),WS_OVERLAPPEDWINDOW,(GetSystemMetrics(SM_CXSCREEN)-width)/2,(GetSystemMetrics(SM_CYSCREEN)-height)/2,width,height,NULL,NULL,inst,NULL);
    if(!main_window){CoUninitialize();CloseHandle(activation_event);return 1;}
    if(main_scale.dpi!=dpi) {
        width=pixels(600,main_scale.dpi);
        height=pixels(400,main_scale.dpi);
        SetWindowPos(main_window,NULL,(GetSystemMetrics(SM_CXSCREEN)-width)/2,
                     (GetSystemMetrics(SM_CYSCREEN)-height)/2,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
    }
    for(i=0;i<6;i++){accel[i].fVirt=FVIRTKEY|FALT;accel[i].key=keys[i];accel[i].cmd=ids[i];}shortcuts=CreateAcceleratorTableW(accel,6);
    log_text(L"Application starting.");ShowWindow(main_window,show);UpdateWindow(main_window);
    while(GetMessageW(&msg,NULL,0,0)>0){if(!TranslateAcceleratorW(main_window,shortcuts,&msg)&&!IsDialogMessageW(main_window,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}}
    DestroyAcceleratorTable(shortcuts);CoUninitialize();CloseHandle(activation_event);return (int)msg.wParam;
}
