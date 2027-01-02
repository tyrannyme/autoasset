#include <gio/gio.h>
#include <stdint.h>
// Responses arrive on the main context of the Blood window. One outstanding
// request.
static GDBusConnection *bus;
static char *request, *chosen;
static guint subscription;
static int status;

static void reply(GDBusConnection *c, const char *sender, const char *path,
                  const char *iface, const char *signal, GVariant *args,
                  void *data) {
  if (!request || strcmp(path, request))
    return;
  guint code;
  GVariant *dict;
  g_variant_get(args, "(u@a{sv})", &code, &dict);
  gchar **uris = NULL;
  if (!code && g_variant_lookup(dict, "uris", "^as", &uris) && uris[0])
    chosen = g_filename_from_uri(uris[0], NULL, NULL);
  // 1 is Cancel and 2 is any other way out. GTK's dialog says 2 for Escape.
  status = chosen ? 1 : code ? -1 : -2;
  g_strfreev(uris);
  g_variant_unref(dict);
  g_dbus_connection_signal_unsubscribe(bus, subscription);
  g_clear_pointer(&request, g_free);
}
int studio_portal(int mode, const char *name, size_t n) {
  int save = mode == 1, folder = mode == 2;
  if (request || status || n > 4096 || (n && memchr(name, 0, n)))
    return 0;
  if (!bus)
    bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
  if (!bus)
    return 0;
  subscription = g_dbus_connection_signal_subscribe(
      bus, "org.freedesktop.portal.Desktop", "org.freedesktop.portal.Request",
      "Response", NULL, NULL, G_DBUS_SIGNAL_FLAGS_NONE, reply, NULL, NULL);
  GVariantBuilder opts;
  g_variant_builder_init(&opts, G_VARIANT_TYPE_VARDICT);
  if (folder)
    g_variant_builder_add(&opts, "{sv}", "directory", g_variant_new_boolean(TRUE));
  if (save && n)
    g_variant_builder_add(&opts, "{sv}", "current_name",
                          g_variant_new_take_string(g_strndup(name, n)));
  GVariant *ans = g_dbus_connection_call_sync(
      bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
      "org.freedesktop.portal.FileChooser", save ? "SaveFile" : "OpenFile",
      g_variant_new("(ssa{sv})", "", save ? "Save file" : folder ? "Choose folder" : "Open file", &opts),
      G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, 4000, NULL, NULL);
  if (!ans) {
    g_dbus_connection_signal_unsubscribe(bus, subscription);
    return 0;
  }
  g_variant_get(ans, "(o)", &request);
  g_variant_unref(ans);
  return 1;
}
int studio_result(char *dst, size_t cap) {
  for (int i = 0; request && i < 8; i++)
    if (!g_main_context_iteration(NULL, FALSE))
      break;
  int r = status;
  if (chosen) {
    size_t n = strlen(chosen);
    while (n > 1 && chosen[n-1] == '/') n--;
    if (n <= cap) {
      memcpy(dst, chosen, n);
      r = (int)n;
    } else
      r = -2;
    g_clear_pointer(&chosen, g_free);
  }
  status = 0;
  return r;
}

// Read is supported by old and new portals. Some wrap the boolean twice.
// Never start a desktop service or stall a frame waiting for one to appear.
int studio_still(void) {
  if (!bus)
    bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
  if (!bus)
    return 0;
  GVariant *reply = g_dbus_connection_call_sync(
      bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
      "org.freedesktop.portal.Settings", "Read",
      g_variant_new("(ss)", "org.gnome.desktop.interface", "enable-animations"),
      G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 8, NULL, NULL);
  if (!reply)
    return 0;
  GVariant *v = g_variant_get_child_value(reply, 0);
  g_variant_unref(reply);
  while (g_variant_is_of_type(v, G_VARIANT_TYPE_VARIANT)) {
    GVariant *child = g_variant_get_variant(v);
    g_variant_unref(v);
    v = child;
  }
  int still = g_variant_is_of_type(v, G_VARIANT_TYPE_BOOLEAN) &&
              !g_variant_get_boolean(v);
  g_variant_unref(v);
  return still;
}

// Desktop launchers often discard stderr. Use a separate process so the
// message needs neither Vulkan nor a running event loop in the failed app.
#include <unistd.h>
static void say(char *message) {
  static gint shown;
  if (isatty(STDERR_FILENO) || !g_atomic_int_compare_and_exchange(&shown, 0, 1)) return;
  char *dialogs[][6] = {
    {"kdialog", "--error", message, NULL},
    {"zenity", "--error", "--text", message, NULL},
    {"xmessage", "-center", message, NULL},
  };
  for (size_t i = 0; i < G_N_ELEMENTS(dialogs); i++) {
    int status;
    if (g_spawn_sync(NULL, dialogs[i], NULL, G_SPAWN_SEARCH_PATH, NULL, NULL,
                     NULL, NULL, &status, NULL) && status == 0)
      return;
  }
}
void studio_no_vulkan(void) {
  say("This window needs Vulkan. Install a Vulkan driver and the Vulkan loader (libvulkan.so.1), then open the app again.");
}
// The screen answers and a driver is there, but it can't draw on this screen.
void studio_no_card(void) {
  say("The graphics driver of this computer can't draw in a window on this screen. Install or update the Vulkan driver of your graphics card, "
      "called mesa-vulkan-drivers on most systems, or NVIDIA's own. Then open the app again.");
}
