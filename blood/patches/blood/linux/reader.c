// Blood supplies an ordered delta, shared with the Mac and Windows hosts.
// GDBus dispatches calls on its worker. Only the window thread touches Blood's
// borrowed strings. An action from the reader goes back through the input queue.
#include "shell_linux.h"
#include <gio/gio.h>

#define SPI "org.a11y.atspi."
#define ROOT "/org/a11y/atspi/accessible/"
#define APP ROOT "root"
#define FRAME ROOT "window"
#define REGISTRY SPI "Registry"
#define PROPS "org.freedesktop.DBus.Properties"
#define IS(x,y) (g_strcmp0((x),(y)) == 0)
#define V g_variant_new

typedef struct Node {
    UiA11yNode data;
    char *name, *value, *path;
    struct Node *parent;
    GPtrArray *children;
    int index, caret, anchor;
} Node;

struct UiLinuxA11y {
    GMutex lock;
    GDBusConnection *bus;
    guint filter;
    LinuxShell *shell;
    GVariant *desktop;
    Node *app, *frame;
    GHashTable *ids;
    GPtrArray *order;
    uint64_t focus;
    bool active, ready;
    UiImeCursor cursor;
    int app_id;
};

static GVariant *session_call(const char *iface, const char *method, GVariant *args, const char *type) {
    g_autoptr(GDBusConnection) session = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    g_autoptr(GVariant) owned = args ? g_variant_ref_sink(args) : NULL;
    if (!session) return NULL;
    return g_dbus_connection_call_sync(session, "org.a11y.Bus", "/org/a11y/bus", iface, method,
        owned, G_VARIANT_TYPE(type), G_DBUS_CALL_FLAGS_NO_AUTO_START, 150, NULL, NULL);
}

static GDBusConnection *reader_bus(void) {
    g_autoptr(GVariant) reply = NULL;
    const char *address = getenv("AT_SPI_BUS_ADDRESS");
    if (!address || !*address) {
        reply = session_call("org.a11y.Bus","GetAddress",NULL,"(s)");
        if (!reply) return NULL;
        g_variant_get(reply,"(&s)",&address);
    }
    return g_dbus_connection_new_for_address_sync(address,
        G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
        NULL,NULL,NULL);
}

