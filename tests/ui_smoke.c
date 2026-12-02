/* Isolated Win32 UI integration harness. No WMP substitution in the product. */
#include <wchar.h>
static wchar_t smoke_settings_key[128],smoke_preferences_key[128];
#define wWinMain product_main
#define CHIMELOOP_SETTINGS_KEY smoke_settings_key
#define CHIMELOOP_PREFERENCES_KEY smoke_preferences_key
#include "../native/app.c"
#undef wWinMain
#define CHECK(x) do { if(!(x)) { fprintf(stderr,"Failed line %d: %s\n",__LINE__,#x); ExitProcess(1); } } while(0)
static int checked_dialog;
static HWND warning_owner;
static int checked_warning;

typedef struct PopupSearch { HWND owner,result; const wchar_t *class_name; } PopupSearch;

static BOOL CALLBACK match_popup(HWND popup,LPARAM parameter)
{
    PopupSearch *search=(PopupSearch *)parameter;
    wchar_t actual[64];
    if(GetWindow(popup,GW_OWNER)==search->owner && GetClassNameW(popup,actual,ARRAYSIZE(actual)) &&
       !wcscmp(actual,search->class_name)) {
        search->result=popup;
        return FALSE;
    }
    return TRUE;
}

static HWND owned_popup(HWND owner,const wchar_t *class_name)
{
    PopupSearch search={owner,NULL,class_name};
    EnumThreadWindows(GetCurrentThreadId(),match_popup,(LPARAM)&search);
    return search.result;
}

static void CALLBACK dismiss_warning(HWND window,UINT message,UINT_PTR id,DWORD time)
{
    HWND warning=owned_popup(warning_owner,L"#32770");
    (void)window;(void)message;(void)id;(void)time;
    if(!warning) return;
    CHECK(FindWindowExW(warning,NULL,L"Static",tr(L"UnsupportedAudioFile")));
    checked_warning++;
    SendMessageW(warning,WM_COMMAND,IDOK,0);
}

static void check_invalid_audio(HWND editor)
{
    int warnings_before=checked_warning;
    HWND path=GetDlgItem(editor,PATH_EDIT);
    Dialog *d=(Dialog *)GetWindowLongPtrW(editor,GWLP_USERDATA);
    UINT_PTR timer;
    SetWindowTextW(path,L"unsupported.txt");
    EnableWindow(GetDlgItem(editor,IDOK),TRUE);
    warning_owner=editor;
    timer=SetTimer(NULL,0,30,dismiss_warning); CHECK(timer);
    SendMessageW(editor,WM_COMMAND,IDOK,0);
    KillTimer(NULL,timer);
    warning_owner=NULL;
    CHECK(checked_warning==warnings_before+1 && !d->done && !d->item->path[0]);
}

static void check_editor_captions(HWND editor)
{
    static const int ids[]={NAME_LABEL,START_LABEL,INTERVAL_LABEL,AUDIO_LABEL,BROWSE,IDOK,IDCANCEL};
    RECT client;
    size_t i;
    GetClientRect(editor,&client);
    for(i=0;i<ARRAYSIZE(ids);i++) {
        HWND child=GetDlgItem(editor,ids[i]);
        wchar_t text[128];
        HDC dc=GetDC(child);
        HGDIOBJ previous=SelectObject(dc,(HFONT)SendMessageW(child,WM_GETFONT,0,0));
        RECT bounds;
        SIZE size;
        int length=GetWindowTextW(child,text,ARRAYSIZE(text));
        CHECK(length>0 && GetTextExtentPoint32W(dc,text,length,&size));
        SelectObject(dc,previous);
        ReleaseDC(child,dc);
        GetWindowRect(child,&bounds);
        MapWindowPoints(NULL,editor,(POINT *)&bounds,2);
        CHECK(bounds.right-bounds.left>=size.cx+4);
        CHECK(bounds.left>=0 && bounds.right<=client.right);
    }
}
static int font_height(HWND child)
{
    LOGFONTW font;
    HFONT handle=(HFONT)SendMessageW(child,WM_GETFONT,0,0);
    CHECK(GetObjectW(handle,sizeof(font),&font)==sizeof(font));
    return abs(font.lfHeight);
}

