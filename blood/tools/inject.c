#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fake.h"
static struct org_kde_kwin_fake_input *input;
static void bind_input(void *data,struct wl_registry *reg,uint32_t id,const char *name,uint32_t ver) {
    if (!strcmp(name,"org_kde_kwin_fake_input") && ver>=5)
        input=wl_registry_bind(reg,id,&org_kde_kwin_fake_input_interface,5);
}
static void remove_input(void *data,struct wl_registry *reg,uint32_t id){}
int main(int argc,char **argv) {
    const char *r=getenv("XDG_RUNTIME_DIR");
    if (!r || strncmp(r,"/tmp/ab.",8) || !getenv("WAYLAND_DISPLAY")) return 1;
    struct wl_display *d=wl_display_connect(NULL);
    if (!d) return 2;
    struct wl_registry *reg=wl_display_get_registry(d);
    const struct wl_registry_listener listener={bind_input,remove_input};
    wl_registry_add_listener(reg,&listener,NULL);
    wl_display_roundtrip(d);
    if (!input) return 3;
    org_kde_kwin_fake_input_authenticate(input,"Tests","isolated window test");
    // On an otherwise mouse-less virtual desktop KWin adds the pointer
    // for this device. A round trip here only waits for KWin, not for the
    // other client's get_pointer request. Let it bind before the first click.
    org_kde_kwin_fake_input_pointer_motion(input,0,0);
    if (wl_display_roundtrip(d)<0) return 5;
    usleep(260000);
    int ox=0,oy=0;
    int batch=0;
    for (int i=1;i<argc;i++) {
        if (!strcmp(argv[i],"--batch")) { batch=1; continue; }
        int x,y,ms;
        // wheelN/MS sends N vertical notches over MS milliseconds. Negative goes up.
        if (sscanf(argv[i],"wheel%d/%d",&y,&ms)==2) {
            if (!y || y < -10000 || y > 10000 || ms < 0 || ms > 60000) return 4;
            int steps=abs(y);
            for (int j=0;j<steps;j++) {
                org_kde_kwin_fake_input_axis(input,WL_POINTER_AXIS_VERTICAL_SCROLL,wl_fixed_from_int(y<0?-15:15));
                wl_display_flush(d);
                usleep(1000*ms/steps);
            }
            continue;
        }
        if (sscanf(argv[i],"glide%d,%d/%d",&x,&y,&ms)==3) {     // like a hand: 250 small moves a second
            for (int j=1;j*4<=ms;j++) {
                double t=j*4.0/ms;
                org_kde_kwin_fake_input_pointer_motion_absolute(input,wl_fixed_from_double(ox+(x-ox)*t),wl_fixed_from_double(oy+(y-oy)*t));
                wl_display_flush(d); usleep(4000);
            }
            ox=x; oy=y; continue;
        }
        if (sscanf(argv[i],"axis%d",&y)==1)
            org_kde_kwin_fake_input_axis(input,WL_POINTER_AXIS_VERTICAL_SCROLL,wl_fixed_from_int(y));
        else if (sscanf(argv[i],"%d,%d",&x,&y)==2)
            org_kde_kwin_fake_input_pointer_motion_absolute(input,wl_fixed_from_int(ox=x),wl_fixed_from_int(oy=y));
        else if (sscanf(argv[i],"side%d",&x)==1) {
            org_kde_kwin_fake_input_button(input,x,1);
            org_kde_kwin_fake_input_button(input,x,0);
        }
        else if (sscanf(argv[i],"ctrl%d",&x)==1) org_kde_kwin_fake_input_keyboard_key(input,29,x);
        else if (sscanf(argv[i],"shift%d",&x)==1) org_kde_kwin_fake_input_keyboard_key(input,42,x);
        else if (sscanf(argv[i],"k%d",&x)==1) {
            org_kde_kwin_fake_input_keyboard_key(input,x,1);
            org_kde_kwin_fake_input_keyboard_key(input,x,0);
        } else if (sscanf(argv[i],"hold%d",&x)==1) org_kde_kwin_fake_input_keyboard_key(input,x,1);
        else if (sscanf(argv[i],"let%d",&x)==1) org_kde_kwin_fake_input_keyboard_key(input,x,0);
        else if (sscanf(argv[i],"w%d",&x)==1) { wl_display_flush(d); usleep(1000*x); }
        else org_kde_kwin_fake_input_button(input,argv[i][0]=='r'?273:272,strstr(argv[i],"down")!=NULL);
        if (!batch) {
            wl_display_roundtrip(d);
            usleep(55000);
        }
    }
    if (batch && wl_display_roundtrip(d)<0) return 5;
    wl_display_disconnect(d);
}
