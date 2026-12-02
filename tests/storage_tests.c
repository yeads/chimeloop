/* Integration with the real per-user registry and named event, isolated by PID.
 * Intercept selected writes to exercise interruptions before publication. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

static wchar_t test_settings_key[160];
static int writes_until_failure=-1;
static const wchar_t *failed_value;
static LSTATUS WINAPI test_set_value(HKEY key,LPCWSTR name,DWORD reserved,DWORD type,const BYTE *data,DWORD size)
{
    if(writes_until_failure==0 || (failed_value && !wcscmp(name,failed_value))) return ERROR_WRITE_FAULT;
    if(writes_until_failure>0) writes_until_failure--;
    return RegSetValueExW(key,name,reserved,type,data,size);
}
#define RegSetValueExW test_set_value
#define CHIMELOOP_SETTINGS_KEY test_settings_key
#define wWinMain product_main
#include "../native/app.c"
#undef wWinMain
#undef RegSetValueExW

#define CHECK(x) do { if(!(x)) { fprintf(stderr,"Failed line %d: %s\n",__LINE__,#x); exit(1); } } while(0)

static void seed_legacy(HKEY root,const wchar_t *key_name,const wchar_t *name)
{
    HKEY key;
    const wchar_t path[]=L"C:\\sounds\\sample.wav";
    SYSTEMTIME start={2026,12,0,2,9,30,0,0};
    FILETIME filetime;
    ULARGE_INTEGER encoded;
    long long interval_ticks=18000000000LL;
    CHECK(RegCreateKeyExW(root,key_name,0,NULL,0,KEY_WRITE,NULL,&key,NULL)==ERROR_SUCCESS);
    CHECK(SystemTimeToFileTime(&start,&filetime));
    encoded.LowPart=filetime.dwLowDateTime; encoded.HighPart=filetime.dwHighDateTime;
    encoded.QuadPart+=UINT64_C(504911232000000000);
    CHECK(RegSetValueExW(key,L"Name",0,REG_SZ,(const BYTE *)name,(DWORD)((wcslen(name)+1)*sizeof(wchar_t)))==ERROR_SUCCESS);
    CHECK(RegSetValueExW(key,L"WavPath",0,REG_SZ,(const BYTE *)path,sizeof(path))==ERROR_SUCCESS);
    CHECK(RegSetValueExW(key,L"StartTime",0,REG_QWORD,(const BYTE *)&encoded,sizeof(encoded))==ERROR_SUCCESS);
    CHECK(RegSetValueExW(key,L"IntervalTicks",0,REG_QWORD,(const BYTE *)&interval_ticks,sizeof(interval_ticks))==ERROR_SUCCESS);
    RegCloseKey(key);
}

static void check_storage(void)
{
    HKEY root;
    Item edit;
    DWORD active;
    CHECK(RegCreateKeyExW(HKEY_CURRENT_USER,KEY,0,NULL,0,KEY_ALL_ACCESS,NULL,&root,NULL)==ERROR_SUCCESS);
    seed_legacy(root,L"0000",L"Coffee"); seed_legacy(root,L"0001",L"Water");
    CHECK(load_items()==ERROR_SUCCESS && count==2);
    CHECK(items[0].start.wHour==9 && items[0].start.wMinute==30 && items[0].interval==1800000);
    edit=items[0]; wcscpy(edit.name,L"Tea");

    writes_until_failure=5;
    CHECK(save_change(0,&edit)==ERROR_WRITE_FAULT);
    writes_until_failure=-1;
    CHECK(active_snapshot(root,&active)==ERROR_FILE_NOT_FOUND);
    CHECK(load_items()==ERROR_SUCCESS && count==2 && !wcscmp(items[0].name,L"Coffee"));
    CHECK(save_change(0,&edit)==ERROR_SUCCESS);
    CHECK(load_items()==ERROR_SUCCESS && count==2 && !wcscmp(items[0].name,L"Tea"));
    CHECK(!wcscmp(items[1].name,L"Water"));

    failed_value=L"ActiveSnapshot";
    CHECK(save_change(1,NULL)==ERROR_WRITE_FAULT);
    failed_value=NULL;
    CHECK(load_items()==ERROR_SUCCESS && count==2 && !wcscmp(items[1].name,L"Water"));
    CHECK(save_change(0,NULL)==ERROR_SUCCESS);
    CHECK(load_items()==ERROR_SUCCESS && count==1 && !wcscmp(items[0].name,L"Water"));

    CHECK(save_change(count,&edit)==ERROR_SUCCESS);
    CHECK(load_items()==ERROR_SUCCESS && count==2 && !wcscmp(items[1].name,L"Tea"));
    CHECK(save_change(0,NULL)==ERROR_SUCCESS && load_items()==ERROR_SUCCESS);
    CHECK(save_change(0,NULL)==ERROR_SUCCESS && load_items()==ERROR_SUCCESS && count==0);
    CHECK(active_snapshot(root,&active)==ERROR_SUCCESS);
    CHECK(RegDeleteTreeW(root,snapshot_names[active])==ERROR_SUCCESS);
    CHECK(load_items()!=ERROR_SUCCESS && count==0);
    RegCloseKey(root);
    CHECK(RegDeleteTreeW(HKEY_CURRENT_USER,KEY)==ERROR_SUCCESS);
}

static void check_instance(const wchar_t *name)
{
    HANDLE owner=NULL,next=NULL;
    wchar_t exe[MAX_PATH],command[2*MAX_PATH];
    PROCESS_INFORMATION child;
    STARTUPINFOW startup={0};
    DWORD code;
    startup.cb=sizeof(startup);
    CHECK(claim_instance(name,&owner)==ERROR_SUCCESS && owner);
    CHECK(GetModuleFileNameW(NULL,exe,ARRAYSIZE(exe))>0);
    swprintf(command,ARRAYSIZE(command),L"\"%ls\" --secondary %lu",exe,(unsigned long)GetCurrentProcessId());
    CHECK(CreateProcessW(exe,command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child));
    CHECK(WaitForSingleObject(child.hProcess,10000)==WAIT_OBJECT_0);
    CHECK(GetExitCodeProcess(child.hProcess,&code) && code==0);
    CHECK(WaitForSingleObject(owner,0)==WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(owner,0)==WAIT_TIMEOUT);
    CloseHandle(child.hThread); CloseHandle(child.hProcess); CloseHandle(owner);
    CHECK(claim_instance(name,&next)==ERROR_SUCCESS && next);
    CloseHandle(next);
}

int main(int argc,char **argv)
{
    wchar_t name[100];
    DWORD pid=GetCurrentProcessId();
    int secondary=argc==3 && !strcmp(argv[1],"--secondary");
    if(secondary) pid=(DWORD)strtoul(argv[2],NULL,10);
    swprintf(name,ARRAYSIZE(name),L"chimeloop-storage-test-%lu",(unsigned long)pid);
    if(secondary) {
        HANDLE owner=NULL;
        CHECK(claim_instance(name,&owner)==ERROR_SUCCESS && !owner);
        return 0;
    }
    swprintf(test_settings_key,ARRAYSIZE(test_settings_key),L"Software\\chimeloop-storage-test-%lu",(unsigned long)pid);
    check_storage();
    check_instance(name);
    puts("Registry snapshot and single-instance tests passed");
    return 0;
}
