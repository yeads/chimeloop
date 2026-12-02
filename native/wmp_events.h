#ifndef CHIMELOOP_WMP_EVENTS_H
#define CHIMELOOP_WMP_EVENTS_H

#include <oaidl.h>

/* Each WMP instance owns one subscription. Its sink only records events;
 * the UI thread advances the playback queue on its next timer tick. */
typedef enum WmpState { WMP_OPENING, WMP_PLAYING, WMP_FINISHED, WMP_FAILED } WmpState;
typedef struct WmpEvents WmpEvents;

HRESULT wmp_listen(IDispatch *player, WmpEvents **result);
void wmp_disconnect(WmpEvents *events);
WmpState wmp_state(WmpEvents *events);
#endif
