#include "pane.hpp"
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QTimer>
#ifdef Q_OS_WIN
#include "windows.hpp"
#elif defined(TELETABS_X11)
#include <xcb/xcb.h>
#include <cstdlib>

namespace {
template <class T> auto reply(T *value) { return std::unique_ptr<T, decltype(&free)>(value, &free); }
} // namespace
#endif

struct Pane::Native {
#ifdef Q_OS_WIN
    WindowsHost win;
#elif defined(TELETABS_X11)
    xcb_connection_t *c = nullptr;
    xcb_window_t root = 0, child = 0, pane = 0;
    xcb_atom_t pidAtom = 0;
    int x = 0, y = 0, width = 0, height = 0;
    ~Native() {
        if (c) xcb_disconnect(c);
    }

    bool init() {
        if (c) return !xcb_connection_has_error(c) && pidAtom;
        int screen = 0;
        c = xcb_connect(nullptr, &screen);
        if (!c || xcb_connection_has_error(c)) return false;
        auto it = xcb_setup_roots_iterator(xcb_get_setup(c));
        while (screen-- > 0)
            xcb_screen_next(&it);
        root = it.data->root;
        constexpr char prop[] = "_NET_WM_PID";
        auto atom = reply(xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, sizeof(prop) - 1, prop), nullptr));
        if (atom) pidAtom = atom->atom;
        return pidAtom != 0;
    }

    bool ok(xcb_void_cookie_t cookie) {
        return !reply(xcb_request_check(c, cookie)) && !xcb_connection_has_error(c);
    }

    // Some window managers put the client inside a decoration frame.
    xcb_window_t find(xcb_window_t parent, uint32_t pid, int depth = 0) {
        auto tree = reply(xcb_query_tree_reply(c, xcb_query_tree(c, parent), nullptr));
        if (!tree) return 0;
        auto children = xcb_query_tree_children(tree.get());
        for (int i = xcb_query_tree_children_length(tree.get()) - 1; i >= 0; --i) {
            auto w = children[i];
            auto attr = reply(xcb_get_window_attributes_reply(c, xcb_get_window_attributes(c, w), nullptr));
            if (!attr || attr->map_state != XCB_MAP_STATE_VIEWABLE || attr->override_redirect) continue;
            auto p = reply(xcb_get_property_reply(
                c, xcb_get_property(c, 0, w, pidAtom, XCB_ATOM_CARDINAL, 0, 1), nullptr));
            if (p && p->format == 32 && xcb_get_property_value_length(p.get()) == 4) {
                if (*static_cast<uint32_t *>(xcb_get_property_value(p.get())) != pid) continue;
                auto g = reply(xcb_get_geometry_reply(c, xcb_get_geometry(c, w), nullptr));
                if (!g || g->width < 240 || g->height < 200) continue;
                auto pos = reply(
                    xcb_translate_coordinates_reply(c, xcb_translate_coordinates(c, w, root, 0, 0), nullptr));
                if (!pos) continue;
                x = pos->dst_x;
                y = pos->dst_y;
                width = g->width;
                height = g->height;
                return w;
            }
            if (!depth)
                if (auto match = find(w, pid, 1)) return match;
        }
        return 0;
    }
#endif
};

Pane::Pane(QWidget *parent) : QWidget(parent), native(std::make_unique<Native>()) {}
Pane::~Pane() { detach(); }

bool Pane::supported() {
#ifdef Q_OS_WIN
    return QApplication::platformName() == "windows";
#elif defined(TELETABS_X11)
    return QApplication::platformName() == "xcb" && qEnvironmentVariable("XDG_SESSION_TYPE") != "wayland";
#else
    return false;
#endif
}

bool Pane::attached() const {
#ifdef Q_OS_WIN
    return native->win.ownsClient();
#elif defined(TELETABS_X11)
    auto &n = *native;
    if (!n.child) return false;
    auto tree = reply(xcb_query_tree_reply(n.c, xcb_query_tree(n.c, n.child), nullptr));
    return tree && tree->parent == n.pane;
#else
    return false;
#endif
}

bool Pane::connectWindow(const QString &program, qint64 pid) {
    if (!supported() || attached()) return false;
#ifdef Q_OS_WIN
    auto &w = native->win;
    w.exe = QDir::toNativeSeparators(program).toStdWString();
    w.pid = static_cast<DWORD>(pid);
    Candidate candidate{w.exe, w.pid};
    auto client = candidate.find();
    if (!client) return false;
    w.pane = reinterpret_cast<HWND>(winId());
    if (!w.attach(client)) return false;
#elif defined(TELETABS_X11)
    auto &n = *native;
    if (pid <= 0 || QFileInfo(QString("/proc/%1/exe").arg(pid)).canonicalFilePath() != program || !n.init())
        return false;
    auto client = n.find(n.root, static_cast<uint32_t>(pid));
    if (!client) return false;
    n.pane = static_cast<xcb_window_t>(winId());
    // The X server reparents this foreign window if our connection disappears.
    if (!n.ok(xcb_change_save_set_checked(n.c, XCB_SET_MODE_INSERT, client))) return false;
    if (!n.ok(xcb_reparent_window_checked(n.c, client, n.pane, 0, 0))) {
        xcb_change_save_set(n.c, XCB_SET_MODE_DELETE, client);
        xcb_flush(n.c);
        return false;
    }
    n.child = client;
    xcb_map_window(n.c, client);
#else
    Q_UNUSED(program)
    Q_UNUSED(pid)
    return false;
#endif
    fit();
    return attached();
}

void Pane::fit() {
    if (!attached()) return;
#ifdef Q_OS_WIN
    native->win.fit();
    RedrawWindow(native->win.client, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
#elif defined(TELETABS_X11)
    auto &n = *native;
    const uint32_t size[] = {uint32_t(qMax(1, qRound(width() * devicePixelRatioF()))),
                             uint32_t(qMax(1, qRound(height() * devicePixelRatioF())))};
    xcb_configure_window(n.c, n.child, XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, size);
    xcb_flush(n.c);
#endif
}

void Pane::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    fit();
}
void Pane::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    QTimer::singleShot(150, this, [this] { fit(); });
    QTimer::singleShot(500, this, [this] { fit(); });
}

bool Pane::detach() {
#ifdef Q_OS_WIN
    return native->win.release();
#elif defined(TELETABS_X11)
    auto &n = *native;
    if (attached()) {
        xcb_unmap_window(n.c, n.child);
        if (!n.ok(xcb_reparent_window_checked(n.c, n.child, n.root, n.x, n.y))) {
            xcb_map_window(n.c, n.child);
            xcb_flush(n.c);
            return false;
        }
        uint32_t size[] = {uint32_t(n.width), uint32_t(n.height)};
        xcb_configure_window(n.c, n.child, XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, size);
        xcb_change_save_set(n.c, XCB_SET_MODE_DELETE, n.child);
        xcb_map_window(n.c, n.child);
        xcb_flush(n.c);
    }
    n.child = 0;
    return true;
#else
    return true;
#endif
}
