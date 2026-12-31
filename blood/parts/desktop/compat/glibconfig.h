// Blood permits /usr/include and package-relative include paths. Some systems
// put GLib's architecture-specific header outside that prefix.
#if __has_include("/usr/lib64/glib-2.0/include/glibconfig.h")
#include "/usr/lib64/glib-2.0/include/glibconfig.h"
#elif __has_include("/usr/lib/x86_64-linux-gnu/glib-2.0/include/glibconfig.h")
#include "/usr/lib/x86_64-linux-gnu/glib-2.0/include/glibconfig.h"
#elif __has_include("/usr/lib/glib-2.0/include/glibconfig.h")
#include "/usr/lib/glib-2.0/include/glibconfig.h"
#else
#include_next <glibconfig.h>
#endif
