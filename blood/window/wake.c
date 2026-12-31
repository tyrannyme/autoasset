#include <stdint.h>
// Wakes the window from another thread. The window's own service can't leave its thread.
extern uint64_t blood_ui_post_event(uint64_t, uint64_t, uint64_t, int64_t, int64_t);
void window_wake(uint64_t host) { if (host) blood_ui_post_event(host, 200, 0, 0, 0); }
