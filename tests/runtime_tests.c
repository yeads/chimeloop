#define wWinMain product_main
#define CHIMELOOP_SETTINGS_KEY L"Software\\ChimeloopRuntimeTests\\SettingsItems"
#define CHIMELOOP_PREFERENCES_KEY L"Software\\ChimeloopRuntimeTests\\Preferences"
#include "../native/app.c"
#undef wWinMain

#define CHECK(expr) do { if(!(expr)) { fprintf(stderr,"Failed at line %d: %s\n",__LINE__,#expr); exit(1); } } while(0)

static void check_clock_rollback(void)
{
    const long long day=CHIMELOOP_DAY_MS, minute=60000;
    count=1;
    items[0].start.wHour=9;
    items[0].interval=30*minute;
    reschedule(&items[0],day+910*minute); /* 15:10 */
    CHECK(items[0].due==day+930*minute);
    observe_clock(day+910*minute,100);
    observe_clock(day+730*minute,200); /* clock now reads 12:10 */
    CHECK(items[0].due==day+750*minute);
    /* An ordinary delayed tick must still deliver the due reminder. */
    observe_clock(day+752*minute,200+22*minute);
    CHECK(items[0].due==day+750*minute);
    /* Three hours elapsed while asleep, but local time advanced one hour. */
    observe_clock(day+812*minute,200+202*minute);
    CHECK(items[0].due==day+840*minute);
    count=0;
}

static void check_log_fallback(void)
{
    wchar_t temp[MAX_PATH],folder[MAX_PATH],beside[MAX_PATH+20],fallback[MAX_PATH+32];
    HANDLE file;
    CHECK(GetTempPathW(ARRAYSIZE(temp),temp));
    CHECK(GetTempFileNameW(temp,L"clg",0,folder));
    CHECK(DeleteFileW(folder) && CreateDirectoryW(folder,NULL));
    CHECK(SetEnvironmentVariableW(L"LOCALAPPDATA",folder));
    swprintf(beside,ARRAYSIZE(beside),L"%ls\\chimeloop.log",folder);
    file=open_log(folder);
    CHECK(file!=INVALID_HANDLE_VALUE);
    CloseHandle(file);
    CHECK(DeleteFileW(beside));
    /* A directory at the preferred file path forces CreateFileW to fail. */
    CHECK(CreateDirectoryW(beside,NULL));
    file=open_log(folder);
    CHECK(file!=INVALID_HANDLE_VALUE);
    CloseHandle(file);
    swprintf(fallback,ARRAYSIZE(fallback),L"%ls\\chimeloop\\chimeloop.log",folder);
    CHECK(DeleteFileW(fallback));
    *wcsrchr(fallback,L'\\')=0;
    CHECK(RemoveDirectoryW(fallback) && RemoveDirectoryW(beside) && RemoveDirectoryW(folder));
}

static LRESULT CALLBACK quit_on_destroy(HWND window,UINT message,WPARAM wp,LPARAM lp)
{
    if(message==WM_DESTROY) PostQuitMessage(41);
    return DefWindowProcW(window,message,wp,lp);
}

static void check_modal_quit(void)
{
    WNDCLASSW wc={0};
    MSG msg;
    instance=GetModuleHandleW(NULL);
    wc.hInstance=instance;
    wc.lpfnWndProc=quit_on_destroy;
    wc.lpszClassName=L"ChimeloopRuntimeTestsOwner";
    CHECK(RegisterClassW(&wc));
    wc.lpfnWndProc=dialog_proc;
    wc.lpszClassName=L"ChimeloopDialog";
    CHECK(RegisterClassW(&wc));
    main_window=CreateWindowW(L"ChimeloopRuntimeTestsOwner",L"",WS_OVERLAPPEDWINDOW,
                              0,0,600,400,NULL,NULL,instance,NULL);
    CHECK(main_window);
    main_scale.dpi=window_dpi(main_window);
    wcscpy(language,L"en");
    PostQuitMessage(37);
    CHECK(show_dialog(NULL,L"AboutDialogTitle")==0);
    CHECK(PeekMessageW(&msg,NULL,WM_QUIT,WM_QUIT,PM_REMOVE) && msg.wParam==37);
    CHECK(IsWindowEnabled(main_window));
    CHECK(PostMessageW(main_window,WM_CLOSE,0,0));
    CHECK(show_dialog(NULL,L"AboutDialogTitle")==0);
    CHECK(!IsWindow(main_window));
    CHECK(PeekMessageW(&msg,NULL,WM_QUIT,WM_QUIT,PM_REMOVE) && msg.wParam==41);
}

int main(void)
{
    check_log_fallback();
    check_clock_rollback();
    check_modal_quit();
    puts("Clock rollback, log fallback and modal shutdown tests passed");
    return 0;
}
