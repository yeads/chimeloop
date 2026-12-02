/* Exercise the production WMP connection point and queue using scripted COM
 * events. This covers clips that start and finish between two timer ticks. */
#define wWinMain product_main
#include "../native/app.c"
#undef wWinMain
#include <ocidl.h>

#define CHECK(expr) do { if(!(expr)) { fprintf(stderr,"Failed line %d: %s\n",__LINE__,#expr); exit(1); } } while(0)

static const IID source_iid={0x6bf52a51,0x394a,0x11d3,{0xb1,0x53,0x00,0xc0,0x4f,0x79,0xfa,0xa6}};
static IDispatch *listener;
static IConnectionPointContainer container;
static IConnectionPoint point;

static HRESULT WINAPI source_query(IDispatch *self,REFIID iid,void **out)
{
    (void)self;
    CHECK(IsEqualIID(iid,&IID_IConnectionPointContainer));
    *out=&container;
    return S_OK;
}

static ULONG WINAPI source_release(IDispatch *self) { (void)self; return 1; }

static HRESULT WINAPI source_names(IDispatch *self,REFIID iid,LPOLESTR *name,UINT count,LCID locale,DISPID *ids)
{
    (void)self; (void)iid; (void)name; (void)count; (void)locale; (void)ids;
    return DISP_E_UNKNOWNNAME;
}

static HRESULT WINAPI find_point(IConnectionPointContainer *self,REFIID iid,IConnectionPoint **out)
{
    (void)self;
    CHECK(IsEqualIID(iid,&source_iid));
    *out=&point;
    return S_OK;
}

static ULONG WINAPI container_release(IConnectionPointContainer *self) { (void)self; return 1; }
static ULONG WINAPI point_release(IConnectionPoint *self) { (void)self; return 1; }

static HRESULT WINAPI advise(IConnectionPoint *self,IUnknown *sink,DWORD *cookie)
{
    (void)self;
    CHECK(!listener);
    *cookie=42;
    return IUnknown_QueryInterface(sink,&source_iid,(void **)&listener);
}

static HRESULT WINAPI unadvise(IConnectionPoint *self,DWORD cookie)
{
    (void)self;
    CHECK(cookie==42 && listener);
    IDispatch_Release(listener);
    listener=NULL;
    return S_OK;
}

static IConnectionPointVtbl point_methods={.Release=point_release,.Advise=advise,.Unadvise=unadvise};
static IConnectionPointContainerVtbl container_methods={.Release=container_release,.FindConnectionPoint=find_point};
static IDispatchVtbl source_methods={.QueryInterface=source_query,.Release=source_release,.GetIDsOfNames=source_names};
static IDispatch source={&source_methods};

static void begin_current(void)
{
    CHECK(queued && !player && !listener);
    player=&source;
    CHECK(SUCCEEDED(wmp_listen(player,&play_events)));
    pause_until=0;
    deadline=GetTickCount64()+10000;
}

static void state_event(IDispatch *sink,LONG state)
{
    VARIANT value;
    DISPPARAMS args={0};
    VariantInit(&value);
    V_VT(&value)=VT_I4;
    V_I4(&value)=state;
    args.cArgs=1;
    args.rgvarg=&value;
    CHECK(SUCCEEDED(IDispatch_Invoke(sink,5101,&IID_NULL,0,DISPATCH_METHOD,&args,NULL,NULL,NULL)));
}

static Item *find_item(unsigned id)
{
    int i;
    for(i=0;i<count;i++) if(items[i].id==id) return &items[i];
    return NULL;
}

static void reset_queue(void)
{
    int i;
    stop_all();
    count=3;
    for(i=0;i<count;i++) {
        items[i].id=(unsigned)i+1;
        swprintf(items[i].path,PATH_CAP,L"chime%d.wav",i+1);
        CHECK(enqueue_reminder(&items[i]));
        CHECK(!enqueue_reminder(&items[i]));
    }
}

static void test_terminal_events(void)
{
    IDispatch *old;
    reset_queue();
    begin_current();
    old=listener;
    IDispatch_AddRef(old);
    state_event(listener,10); /* Ready before the first play is not completion. */
    CHECK(wmp_state(play_events)==WMP_OPENING);
    state_event(listener,3);
    state_event(listener,8);
    state_event(listener,1);
    state_event(listener,10);
    deadline=0; /* Both Playing and MediaEnded occurred before this one tick. */
    playback_tick();
    CHECK(!player && !listener && current_reminder()->id==2);
    begin_current();
    state_event(old,8); /* A late event belongs to the old playback only. */
    IDispatch_Release(old);
    CHECK(wmp_state(play_events)==WMP_OPENING);
    state_event(listener,3);
    state_event(listener,10); /* Some sources go straight from Playing to Ready. */
    playback_tick();
    CHECK(!player && current_reminder()->id==3);
    begin_current();
    state_event(listener,8); /* Explicit MediaEnded is sufficient by itself. */
    playback_tick();
    CHECK(!player && current_reminder()->id==1);
}

static void test_failure(void)
{
    DISPPARAMS args={0};
    reset_queue();
    begin_current();
    CHECK(SUCCEEDED(IDispatch_Invoke(listener,5821,&IID_NULL,0,DISPATCH_METHOD,&args,NULL,NULL,NULL)));
    state_event(listener,8);
    playback_tick();
    CHECK(!player && !listener && queued==2 && current_reminder()->id==2);
    CHECK(find_item(1)->playback_failed);
    begin_current();
    state_event(listener,8);
    playback_tick();
    CHECK(!player && current_reminder()->id==3);
    begin_current();
    deadline=0; /* No events ever reported a successful start. */
    playback_tick();
    CHECK(queued==1 && find_item(3)->playback_failed && current_reminder()->id==2);
    CHECK(enqueue_reminder(find_item(1))); /* Retry on its next scheduled occurrence. */
    CHECK(!find_item(1)->playback_failed);
}

static void test_queue_edits(void)
{
    Item edited;
    reset_queue();
    cursor=1;
    begin_current();
    remove_queued_id(1);
    CHECK(player && listener && cursor==0 && current_reminder()->id==2);
    remove_queued_id(2);
    CHECK(!player && !listener && cursor==0 && current_reminder()->id==3);
    reset_queue();
    cursor=1;
    begin_current();
    remove_queued_id(2);
    CHECK(!player && cursor==1 && current_reminder()->id==3);
    begin_current();
    edited=*find_item(1);
    wcscpy(edited.path,L"replacement.wav");
    apply_sound_edit(find_item(1),&edited);
    *find_item(1)=edited;
    CHECK(player);
    state_event(listener,8);
    playback_tick();
    CHECK(current_reminder()->id==1 && !wcscmp(current_reminder()->path,L"replacement.wav"));
    begin_current();
    edited=*current_reminder();
    wcscpy(edited.path,L"edited-again.mp3");
    apply_sound_edit(current_reminder(),&edited);
    *current_reminder()=edited;
    CHECK(!player && !listener && current_reminder()->id==1 && pause_until==0);
}

int main(void)
{
    point.lpVtbl=&point_methods;
    container.lpVtbl=&container_methods;
    wcscpy(language,L"en");
    main_window=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,640,480,NULL,NULL,NULL,NULL);
    list=CreateWindowW(L"LISTBOX",L"",WS_CHILD,0,0,400,400,main_window,NULL,NULL,NULL);
    CHECK(main_window && list);
    test_terminal_events();
    test_failure();
    test_queue_edits();
    stop_all();
    DestroyWindow(main_window);
    puts("Playback event and queue tests passed");
    return 0;
}
