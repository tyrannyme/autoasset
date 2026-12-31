// Wayland version 1 pinch events use an absolute scale since begin.
// Keep this lifetime tied to the pointer, including seat capability changes.
#include <math.h>
#include <stdlib.h>
#include "pointer-gestures.h"
#include "pointer-gestures-code.h"

typedef struct {
    struct zwp_pointer_gesture_pinch_v1 *pinch;
    struct zwp_pointer_gestures_v1 *manager;
    void *owner;
    void (*send)(void *,double);
    double scale;
} StudioPinch;

static void begin(void *data,struct zwp_pointer_gesture_pinch_v1 *p,
                  uint32_t serial,uint32_t time,struct wl_surface *surface,uint32_t fingers) {
    ((StudioPinch *)data)->scale=1.0;
}
static void update(void *data,struct zwp_pointer_gesture_pinch_v1 *p,
                   uint32_t time,wl_fixed_t dx,wl_fixed_t dy,wl_fixed_t value,wl_fixed_t rotation) {
    StudioPinch *g=data;
    double scale=wl_fixed_to_double(value);
    if (scale<=0 || g->scale<=0 || scale==g->scale) return;
    g->send(g->owner,100.0*log(scale/g->scale));
    g->scale=scale;
}
static void end(void *data,struct zwp_pointer_gesture_pinch_v1 *p,
                uint32_t serial,uint32_t time,int32_t cancelled) {
    ((StudioPinch *)data)->scale=0;
}
void studio_unpinch(void *data) {
    StudioPinch *g=data;
    if (!g) return;
    if (g->pinch) zwp_pointer_gesture_pinch_v1_destroy(g->pinch);
    if (g->manager) zwp_pointer_gestures_v1_destroy(g->manager);
    free(g);
}
void *studio_pinch(struct wl_registry *reg,uint32_t id,struct wl_pointer *pointer,
                   void *owner,void (*send)(void *,double)) {
    static const struct zwp_pointer_gesture_pinch_v1_listener listener={begin,update,end};
    StudioPinch *g=calloc(1,sizeof *g);
    if (!g) return NULL;
    g->owner=owner;
    g->send=send;
    g->manager=wl_registry_bind(reg,id,&zwp_pointer_gestures_v1_interface,1u);
    if (g->manager) g->pinch=zwp_pointer_gestures_v1_get_pinch_gesture(g->manager,pointer);
    if (!g->pinch || zwp_pointer_gesture_pinch_v1_add_listener(g->pinch,&listener,g)) {
        studio_unpinch(g);
        return NULL;
    }
    return g;
}