static void simulate_dpi_change(HWND window,UINT dpi,const RECT *suggested)
{
    RECT actual;
    SendMessageW(window,WM_DPICHANGED,MAKEWPARAM(dpi,dpi),(LPARAM)suggested);
    GetWindowRect(window,&actual);
    if(GetDlgItem(window,NAME)) {
        /* A localized editor can grow around its center to fit longer captions. */
        CHECK(actual.left<=suggested->left && actual.right>=suggested->right);
        CHECK(actual.top==suggested->top && actual.bottom==suggested->bottom);
        CHECK(labs((actual.left+actual.right)-(suggested->left+suggested->right))<=1);
    } else CHECK(EqualRect(&actual,suggested));
}

static void check_dialog_scaling(HWND dialog,int id,int base_width)
{
    HWND child=GetDlgItem(dialog,id);
    RECT before,larger,bounds;
    int normal_font,owner_font=font_height(buttons[0]);
    GetWindowRect(dialog,&before);
    simulate_dpi_change(dialog,96,&before);
    normal_font=font_height(child);
    larger=before;
    larger.right+=180;
    larger.bottom+=110;
    simulate_dpi_change(dialog,144,&larger);
    GetWindowRect(child,&bounds);
    CHECK(bounds.right-bounds.left>=MulDiv(base_width,144,96));
    if(id==NAME) check_editor_captions(dialog);
    CHECK(font_height(child)>normal_font);
    CHECK(font_height(buttons[0])==owner_font);
    simulate_dpi_change(dialog,96,&before);
    GetWindowRect(child,&bounds);
    CHECK(bounds.right-bounds.left>=base_width && font_height(child)==normal_font);
    if(id==NAME) check_editor_captions(dialog);
}
static void check_caption(HWND window,const wchar_t *expected)
{
    wchar_t text[512];
    CHECK(GetWindowTextW(window,text,ARRAYSIZE(text))>0);
    CHECK(!wcscmp(text,expected));
}
static void select_language(HWND dialog,const wchar_t *tag,int expect_rtl)
{
    HWND picker=GetDlgItem(dialog,LANGUAGE_PICKER);
    int i,n=(int)SendMessageW(picker,CB_GETCOUNT,0,0);
    RECT button_bounds,list_bounds;
    CHECK(n==(int)ARRAYSIZE(supported_languages));
    for(i=0;i<n;i++)
        if(SendMessageW(picker,CB_GETITEMDATA,i,0)==language_index(tag)) break;
    CHECK(i<n);
    SendMessageW(picker,CB_SETCURSEL,i,0);
    SendMessageW(dialog,WM_COMMAND,MAKEWPARAM(LANGUAGE_PICKER,CBN_SELCHANGE),(LPARAM)picker);
    CHECK(!wcscmp(language,tag));
    check_caption(dialog,lookup(tag,L"AboutDialogTitle"));
    check_caption(GetDlgItem(dialog,LANGUAGE_LABEL),lookup(tag,L"LanguageLabel"));
    check_caption(GetDlgItem(dialog,ABOUT_DESCRIPTION),lookup(tag,L"AboutDescription"));
    check_caption(GetDlgItem(dialog,IDOK),lookup(tag,L"OkButton"));
    check_caption(buttons[0],lookup(tag,L"MainAddButton"));
    CHECK(!!(GetWindowLongPtrW(dialog,GWL_EXSTYLE)&WS_EX_LAYOUTRTL)==expect_rtl);
    CHECK(!!(GetWindowLongPtrW(picker,GWL_EXSTYLE)&WS_EX_LAYOUTRTL)==expect_rtl);
    GetWindowRect(buttons[0],&button_bounds);
    GetWindowRect(list,&list_bounds);
    CHECK(expect_rtl ? button_bounds.right<=list_bounds.left : list_bounds.right<=button_bounds.left);
}
static void CALLBACK dismiss(HWND window,UINT message,UINT_PTR id,DWORD time)
{
    HWND dialog=owned_popup(main_window,L"ChimeloopDialog");
    (void)window;(void)message;(void)id;(void)time;
    if(dialog && !warning_owner) {
        CHECK(GetDlgItem(dialog,IDOK)!=NULL);
        if(GetDlgItem(dialog,NAME)) {
            check_dialog_scaling(dialog,NAME,230);
            CHECK(SendMessageW(GetDlgItem(dialog,NAME),EM_GETLIMITTEXT,0,0)==16);
            CHECK(!IsWindowEnabled(GetDlgItem(dialog,IDOK)));
            check_invalid_audio(dialog);
        } else {
            HWND picker=GetDlgItem(dialog,LANGUAGE_PICKER);
            check_dialog_scaling(dialog,LANGUAGE_PICKER,344);
            LRESULT initial=SendMessageW(picker,CB_GETCURSEL,0,0);
            CHECK(SendMessageW(picker,CB_GETITEMDATA,initial,0)==language_index(L"en"));
            select_language(dialog,L"ar",1);
            select_language(dialog,L"zh-CN",0);
        }
        checked_dialog++;
        SendMessageW(dialog,WM_COMMAND,IDCANCEL,0);
    }
}
int main(void)
{
    WNDCLASSW wc={0}; RECT original,large,client;
    int regular_height,startup_font;
    UINT startup_dpi;
    INITCOMMONCONTROLSEX common={sizeof(common),ICC_WIN95_CLASSES|ICC_DATE_CLASSES};
    UINT_PTR timer;
    swprintf(smoke_settings_key,ARRAYSIZE(smoke_settings_key),L"Software\\ChimeloopNativeTests\\Items-%lu",GetCurrentProcessId());
    swprintf(smoke_preferences_key,ARRAYSIZE(smoke_preferences_key),L"Software\\ChimeloopNativeTests\\Preferences-%lu",GetCurrentProcessId());
    wcscpy(language,L"tt-RU");
    CHECK(!lookup(L"tt",L"ErrorTitle") && tr(L"ErrorTitle")==lookup(L"",L"ErrorTitle"));
    instance=GetModuleHandleW(NULL);wcscpy(language,L"de");InitCommonControlsEx(&common);
    wc.hInstance=instance;wc.hCursor=LoadCursorW(NULL,IDC_ARROW);wc.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);
    wc.lpszClassName=L"ChimeloopMain";wc.lpfnWndProc=main_proc;CHECK(RegisterClassW(&wc));
    wc.lpszClassName=L"ChimeloopDialog";wc.lpfnWndProc=dialog_proc;CHECK(RegisterClassW(&wc));
    main_window=CreateWindowExW(0,L"ChimeloopMain",tr(L"AppName"),WS_OVERLAPPEDWINDOW,100,100,
                                pixels(600,system_dpi()),pixels(400,system_dpi()),NULL,NULL,instance,NULL);
    CHECK(main_window);CHECK(count==0);CHECK(!IsWindowEnabled(buttons[1]));CHECK(!IsWindowEnabled(buttons[2]));CHECK(!IsWindowEnabled(buttons[3]));
    CHECK(SendMessageW(slider,TBM_GETPOS,0,0)==100);
    ShowWindow(main_window,SW_SHOW);UpdateWindow(main_window);
    GetWindowRect(main_window,&original);
    CHECK(IsProcessDPIAware());
    startup_dpi=window_dpi(main_window);
    startup_font=font_height(buttons[0]);
    CHECK(main_scale.dpi==startup_dpi);
    printf("Startup DPI: %u, button font height: %d px\n",startup_dpi,startup_font);
    simulate_dpi_change(main_window,96,&original);
    regular_height=font_height(buttons[0]);
    large=original;large.right+=300;large.bottom+=200;
    simulate_dpi_change(main_window,144,&large);
    CHECK(font_height(buttons[0])>regular_height);
    GetWindowRect(list,&client);
    MapWindowPoints(NULL,main_window,(POINT *)&client,2);
    CHECK(client.left==15 && client.top==15);
    simulate_dpi_change(main_window,96,&original);
    CHECK(font_height(buttons[0])==regular_height);
    if(startup_dpi>96) CHECK(startup_font>regular_height);
    simulate_dpi_change(main_window,startup_dpi,&original);
    timer=SetTimer(NULL,0,100,dismiss);CHECK(timer);
    edit_item(1);CHECK(count==0);CHECK(checked_dialog==1);
    wcscpy(language,L"en-US");update_main_language(main_window);
    show_dialog(NULL,L"AboutDialogTitle");CHECK(checked_dialog==2);
    language_init();CHECK(!wcscmp(language,L"zh-CN"));
    RegDeleteTreeW(HKEY_CURRENT_USER,CHIMELOOP_PREFERENCES_KEY);
    KillTimer(NULL,timer);DestroyWindow(main_window);
    puts("Win32 UI smoke tests passed");return 0;
}
