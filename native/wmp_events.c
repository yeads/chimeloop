#include "wmp_events.h"
#include <ocidl.h>
#include <stdlib.h>

struct WmpEvents {
    IDispatch dispatch;
    LONG references;
    LONG state;
    IConnectionPoint *connection;
    DWORD cookie;
};

/* _WMPOCXEvents and the DISPIDs from the Windows Media Player SDK (wmpids.h). */
static const IID iid_wmp_events={0x6bf52a51,0x394a,0x11d3,{0xb1,0x53,0x00,0xc0,0x4f,0x79,0xfa,0xa6}};
enum { PLAY_STATE_CHANGE=5101, PLAYER_ERROR=5501, MEDIA_ERROR=5821 };
enum { STATE_STOPPED=1, STATE_PLAYING=3, STATE_MEDIA_ENDED=8, STATE_READY=10 };

static ULONG WINAPI add_ref(IDispatch *self)
{
    WmpEvents *events=CONTAINING_RECORD(self,WmpEvents,dispatch);
    return InterlockedIncrement(&events->references);
}

static ULONG WINAPI release(IDispatch *self)
{
    WmpEvents *events=CONTAINING_RECORD(self,WmpEvents,dispatch);
    ULONG remaining=InterlockedDecrement(&events->references);
    if(!remaining) free(events);
    return remaining;
}

static HRESULT WINAPI query_interface(IDispatch *self,REFIID iid,void **out)
{
    if(!out) return E_POINTER;
    *out=NULL;
    if(!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_IDispatch) && !IsEqualIID(iid,&iid_wmp_events))
        return E_NOINTERFACE;
    *out=self;
    add_ref(self);
    return S_OK;
}

static HRESULT WINAPI type_count(IDispatch *self,UINT *count)
{
    (void)self;
    if(!count) return E_POINTER;
    *count=0;
    return S_OK;
}

static HRESULT WINAPI type_info(IDispatch *self,UINT index,LCID locale,ITypeInfo **out)
{
    (void)self; (void)index; (void)locale; (void)out;
    return DISP_E_BADINDEX;
}

static HRESULT WINAPI names(IDispatch *self,REFIID iid,LPOLESTR *names,UINT count,LCID locale,DISPID *ids)
{
    (void)self; (void)iid; (void)names; (void)count; (void)locale; (void)ids;
    return DISP_E_UNKNOWNNAME;
}

static HRESULT WINAPI receive(IDispatch *self,DISPID id,REFIID iid,LCID locale,WORD flags,
                              DISPPARAMS *params,VARIANT *result,EXCEPINFO *exception,UINT *arg_error)
{
    WmpEvents *events=CONTAINING_RECORD(self,WmpEvents,dispatch);
    (void)iid; (void)locale; (void)flags; (void)result; (void)exception; (void)arg_error;
    if(id==PLAYER_ERROR || id==MEDIA_ERROR) {
        InterlockedExchange(&events->state,WMP_FAILED);
    } else if(id==PLAY_STATE_CHANGE) {
        if(!params || params->cArgs!=1) return DISP_E_BADPARAMCOUNT;
        if(V_VT(params->rgvarg)!=VT_I4) return DISP_E_TYPEMISMATCH;
        switch(V_I4(params->rgvarg)) {
        case STATE_PLAYING:
            InterlockedCompareExchange(&events->state,WMP_PLAYING,WMP_OPENING);
            break;
        case STATE_MEDIA_ENDED:
            InterlockedCompareExchange(&events->state,WMP_FINISHED,WMP_OPENING);
            /* fall through */
        case STATE_READY:
        case STATE_STOPPED:
            InterlockedCompareExchange(&events->state,WMP_FINISHED,WMP_PLAYING);
            break;
        }
    }
    return S_OK;
}

static IDispatchVtbl sink_methods={query_interface,add_ref,release,type_count,type_info,names,receive};

HRESULT wmp_listen(IDispatch *player,WmpEvents **result)
{
    IConnectionPointContainer *container;
    WmpEvents *events;
    HRESULT hr;
    *result=NULL;
    hr=IDispatch_QueryInterface(player,&IID_IConnectionPointContainer,(void **)&container);
    if(FAILED(hr)) return hr;
    events=calloc(1,sizeof(*events));
    if(!events) { IConnectionPointContainer_Release(container); return E_OUTOFMEMORY; }
    events->dispatch.lpVtbl=&sink_methods;
    events->references=1;
    hr=IConnectionPointContainer_FindConnectionPoint(container,&iid_wmp_events,&events->connection);
    IConnectionPointContainer_Release(container);
    if(SUCCEEDED(hr)) {
        hr=IConnectionPoint_Advise(events->connection,(IUnknown *)&events->dispatch,&events->cookie);
        if(FAILED(hr)) IConnectionPoint_Release(events->connection);
    }
    if(FAILED(hr)) { release(&events->dispatch); return hr; }
    *result=events;
    return S_OK;
}

void wmp_disconnect(WmpEvents *events)
{
    if(!events) return;
    IConnectionPoint_Unadvise(events->connection,events->cookie);
    IConnectionPoint_Release(events->connection);
    release(&events->dispatch);
}

WmpState wmp_state(WmpEvents *events)
{
    return (WmpState)InterlockedCompareExchange(&events->state,0,0);
}