// Window capabilities are fixed at open. Don't start a service, join the
// accessibility bus or pack any tree updates on an ordinary desktop.
bool ui_linux_reader_enabled(void) {
    const char *address = getenv("AT_SPI_BUS_ADDRESS");
    if (address && *address) return true;
    if (!getenv("DBUS_SESSION_BUS_ADDRESS")) return false;
    g_autoptr(GVariant) reply = session_call(PROPS, "GetAll", V("(s)", "org.a11y.Status"), "(a{sv})");
    if (!reply) return false;
    g_autoptr(GVariant) status = g_variant_get_child_value(reply, 0);
    gboolean enabled = FALSE;
    g_variant_lookup(status, "ScreenReaderEnabled", "b", &enabled);
    if (enabled) return true;
    // Some desktops only advertise general accessibility. In that case
    // check for registered listeners before asking Blood to pack deltas.
    if (!g_variant_lookup(status, "IsEnabled", "b", &enabled) || !enabled) return false;
    g_autoptr(GDBusConnection) bus = reader_bus();
    if (!bus) return false;
    g_autoptr(GVariant) events = g_dbus_connection_call_sync(bus, REGISTRY,
        "/org/a11y/atspi/registry", REGISTRY, "GetRegisteredEvents", NULL,
        G_VARIANT_TYPE("(a(ss))"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 150, NULL, NULL);
    if (!events) return false;
    g_autoptr(GVariant) list = g_variant_get_child_value(events, 0);
    return g_variant_n_children(list) != 0;
}

static Node *node(char *path) {
    Node *n = g_new0(Node, 1);
    n->path = path;
    n->children = g_ptr_array_new();
    return n;
}

static void release(Node *n) {
    g_ptr_array_unref(n->children);
    g_free(n->name);
    g_free(n->value);
    g_free(n->path);
    g_free(n);
}

static void append(Node *parent, Node *n) {
    n->parent = parent;
    n->index = parent->children->len;
    g_ptr_array_add(parent->children, n);
}

static Node *lookup(UiLinuxA11y *a, uint64_t id) {
    return g_hash_table_lookup(a->ids, &id);
}

static GVariant *ref(UiLinuxA11y *a, Node *n) {
    if (!n) return V("(so)", "", "/org/a11y/atspi/null");
    return V("(so)", g_dbus_connection_get_unique_name(a->bus), n->path);
}

// Stable AT-SPI wire numbers. The development headers are not a build dependency.
typedef struct { unsigned number; const char *name; } Role;
static Role content_role(unsigned kind) {
    static const Role roles[] = {
        [UI_A11Y_ROLE_GROUP] = {39,"panel"}, [UI_A11Y_ROLE_GRID] = {55,"table"},
        [UI_A11Y_ROLE_SCROLL_VIEW] = {49,"scroll pane"}, [UI_A11Y_ROLE_LIST] = {31,"list"},
        [UI_A11Y_ROLE_LIST_ITEM] = {32,"list item"}, [UI_A11Y_ROLE_HEADING] = {83,"heading"},
        [UI_A11Y_ROLE_LABEL] = {29,"label"}, [UI_A11Y_ROLE_BUTTON] = {43,"push button"},
        [UI_A11Y_ROLE_TEXT_FIELD] = {79,"entry"}, [UI_A11Y_ROLE_SWITCH] = {7,"check box"},
        [UI_A11Y_ROLE_DIALOG] = {16,"dialog"}, [UI_A11Y_ROLE_EMBED] = {78,"embedded"},
        [UI_A11Y_ROLE_RADIO_BUTTON] = {44,"radio button"}, [UI_A11Y_ROLE_IMAGE] = {27,"image"}
    };
    return roles[kind < G_N_ELEMENTS(roles) ? kind : 0];
}

static Role role(UiLinuxA11y *a, Node *n) {
    if (n == a->app) return (Role){75,"application"};
    if (n == a->frame) return (Role){23,"frame"};
    return content_role(n->data.role);
}

// auto.look.area paints its own text. Its semantic value starts with the
// caret and selection anchor in UTF-8 bytes, followed by a newline.
#define PAINTED_FIELD 64u
static bool multiline(Node *n) { return n->data.flags & PAINTED_FIELD; }
static bool field(Node *n) { return n->data.role == UI_A11Y_ROLE_TEXT_FIELD; }
static bool checkable(Node *n) {
    return n->data.role == UI_A11Y_ROLE_SWITCH || n->data.role == UI_A11Y_ROLE_RADIO_BUTTON;
}
static bool button(Node *n) { return checkable(n) || n->data.role == UI_A11Y_ROLE_BUTTON; }

static GVariant *states(UiLinuxA11y *a, Node *n) {
    uint8_t flags = n->data.flags;
    uint64_t bits = (1u<<25) | (1u<<30); // showing, visible
    if (n == a->frame && a->active) bits |= 1u<<1;
    if (!(flags & UI_A11Y_FLAG_DISABLED)) bits |= (1u<<8) | (1u<<24); // enabled, sensitive
    if (button(n) || field(n)) bits |= 1u<<11;
    if (a->active && a->focus && a->focus == n->data.id) bits |= 1u<<12;
    if (flags & UI_A11Y_FLAG_CHECKED) bits |= 1u<<4;
    if (flags & UI_A11Y_FLAG_EXPANDED) bits |= 1u<<10;
    if (flags & UI_A11Y_FLAG_SELECTABLE) bits |= 1u<<22;
    if (flags & UI_A11Y_FLAG_SELECTED) bits |= 1u<<23;
    if (checkable(n)) bits |= 1ull<<41;
    if (field(n)) {
        bits |= (multiline(n) ? 1u<<17 : 1u<<26) | (1ull<<38); // line mode, selectable text
        bits |= flags & UI_A11Y_FLAG_READ_ONLY ? 1ull<<43 : 1u<<7;
    }
    return V("(@au)", g_variant_new_fixed_array(G_VARIANT_TYPE_UINT32,
        (uint32_t[]){bits, bits>>32}, 2, sizeof(uint32_t)));
}

// ImeCursor counts UTF-16 code units. Text offsets and event lengths count
// Unicode code points, including a supplementary character just once.
static int offset(const char *s, uint32_t units) {
    int pos = 0;
    while (*s && units) {
        unsigned width = g_utf8_get_char(s) > 0xffff ? 2 : 1;
        if (width > units) break;
        units -= width;
        pos++;
        s = g_utf8_next_char(s);
    }
    return pos;
}

static int caret(UiLinuxA11y *a, Node *n) {
    if (multiline(n)) return n->caret;
    return field(n) && a->focus == n->data.id ? offset(n->value, a->cursor.sel_end) : 0;
}

static GVariant *property(UiLinuxA11y *a, Node *n, const char *iface, const char *key) {
    if (IS(iface, SPI "Accessible")) {
        if (IS(key,"Name")) return V("s", n->name);
        if (IS(key,"Description")) return V("s", button(n) && !IS(n->value,n->name) ? n->value : "");
        if (IS(key,"Parent")) return n == a->app ? a->desktop : ref(a,n->parent);
        if (IS(key,"ChildCount")) return V("i", n->children->len);
        if (IS(key,"AccessibleId")) return V("s", n->path + strlen(ROOT));
        if (IS(key,"Locale")) return V("s", g_get_language_names()[0]);
    } else if (IS(iface, SPI "Application") && n == a->app) {
        if (IS(key,"ToolkitName")) return V("s","Blood");
        if (IS(key,"Version")) return V("s","0.0.28");
        if (IS(key,"AtspiVersion")) return V("s","2.1");
        if (IS(key,"Id")) return V("i",a->app_id);
    } else if (IS(iface, SPI "Text") && field(n)) {
        if (IS(key,"CharacterCount")) return V("i",(int)g_utf8_strlen(n->value,-1));
        if (IS(key,"CaretOffset")) return V("i",caret(a,n));
    } else if (IS(iface, SPI "Action") && button(n) && IS(key,"NActions")) return V("i",1);
    return NULL;
}

static GVariant *accessible(UiLinuxA11y *a, Node *n, const char *op, GVariant *args) {
    if (IS(op,"GetRole")) return V("(u)",role(a,n).number);
    if (IS(op,"GetRoleName") || IS(op,"GetLocalizedRoleName")) return V("(s)",role(a,n).name);
    if (IS(op,"GetState")) return states(a,n);
    if (IS(op,"GetApplication")) return V("(@(so))",ref(a,a->app));
    if (IS(op,"GetIndexInParent")) return V("(i)",n->index);
    if (IS(op,"GetRelationSet")) return V("(a(ua(so)))",NULL);
    if (IS(op,"GetInterfaces")) {
        const char *names[5] = {SPI "Accessible", SPI "Component"};
        if (n == a->app) names[1] = SPI "Application";
        if (field(n)) names[2] = SPI "Text";
        if (button(n)) names[2] = SPI "Action";
        return V("(^as)",names);
    }
    if (IS(op,"GetAttributes")) {
        GVariantBuilder b;
        g_variant_builder_init(&b,G_VARIANT_TYPE("a{ss}"));
        if (n->data.pos_in_set) {
            g_autofree char *pos = g_strdup_printf("%u",n->data.pos_in_set);
            g_autofree char *size = g_strdup_printf("%u",n->data.set_size);
            g_variant_builder_add(&b,"{ss}","posinset",pos);
            g_variant_builder_add(&b,"{ss}","setsize",size);
        }
        return V("(a{ss})",&b);
    }
    if (IS(op,"GetChildren")) {
        GVariantBuilder b;
        g_variant_builder_init(&b,G_VARIANT_TYPE("a(so)"));
        for (guint i=0; i<n->children->len; i++)
            g_variant_builder_add_value(&b,ref(a,n->children->pdata[i]));
        return V("(a(so))",&b);
    }
    if (IS(op,"GetChildAtIndex") && args && g_variant_is_of_type(args,G_VARIANT_TYPE("(i)"))) {
        int i;
        g_variant_get(args,"(i)",&i);
        return V("(@(so))",ref(a,(guint)i < n->children->len ? n->children->pdata[i] : NULL));
    }
    return NULL;
}

static GVariant *text_call(UiLinuxA11y *a, Node *n, const char *op, GVariant *args) {
    const char *s = n->value;
    int len = g_utf8_strlen(s,-1), start, end;
    int lo = a->focus == n->data.id ? offset(s,a->cursor.sel_start) : 0, hi = caret(a,n);
    if (multiline(n)) { lo = MIN(n->caret,n->anchor); hi = MAX(n->caret,n->anchor); }
    if (IS(op,"GetNSelections")) return V("(i)",lo != hi);
    if (IS(op,"GetSelection")) return V("(ii)",lo,hi);
    if (IS(op,"GetText") && args && g_variant_is_of_type(args,G_VARIANT_TYPE("(ii)"))) {
        g_variant_get(args,"(ii)",&start,&end);
        start = CLAMP(start,0,len);
        end = end == -1 ? len : CLAMP(end,start,len);
        g_autofree char *part = g_utf8_substring(s,start,end);
        return V("(s)",part);
    }
    if (IS(op,"GetCharacterAtOffset") && args && g_variant_is_of_type(args,G_VARIANT_TYPE("(i)"))) {
        g_variant_get(args,"(i)",&start);
        return V("(i)",start >= 0 && start < len ? g_utf8_get_char(g_utf8_offset_to_pointer(s,start)) : 0);
    }
    if ((IS(op,"GetStringAtOffset") || IS(op,"GetTextAtOffset")) && args &&
        g_variant_is_of_type(args,G_VARIANT_TYPE("(iu)"))) {
        unsigned unit;
        g_variant_get(args,"(iu)",&start,&unit);
        start = CLAMP(start,0,len);
        end = start < len ? start+1 : len;
        if (unit == 1) {
            const char *p = g_utf8_offset_to_pointer(s,start), *q = p;
            while (start && !g_unichar_isspace(g_utf8_get_char(g_utf8_prev_char(p)))) {
                p = g_utf8_prev_char(p);
                start--;
            }
            while (*q && !g_unichar_isspace(g_utf8_get_char(q))) q = g_utf8_next_char(q);
            end = g_utf8_pointer_to_offset(s,q);
        } else if (unit) {
            const char *p = g_utf8_offset_to_pointer(s,start);
            const char *q = strchr(p,'\n');
            while (p > s && p[-1] != '\n') p--;
            start = g_utf8_pointer_to_offset(s,p);
            end = q ? g_utf8_pointer_to_offset(s,q+1) : len;
        }
        g_autofree char *part = g_utf8_substring(s,start,end);
        return V("(sii)",part,start,end);
    }
    return NULL;
}

static GVariant *call(UiLinuxA11y *a, Node *n, const char *iface, const char *op, GVariant *args) {
    if (IS(iface,PROPS) && args) {
        const char *type, *key;
        if (IS(op,"Get") && g_variant_is_of_type(args,G_VARIANT_TYPE("(ss)"))) {
            g_variant_get(args,"(&s&s)",&type,&key);
            GVariant *value = property(a,n,type,key);
            return value ? V("(v)",value) : NULL;
        }
        if (IS(op,"Set") && g_variant_is_of_type(args,G_VARIANT_TYPE("(ssv)"))) {
            g_autoptr(GVariant) value = NULL;
            g_variant_get(args,"(&s&sv)",&type,&key,&value);
            if (n == a->app && IS(type,SPI "Application") && IS(key,"Id") &&
                g_variant_is_of_type(value,G_VARIANT_TYPE_INT32)) {
                a->app_id = g_variant_get_int32(value);
                return V("()");
            }
        }
    }
    if (IS(iface,SPI "Accessible")) return accessible(a,n,op,args);
    if (IS(iface,SPI "Text") && field(n)) return text_call(a,n,op,args);
    if (IS(iface,SPI "Component")) {
        int x = 0, y = 0;
        for (Node *p=n; p; p=p->parent) { x += p->data.x; y += p->data.y; }
        if (IS(op,"GetExtents")) return V("((iiii))",x,y,(int)n->data.w,(int)n->data.h);
        if (IS(op,"GetPosition")) return V("(ii)",x,y);
        if (IS(op,"GetSize")) return V("(ii)",(int)n->data.w,(int)n->data.h);
        if (IS(op,"GrabFocus")) {
            bool ok = (button(n) || field(n)) && !(n->data.flags & UI_A11Y_FLAG_DISABLED);
            if (ok) ui_linux_reader_action(a->shell,UI_A11Y_ACT_FOCUS,n->data.id);
            return V("(b)",ok);
        }
    }
    if (IS(iface,SPI "Action") && button(n)) {
        const char *name = checkable(n) ? "toggle" : "click";
        if (IS(op,"GetName") || IS(op,"GetLocalizedName")) return V("(s)",name);
        if (IS(op,"GetDescription") || IS(op,"GetKeyBinding")) return V("(s)","");
        if (IS(op,"DoAction") && args && g_variant_is_of_type(args,G_VARIANT_TYPE("(i)"))) {
            int i;
            g_variant_get(args,"(i)",&i);
            bool ok = i == 0 && !(n->data.flags & UI_A11Y_FLAG_DISABLED);
            if (ok) ui_linux_reader_action(a->shell,UI_A11Y_ACT_PRESS,n->data.id);
            return V("(b)",ok);
        }
    }
    return NULL;
}

static GDBusMessage *dispatch(GDBusConnection *bus, GDBusMessage *msg, gboolean incoming, gpointer data) {
    if (!incoming || g_dbus_message_get_message_type(msg) != G_DBUS_MESSAGE_TYPE_METHOD_CALL) return msg;
    UiLinuxA11y *a = data;
    const char *path = g_dbus_message_get_path(msg);
    const char *op = g_dbus_message_get_member(msg);
    const char *iface = g_dbus_message_get_interface(msg);
    GVariant *args = g_dbus_message_get_body(msg);
    g_mutex_lock(&a->lock);
    Node *n = NULL;
    if (IS(path,APP)) n = a->app;
    else if (IS(path,FRAME)) n = a->frame;
    else if (g_str_has_prefix(path,ROOT)) n = lookup(a,g_ascii_strtoull(path+strlen(ROOT),NULL,10));
    GVariant *body = NULL;
    if (IS(path,"/org/a11y/atspi/cache") && IS(iface,SPI "Cache") && IS(op,"GetItems"))
        body = V("(a((so)(so)(so)iiassusau))",NULL);
    else if (n && a->shell) body = call(a,n,iface,op,args);
    g_mutex_unlock(&a->lock);
    GDBusMessage *reply;
    if (body) {
        reply = g_dbus_message_new_method_reply(msg);
        g_dbus_message_set_body(reply,body);
    } else {
        reply = g_dbus_message_new_method_error_literal(msg,n ? "org.freedesktop.DBus.Error.UnknownMethod" :
            "org.freedesktop.DBus.Error.UnknownObject",op);
    }
    g_dbus_connection_send_message(bus,reply,G_DBUS_SEND_MESSAGE_FLAGS_NONE,NULL,NULL);
    g_object_unref(reply);
    g_object_unref(msg);
    return NULL;
}

static void event(UiLinuxA11y *a, Node *n, const char *member, const char *detail, int x, int y, GVariant *value) {
    g_dbus_connection_emit_signal(a->bus,NULL,n->path,SPI "Event.Object",member,
        V("(siiva{sv})",detail,x,y,value ? value : V("i",0),NULL),NULL);
}

static void focus(UiLinuxA11y *a, bool on) {
    Node *n = lookup(a,a->focus);
    if (n) event(a,n,"StateChanged","focused",on,0,NULL);
}

static void activate(UiLinuxA11y *a, bool on) {
    g_dbus_connection_emit_signal(a->bus,NULL,FRAME,SPI "Event.Window",on ? "Activate" : "Deactivate",
        V("(siiva{sv})","",0,0,V("s",a->frame->name),NULL),NULL);
    event(a,a->frame,"StateChanged","active",on,0,NULL);
    focus(a,on);
}

void ui_linux_reader_window(UiLinuxA11y *a, const char *title, bool active) {
    g_mutex_lock(&a->lock);
    if (!IS(title,a->frame->name)) {
        g_free(a->frame->name);
        a->frame->name = g_strdup(title);
        event(a,a->frame,"PropertyChange","accessible-name",0,0,V("s",title));
    }
    if (active != a->active) {
        a->active = active;
        if (a->ready) activate(a,active);
    }
    g_mutex_unlock(&a->lock);
}

void ui_linux_reader_cursor(UiLinuxA11y *a, UiImeCursor cursor) {
    g_mutex_lock(&a->lock);
    Node *n = lookup(a,a->focus);
    UiImeCursor old = a->cursor;
    a->cursor = cursor;
    if (cursor.active && n && field(n) && !multiline(n)) {
        if (!old.active || cursor.sel_end != old.sel_end)
            event(a,n,"TextCaretMoved","",caret(a,n),0,NULL);
        if ((old.sel_start != old.sel_end || cursor.sel_start != cursor.sel_end) &&
            (old.sel_start != cursor.sel_start || old.sel_end != cursor.sel_end))
            event(a,n,"TextSelectionChanged","",0,0,NULL);
    }
    g_mutex_unlock(&a->lock);
}

// Trim a shared prefix and suffix at character boundaries. Report just the
// replacement, even when one frame contains both a deletion and an insertion.
static void edited(UiLinuxA11y *a, Node *n, const char *old, const char *now) {
    int at = 0;
    while (*old && *now && g_utf8_get_char(old) == g_utf8_get_char(now)) {
        old = g_utf8_next_char(old);
        now = g_utf8_next_char(now);
        at++;
    }
    const char *p = old+strlen(old), *q = now+strlen(now);
    while (p > old && q > now && g_utf8_get_char(g_utf8_prev_char(p)) == g_utf8_get_char(g_utf8_prev_char(q))) {
        p = g_utf8_prev_char(p);
        q = g_utf8_prev_char(q);
    }
    if (p > old) {
        g_autofree char *part = g_strndup(old,p-old);
        event(a,n,"TextChanged","delete",at,g_utf8_strlen(part,-1),V("s",part));
    }
    if (q > now) {
        g_autofree char *part = g_strndup(now,q-now);
        event(a,n,"TextChanged","insert",at,g_utf8_strlen(part,-1),V("s",part));
    }
}

static char *slice(const uint8_t *bytes, uint64_t len, uint32_t start, uint32_t count) {
    if (!bytes || start > len || count > len-start) return g_strdup("");
    return g_utf8_make_valid((const char *)bytes+start,count);
}

static void changed(UiLinuxA11y *a, Node *n, UiA11yNode d, const uint8_t *bytes, uint64_t len) {
    char *name = slice(bytes,len,d.label_at,d.label_len);
    char *value = slice(bytes,len,d.value_at,d.value_len);
    int at = 0, anchor = 0;
    if (d.flags & PAINTED_FIELD) {
        char *middle, *end;
        uint64_t head = g_ascii_strtoull(value,&middle,10);
        uint64_t other = g_ascii_strtoull(middle,&end,10);
        if (*middle == ' ' && *end == '\n') {
            char *body = end+1;
            size_t size = strlen(body);
            at = g_utf8_strlen(body,MIN(size,head));
            anchor = g_utf8_strlen(body,MIN(size,other));
            memmove(value,body,size+1);
            d.role = UI_A11Y_ROLE_TEXT_FIELD;
        }
    }
    if (n->name) {
        // The row around a disabled button becomes the live button itself.
        // Readers may cache the old panel role even after its child disappears.
        if (d.role != n->data.role)
            event(a,n,"PropertyChange","accessible-role",0,0,V("u",content_role(d.role).number));
        if (!IS(name,n->name)) event(a,n,"PropertyChange","accessible-name",0,0,V("s",name));
        if (field(n) && !IS(value,n->value)) edited(a,n,n->value,value);
        if (multiline(n) && n->data.id == a->focus) {
            if (at != n->caret) event(a,n,"TextCaretMoved","",at,0,NULL);
            if ((at != anchor || n->caret != n->anchor) && (at != n->caret || anchor != n->anchor))
                event(a,n,"TextSelectionChanged","",0,0,NULL);
        }
        unsigned delta = n->data.flags ^ d.flags;
        if (delta & UI_A11Y_FLAG_CHECKED) event(a,n,"StateChanged","checked",!!(d.flags & UI_A11Y_FLAG_CHECKED),0,NULL);
        if (delta & UI_A11Y_FLAG_SELECTED) event(a,n,"StateChanged","selected",!!(d.flags & UI_A11Y_FLAG_SELECTED),0,NULL);
        if (delta & UI_A11Y_FLAG_DISABLED) {
            bool enabled = !(d.flags & UI_A11Y_FLAG_DISABLED);
            event(a,n,"StateChanged","enabled",enabled,0,NULL);
            event(a,n,"StateChanged","sensitive",enabled,0,NULL);
        }
    }
    g_free(n->name);
    g_free(n->value);
    n->name = name;
    n->value = value;
    n->data = d;
    n->caret = at;
    n->anchor = anchor;
}

bool ui_linux_a11y_update(UiLinuxA11y *a, const UiA11yNode *nodes, uint64_t count,
    const uint64_t *removed, uint64_t lost, const uint8_t *bytes, uint64_t len,
    uint64_t id, bool moved) {
    g_mutex_lock(&a->lock);
    if (moved && a->active) focus(a,false);
    // A new run ends at the next surviving id. A permutation arrives in full.
    for (uint64_t i=0; i<lost; i++) {
        Node *n = lookup(a,removed[i]);
        if (n && n->parent && n->index >= 0) event(a,n->parent,"ChildrenChanged","remove",n->index,0,ref(a,n));
    }
    for (uint64_t i=0; i<lost; i++) {
        Node *n = lookup(a,removed[i]);
        if (!n) continue;
        g_ptr_array_remove(a->order,n);
        g_hash_table_remove(a->ids,&removed[i]);
    }
    guint survivors = 0;
    for (uint64_t i=0; i<count; i++) if (lookup(a,nodes[i].id)) survivors++;
    bool full = survivors == a->order->len;
    if (full) g_ptr_array_set_size(a->order,count);
    guint pos = a->order->len;
    for (uint64_t i=count; i>0; i--) {
        UiA11yNode d = nodes[i-1];
        Node *n = lookup(a,d.id);
        if (!n) {
            n = node(g_strdup_printf(ROOT "%" G_GUINT64_FORMAT,d.id));
            n->index = -1;
            n->data.id = d.id;
            g_hash_table_insert(a->ids,&n->data.id,n);
        }
        changed(a,n,d,bytes,len);
        if (full) a->order->pdata[i-1] = n;
        else if (!g_ptr_array_find(a->order,n,&pos)) g_ptr_array_insert(a->order,pos,n);
    }
    if (count || lost) {
        g_ptr_array_set_size(a->frame->children,0);
        for (guint i=0; i<a->order->len; i++) {
            Node *n = a->order->pdata[i];
            g_ptr_array_set_size(n->children,0);
            Node *parent = lookup(a,n->data.parent);
            bool added = n->index < 0;
            // Icon fonts use the private-use area. A button already speaks
            // its label, so the glyphs and repeated caption are decoration.
            if (n->data.role == UI_A11Y_ROLE_LABEL) {
                gunichar c = g_utf8_get_char(n->name);
                bool icon = c >= 0xe000 && c <= 0xf8ff && !*g_utf8_next_char(n->name);
                Node *owner = parent;
                while (owner && !button(owner)) owner = owner->parent;
                if (icon || (owner && IS(owner->name,n->name))) {
                    n->parent = parent;
                    n->index = -1;
                    continue;
                }
            }
            append(parent ? parent : a->frame,n);
            if (added && a->ready) event(a,n->parent,"ChildrenChanged","add",n->index,0,ref(a,n));
        }
    }
    if (moved) a->focus = id;
    if (!a->ready) {
        a->ready = true;
        if (a->active) activate(a,true);
    } else if (moved && a->active) focus(a,true);
    g_mutex_unlock(&a->lock);
    return true;
}

bool ui_linux_a11y_announce(UiLinuxA11y *a, const uint8_t *text, uint64_t len, bool polite) {
    g_autofree char *message = g_utf8_make_valid((const char *)text,len);
    event(a,a->frame,"Announcement","",polite ? 1 : 2,0,V("s",message));
    return true;
}

// The filter's final reference outlives any call already on the GDBus worker.
static void finish(gpointer data) {
    UiLinuxA11y *a = data;
    release(a->frame);
    release(a->app);
    g_hash_table_unref(a->ids);
    g_ptr_array_unref(a->order);
    g_variant_unref(a->desktop);
    g_mutex_clear(&a->lock);
    g_free(a);
}

void ui_linux_a11y_destroy(UiLinuxA11y *a) {
    if (!a) return;
    GDBusConnection *bus = a->bus;
    g_mutex_lock(&a->lock);
    a->shell = NULL;
    g_mutex_unlock(&a->lock);
    g_dbus_connection_remove_filter(bus,a->filter);
    g_dbus_connection_close(bus,NULL,NULL,NULL);
    g_object_unref(bus);
}

UiLinuxA11y *ui_linux_a11y_create(LinuxShell *s) {
    GDBusConnection *bus = reader_bus();
    if (!bus) return NULL;
    UiLinuxA11y *a = g_new0(UiLinuxA11y,1);
    g_mutex_init(&a->lock);
    a->shell = s;
    a->bus = bus;
    a->active = s->focused;
    a->order = g_ptr_array_new();
    a->ids = g_hash_table_new_full(g_int64_hash,g_int64_equal,NULL,(GDestroyNotify)release);
    a->app = node(g_strdup(APP));
    a->frame = node(g_strdup(FRAME));
    a->frame->name = g_strdup(s->title);
    a->app->name = g_strdup(s->title);
    a->frame->data.w = s->w_pt;
    a->frame->data.h = s->h_pt;
    append(a->app,a->frame);
    a->desktop = g_variant_ref_sink(V("(so)",REGISTRY,APP));
    a->filter = g_dbus_connection_add_filter(bus,dispatch,a,finish);
    g_autoptr(GVariant) root = g_dbus_connection_call_sync(bus,REGISTRY,APP,SPI "Socket","Embed",
        V("(@(so))",ref(a,a->app)),G_VARIANT_TYPE("((so))"),G_DBUS_CALL_FLAGS_NONE,500,NULL,NULL);
    if (!root) { ui_linux_a11y_destroy(a); return NULL; }
    g_mutex_lock(&a->lock);
    g_variant_unref(a->desktop);
    a->desktop = g_variant_get_child_value(root,0);
    g_mutex_unlock(&a->lock);
    return a;
}
