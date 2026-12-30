// The shell itself: menu bar, dock, Control Center, Spotlight, settings, widgets.
// Everything is redrawn from state each time it changes (immediate mode).
#include "app.h"
#include <shellapi.h>
#include <cwctype>
#include <set>

App g;

// ----------------------------------------------------------------- springs
namespace { struct Spring { float v, vel; }; std::unordered_map<std::string, Spring> springs; }

float App::anim(const std::string& id, float target, float k, float c) {
    auto it = springs.find(id);
    if (it == springs.end()) { springs[id] = {target, 0}; return target; }
    Spring& s = it->second;
    for (int i = 0; i < 4; i++) {
        float h = dt / 4;
        s.vel += ((target - s.v) * k - s.vel * c) * h;
        s.v += s.vel * h;
    }
    float unit = std::max(0.001f, fabsf(target) * 0.0008f);
    if (fabsf(s.v - target) < unit && fabsf(s.vel) < unit * 20) s = {target, 0};
    else if (building) building->dirty = true;
    return s.v;
}
void App::setAnim(const std::string& id, float v, float vel) { springs[id] = {v, vel}; redraw(); }

void App::updateTheme() {
    bool d = set.theme == 2 || (set.theme == 0 && sys::windowsUsesDark());
    // For menus and windows. Clear glass (menu bar, dock, widgets, Control Center) always carries white.
    if (d) th = {true, rgb(0xF6F7F9), rgb(0xF6F7F9, .72f), rgb(0xF6F7F9, .48f), rgb(0xFFFFFF, .10f), rgb(0xFFFFFF, .18f),
                 rgb(0xFFFFFF, .14f), rgb(0x3D9BFF), rgb(0x14171C), rgb(0x1B1E24)};
    else th = {false, rgb(0x15181D), rgb(0x15181D, .70f), rgb(0x15181D, .50f), rgb(0x0B1220, .055f), rgb(0x0B1220, .10f),
               rgb(0x0B1220, .12f), rgb(0x0A6CFF), rgb(0xC3C8D2), rgb(0xFFFFFF)};
    redraw();
}

namespace shell {
namespace {
const float kBarH = 44;
const Color kWhite = rgb(0xFFFFFF);
Color dim(float a) { return rgb(0xFFFFFF, a); }
Rect controlAt;                 // the menu bar button the Control Center runs out of
ULONGLONG hudUntil = 0;         // volume popup
std::vector<MenuItem> menu;
float menuX = 0, menuY = 0;
bool menuAbove = false;
wstring query;
int selected = 0;
struct Result { wstring title, sub, path; const char* icon; std::function<void()> run; };
std::vector<Result> results;
HWND beforeSearch = nullptr;

void saveSoon() {   // sliders fire constantly: write once they settle
    static UINT_PTR id = 0;
    id = SetTimer(nullptr, id, 500, [](HWND, UINT, UINT_PTR t, DWORD) { KillTimer(nullptr, t); id = 0; g.set.save(); });
}
wstring lower(wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
wstring baseName(const wstring& p) { return lower(p.substr(p.find_last_of(L"\\/") + 1)); }
bool sameApp(const wstring& a, const wstring& b) { return !a.empty() && (_wcsicmp(a.c_str(), b.c_str()) == 0 || baseName(a) == baseName(b)); }
void keyChord(std::initializer_list<WORD> keys) {
    std::vector<INPUT> in;
    for (WORD k : keys) { INPUT i{}; i.type = INPUT_KEYBOARD; i.ki.wVk = k; in.push_back(i); }
    for (size_t n = in.size(); n-- > 0;) { INPUT i = in[n]; i.ki.dwFlags = KEYEVENTF_KEYUP; in.push_back(i); }
    SendInput((UINT)in.size(), in.data(), sizeof(INPUT));
}
wstring timeText(const wchar_t* fmt = nullptr) {
    wchar_t b[64];
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, nullptr, fmt, b, 64);
    return b;
}
wstring dateText(const wchar_t* fmt) {
    wchar_t b[64];
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, nullptr, fmt, b, 64, nullptr);
    return b;
}

// ------------------------------------------------------------- small parts
void slider(Surface& s, const std::string& id, const Rect& r, float v, std::function<void(float)> set) {
    auto& t = g.th;
    float x = r.x + 8, w = r.w - 16, y = r.cy();
    float grow = g.anim("k." + id, g.hover(id) || g.activeId == id ? 1.f : 0.f, 600, 40);
    ui::fill({x, y - 2, w, 4}, 2, t.dark ? rgb(0xFFFFFF, .20f) : rgb(0x0B1220, .16f));
    ui::fill({x, y - 2, w * v, 4}, 2, t.accent);
    ui::circle(x + w * v, y + 1, 8 + grow, rgb(0, .14f));
    ui::circle(x + w * v, y, 7.5f + grow, rgb(0xFFFFFF));
    s.hit(r, id).drag = [=](float fx, float) { set(clampf((fx * r.w - 8) / w, 0, 1)); g.redraw(); };
}
void toggle(Surface& s, const std::string& id, const Rect& r, const wstring& label, bool on, std::function<void()> flip, const wstring& note = L"") {
    auto& t = g.th;
    ui::text(label, {r.x, r.y, r.w - 48, r.h}, 13, 400, t.ink);
    if (!note.empty()) ui::text(note, {r.x, r.y, r.w - 48, r.h}, 12, 400, t.ink3, kRight);
    float k = g.anim("t." + id, on ? 1.f : 0.f, 700, 44);
    Rect sw{r.r() - 38, r.cy() - 11, 38, 22};
    ui::fill(sw, 11, t.dark ? rgb(0xFFFFFF, .20f) : rgb(0x0B1220, .18f));
    ui::fill(sw, 11, t.accent.alpha(clampf(k, 0, 1)));
    ui::circle(sw.x + 11 + 16 * k, sw.cy(), 9, rgb(0xFFFFFF));
    s.hit(r, id).click = [=] { flip(); g.redraw(); };
}
void segments(Surface& s, const std::string& id, const Rect& r, const std::vector<wstring>& names, int cur, std::function<void(int)> pick) {
    auto& t = g.th;
    ui::fill(r, 10, t.dark ? rgb(0xFFFFFF, .10f) : rgb(0x0B1220, .08f));
    float w = (r.w - 4) / names.size();
    if (cur >= 0) {
        float x = g.anim("s." + id, (float)cur, 500, 38);
        ui::fill({r.x + 2 + w * x, r.y + 2, w, r.h - 4}, 8, t.dark ? rgb(0xFFFFFF, .26f) : rgb(0xFFFFFF, .92f));
    }
    for (int i = 0; i < (int)names.size(); i++) {
        Rect c{r.x + 2 + w * i, r.y, w, r.h};
        ui::text(names[i], c, 12.5f, i == cur ? 600 : 400, i == cur ? t.ink : t.ink2, kCenter);
        s.hit(c, id + std::to_string(i)).click = [=] { pick(i); g.redraw(); };
    }
}
// Dock icons: a rounded tile with a light top edge and a small shadow.
void tileBase(const Rect& r, Color top, Color bottom) {
    float k = r.w / 54, q = r.w * .24f;
    ui::softShadow(r, q, 5 * k, .30f);
    ui::gradient(r, q, top, bottom);
    ui::stroke(r, q, rgb(0xFFFFFF, .16f), k);
}
void drawnTile(const char* icon, const Rect& r, unsigned top, unsigned bottom, bool filled) {
    tileBase(r, rgb(top), rgb(bottom));
    Rect i = r.inset(r.w * .21f);
    if (filled) ui::glyph(icon, i, kWhite); else ui::icon(icon, i, kWhite, 2.3f);
}
void bin(const Rect& r) {
    float k = r.w / 54, x = r.x, y = r.y;
    ui::softShadow({x + 10 * k, y + 10 * k, 34 * k, 40 * k}, 8 * k, 5 * k, .22f);
    for (int i = 0; i < 40; i++) {   // tapers towards the bottom
        float in = 9 + i * .11f, shade = .62f + .22f * i / 40;
        ui::fill({x + in * k, y + (9 + i) * k, (54 - 2 * in) * k, 1.6f * k}, 0, {shade, shade * 1.01f, shade * 1.03f, .72f});
    }
    for (int i = 0; i < 6; i++) { float t = (i + 1) / 7.f; ui::line(x + (9 + 36 * t) * k, y + 14 * k, x + (13.4f + 27.2f * t) * k, y + 47 * k, rgb(0xFFFFFF, .30f), 1.1f * k); }
    ui::fill({x + 7 * k, y + 6 * k, 40 * k, 6 * k}, 3 * k, rgb(0xF1F3F6));
    ui::stroke({x + 7 * k, y + 6 * k, 40 * k, 6 * k}, 3 * k, rgb(0x7C8390, .55f), k * .8f);
}
void appIcon(const wstring& key, const Rect& r, bool tile = false) {
    if (auto b = sys::shellIcon(key)) {
        if (tile) tileBase(r, rgb(0xFFFFFF), rgb(0xE4E8EE));
        ui::image(b, tile ? r.inset(r.w * .16f) : r);
        return;
    }
    // Until (or unless) Windows supplies an icon: a tile with the app's initial.
    unsigned h = 0;
    wstring n = sys::displayName(key);
    for (wchar_t c : n) h = h * 31 + c;
    static const unsigned tiles[][2] = {{0x5AA2F2, 0x2563C9}, {0x4FC0B4, 0x1C7E74}, {0xF08A6C, 0xC24A34}, {0xA98BE6, 0x6B48BE}, {0xE9BD5E, 0xB37E1E}, {0x74BE78, 0x357A3C}};
    tileBase(r, rgb(tiles[h % 6][0]), rgb(tiles[h % 6][1]));
    ui::text(n.substr(0, 1), r, r.w * .48f, 600, kWhite, kCenter);
}

void speaker(const Rect& r, Color c) {
    float v = sys::muted() ? 0 : sys::volume();
    ui::glyph("speaker", r, c);
    if (v <= 0) { ui::icon("slash", r, c, 2); return; }
    ui::icon("wave1", r, c, 2);
    if (v > .4f) ui::icon("wave2", r, c, 2);
}
void switches(const Rect& r, Color c) {   // two little sliders
    float h = r.h * .43f;
    ui::fill({r.x, r.y, r.w, h}, h / 2, c);
    ui::circle(r.r() - h / 2, r.y + h / 2, h * .28f, rgb(0x5A5F6A));
    ui::stroke({r.x, r.b() - h, r.w, h}, h / 2, c, 1.3f);
    ui::circle(r.x + h / 2, r.b() - h / 2, h * .30f, c);
}

// ---------------------------------------------------------------- menu bar
void windowCommand(WPARAM c) { if (g.foreground) PostMessageW(g.foreground, WM_SYSCOMMAND, c, 0); }
void snap(bool left) {
    if (!g.foreground) return;
    RECT a;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &a, 0);
    int w = (a.right - a.left) / 2;
    ShowWindowAsync(g.foreground, SW_RESTORE);
    SetWindowPos(g.foreground, nullptr, left ? a.left : a.left + w, a.top, w, a.bottom - a.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}
void toggleTaskbar() {
    g.set.replaceTaskbar = !g.set.replaceTaskbar;
    if (!g.demo) taskbar::replace(g.set.replaceTaskbar);
    g.set.save();
}
MenuItem sep() { MenuItem m; m.separator = true; return m; }

void menuBar(Surface& s) {
    // No plate: the bar is only its text, white or black depending on what is behind it.
    Color ink = g.barLight > .70f ? rgb(0x101318) : kWhite;
    Rect r{0, 0, s.dipW(), kBarH};
    s.input.push_back(r);
    float x = 10;
    auto item = [&](const std::string& id, float w, std::function<void(Rect)> draw, std::function<void(Rect)> click) {
        Rect c{x, 10, w, 24};
        if (g.hover(id)) ui::fill(c, 12, ink.alpha(.16f));
        draw(c);
        s.hit({x, r.y, w, r.h}, id).click = [=] { click(c); };
        x += w;
    };
    auto label = [&](const std::string& id, const wstring& text, int weight, std::function<std::vector<MenuItem>()> items) {
        item(id, ui::measure(text, 13, weight) + 18, [&](Rect c) { ui::lit(text, {c.x, c.y - .5f, c.w, c.h}, 13, weight, ink, kCenter); },
             [=](Rect c) { openMenu(c.x, 38, items()); });
    };
    item("m.logo", 34, [&](Rect c) { ui::glyph("drop", {c.cx() - 10, c.cy() - 10, 20, 20}, ink); }, [=](Rect c) {
        openMenu(c.x, 38, {
            {L"Glass settings", [] { setPop(Pop::Settings); }},
            {L"Search", [] { setPop(Pop::Spotlight); }}, sep(),
            {L"Start menu", [] { keyChord({VK_LWIN}); }},
            {L"Windows quick settings", [] { keyChord({VK_LWIN, 'A'}); }},
            {L"Task Manager", [] { sys::open(L"taskmgr.exe"); }},
            {L"Hide the Windows taskbar", toggleTaskbar, g.set.replaceTaskbar}, sep(),
            {L"Lock screen", [] { LockWorkStation(); }},
            {L"Quit Liquid Glass", [] { g.running = false; }}});
    });
    HWND fg = g.demo ? nullptr : g.foreground;
    wstring app = files::isOpen() && !fg ? L"Files" : fg ? sys::displayName(sys::keyForWindow(fg)) : L"Desktop";
    if (app.size() > 28) app = app.substr(0, 27) + L"\u2026";
    label("m.app", app, 700, [=]() -> std::vector<MenuItem> {
        if (!fg) return {{L"Open Files", [] { files::show(true); }}, {L"Personalise Windows", [] { sys::open(L"ms-settings:personalization"); }}};
        return {{L"Minimise", [] { windowCommand(SC_MINIMIZE); }},
                {IsZoomed(fg) ? L"Restore" : L"Maximise", [=] { windowCommand(IsZoomed(fg) ? SC_RESTORE : SC_MAXIMIZE); }}, sep(),
                {L"Left half", [] { snap(true); }}, {L"Right half", [] { snap(false); }}, sep(),
                {L"Close window", [] { windowCommand(SC_CLOSE); }}};
    });
    label("m.go", L"Go", 600, []() -> std::vector<MenuItem> {
        std::vector<MenuItem> m;
        struct { const wchar_t* n; GUID id; } places[] = {
            {L"Home", {0x5E6C858F, 0x0E22, 0x4760, {0x9A, 0xFE, 0xEA, 0x33, 0x17, 0xB6, 0x71, 0x73}}},
            {L"Desktop", {0xB4BFCC3A, 0xDB2C, 0x424C, {0xB0, 0x29, 0x7F, 0xE9, 0x9A, 0x87, 0xC6, 0x41}}},
            {L"Documents", {0xFDD39AD0, 0x238F, 0x46AF, {0xAD, 0xB4, 0x6C, 0x85, 0x48, 0x03, 0x69, 0xC7}}},
            {L"Downloads", {0x374DE290, 0x123F, 0x4565, {0x91, 0x64, 0x39, 0xC4, 0x92, 0x5E, 0x46, 0x7B}}},
            {L"Pictures", {0x33E28130, 0x4E1E, 0x4676, {0x83, 0x5A, 0x98, 0x39, 0x5C, 0x3B, 0xC3, 0xBB}}}};
        for (auto& p : places) { GUID id = p.id; m.push_back({p.n, [id] { files::openFolder(sys::knownFolder(id)); }}); }
        return m;
    });
    label("m.view", L"View", 600, []() -> std::vector<MenuItem> {
        std::vector<MenuItem> m;
        for (int i = 0; i < kPresetCount; i++) m.push_back({wstring(kPresets[i].name) + L" glass", [i] { applyPreset(i); }, g.set.preset == i});
        m.push_back(sep());
        const wchar_t* names[] = {L"Match Windows", L"Light", L"Dark"};
        for (int i = 0; i < 3; i++) m.push_back({names[i], [i] { g.set.theme = i; g.updateTheme(); g.set.save(); }, g.set.theme == i});
        m.push_back(sep());
        m.push_back({L"Desktop widgets", [] { g.set.widgets = !g.set.widgets; g.set.save(); }, g.set.widgets});
        return m;
    });
    label("m.window", L"Window", 600, []() -> std::vector<MenuItem> {
        std::vector<MenuItem> m;
        for (auto& w : g.windows) {
            HWND h = w.hwnd;
            wstring t = w.title.size() > 46 ? w.title.substr(0, 45) + L"\u2026" : w.title;
            m.push_back({t, [h] { sys::activate(h); }, h == g.foreground});
            if (m.size() == 16) break;
        }
        if (m.empty()) m.push_back({L"No open windows", nullptr});
        return m;
    });

    // Right side, laid out from the edge inwards.
    wstring when = dateText(L"ddd d MMM") + L"  " + timeText(), lang = sys::language();
    auto& st = sys::stats();
    wstring batt = st.battery >= 0 ? std::to_wstring(st.battery) + L"%" : L"";
    float wWhen = ui::measure(when, 13, 600) + 20, wBatt = st.battery >= 0 ? ui::measure(batt, 12, 600) + 42 : 0;
    x = r.r() - 22 - wWhen - 48 - 32 * 3 - 34 - wBatt;
    item("m.lang", 34, [&](Rect c) { ui::lit(lang, {c.x, c.y - .5f, c.w, c.h}, 12.5f, 600, ink, kCenter); }, [](Rect) { keyChord({VK_LWIN, VK_SPACE}); });
    if (st.battery >= 0) item("m.batt", wBatt, [&](Rect c) {
        Rect b{c.x + 8, c.cy() - 5.5f, 22, 11};
        ui::stroke(b, 3.5f, ink.alpha(.7f), 1.2f);
        ui::fill({b.r() + 1, b.cy() - 2, 1.6f, 4}, .8f, ink.alpha(.7f));
        ui::fill({b.x + 2.2f, b.y + 2.2f, (b.w - 4.4f) * st.battery / 100.f, b.h - 4.4f}, 1.6f,
                 st.charging ? rgb(0x34C759) : st.battery <= 15 ? rgb(0xFF453A) : ink);
        ui::lit(batt, {b.r() + 5, c.y, c.r() - b.r() - 5, c.h}, 12, 600, ink);
    }, [](Rect) { sys::open(L"ms-settings:batterysaver"); });
    item("m.net", 32, [&](Rect c) { ui::icon(sys::wired() ? "screen" : "wifi", {c.cx() - 9, c.cy() - 9, 18, 18}, ink.alpha(st.online ? 1.f : .4f), 2.1f); }, [](Rect) { setPop(Pop::Control); });
    item("m.vol", 32, [&](Rect c) { speaker({c.cx() - 9.5f, c.cy() - 9.5f, 19, 19}, ink); }, [](Rect) { setPop(Pop::Control); });
    s.hits.back().wheel = [](float n) { sys::setVolume(sys::volume() + n * .04f); hudUntil = GetTickCount64() + 1500; g.redraw(); };
    item("m.search", 32, [&](Rect c) { ui::icon("search", {c.cx() - 9.5f, c.cy() - 9.5f, 19, 19}, ink, 2.2f); }, [](Rect) { setPop(Pop::Spotlight); });
    controlAt = {x + 2, 10, 44, 24};
    item("m.control", 48, [&](Rect c) { switches({c.cx() - 7.5f, c.cy() - 7, 15, 14}, ink); }, [](Rect) { setPop(Pop::Control); });
    item("m.clock", wWhen, [&](Rect c) { ui::lit(when, {c.x, c.y - .5f, c.w, c.h}, 13, 600, ink, kCenter); }, [](Rect) { g.set.widgets = !g.set.widgets; g.set.save(); });
}

// -------------------------------------------------------------------- dock
struct DockItem { std::string id; wstring key, name; const char* tile = nullptr; unsigned top = 0, bottom = 0; bool filled = false, separator = false;
                  std::vector<AppWindow> wins; bool open = false; std::function<void()> run; bool pinned = false; };

std::vector<DockItem> dockItems() {
    std::vector<DockItem> v;
    DockItem f; f.id = "d.files"; f.name = L"Files"; f.tile = "folder"; f.top = 0x5BB8F8; f.bottom = 0x1668D8; f.filled = true; f.open = files::isOpen();
    f.run = [] { files::show(true); };
    v.push_back(f);
    DockItem a; a.id = "d.apps"; a.name = L"Search"; a.tile = "search"; a.top = 0x3C4653; a.bottom = 0x161D27; a.run = [] { setPop(Pop::Spotlight); };
    v.push_back(a);
    if (g.demo) {   // the demo window shows the shell, not this PC's own apps
        struct { const char *id, *icon; const wchar_t *name, *open; unsigned top, bottom; bool filled; } own[] = {
            {"d.x1", "globe", L"Browser", L"https://www.bing.com", 0x58C4D6, 0x1B7C93, false}, {"d.x2", "picture", L"Photos", L"ms-photos:", 0xFFB48A, 0xE0694F, false},
            {"d.x3", "moon", L"Dark mode", L"", 0xA58AE8, 0x6246B4, true}, {"d.x4", "widgets", L"Widgets", L"", 0x54B9CB, 0x1F7288, false},
            {"d.x5", "music", L"Music", L"mswindowsmusic:", 0xFB7185, 0xD02F4E, false}, {"d.x6", "drop", L"Next look", L"", 0x5AA6F0, 0x1E56B8, true}};
        for (int i = 0; i < 6; i++) {
            auto& o = own[i];
            DockItem d; d.id = o.id; d.name = o.name; d.tile = o.icon; d.top = o.top; d.bottom = o.bottom; d.filled = o.filled;
            wstring to = o.open;
            d.run = [i, to] {
                if (i == 2) { g.set.theme = g.th.dark ? 1 : 2; g.updateTheme(); }
                else if (i == 3) g.set.widgets = !g.set.widgets;
                else if (i == 5) applyPreset((g.set.preset + 1) % kPresetCount);
                else sys::open(to);
            };
            v.push_back(d);
        }
    }
    std::vector<bool> used(g.windows.size());
    auto add = [&](const wstring& key, bool pinned) {
        DockItem d;
        d.key = key; d.name = sys::displayName(key); d.pinned = pinned;
        d.id = "d." + std::to_string(std::hash<wstring>()(lower(key)));
        for (size_t i = 0; i < g.windows.size(); i++)
            if (!used[i] && sameApp(key, g.windows[i].key)) { used[i] = true; d.wins.push_back(g.windows[i]); }
        d.open = !d.wins.empty();
        auto wins = d.wins;
        std::string id = d.id;
        d.run = [=] {
            if (wins.empty()) { sys::open(key); g.setAnim("b." + id, 0, 420); return; }
            // Several windows: each click brings up the next one.
            if (wins.size() == 1 && wins[0].hwnd == g.foreground && !wins[0].minimized) { PostMessageW(wins[0].hwnd, WM_SYSCOMMAND, SC_MINIMIZE, 0); return; }
            sys::activate(wins.size() > 1 && wins[0].hwnd == g.foreground ? wins.back().hwnd : wins[0].hwnd);
        };
        v.push_back(d);
    };
    if (!g.demo) for (auto& p : g.set.pinned) add(p, true);
    if (!g.demo) for (size_t i = 0; i < g.windows.size(); i++) if (!used[i] && !g.windows[i].key.empty()) {
        wstring key = g.windows[i].key;
        add(key, false);
    }
    DockItem c; c.id = "d.settings"; c.name = L"Glass settings"; c.tile = "control"; c.top = 0x8E99A8; c.bottom = 0x4C5664; c.open = g.pop == Pop::Settings; c.run = [] { setPop(Pop::Settings); };
    v.push_back(c);
    DockItem d; d.separator = true; v.push_back(d);
    DockItem b; b.id = "d.bin"; b.name = L"Recycle Bin"; b.run = [] { sys::open(L"shell:RecycleBinFolder"); };
    v.push_back(b);
    return v;
}

void dockMenu(const DockItem& d, float x, float y) {
    std::vector<MenuItem> m;
    for (auto& w : d.wins) {
        HWND h = w.hwnd;
        m.push_back({w.title.size() > 40 ? w.title.substr(0, 39) + L"\u2026" : w.title, [h] { sys::activate(h); }, h == g.foreground});
        if (m.size() == 10) break;
    }
    if (!m.empty()) m.push_back(sep());
    if (d.key.empty()) m.push_back({L"Open", d.run});
    else {
        wstring key = d.key;
        m.push_back({d.open ? L"New window" : L"Open", [key] { sys::open(key); }});
        if (d.pinned) m.push_back({L"Remove from Dock", [key] { auto& p = g.set.pinned; p.erase(std::remove(p.begin(), p.end(), key), p.end()); g.set.save(); }});
        else m.push_back({L"Keep in Dock", [key] { g.set.pinned.push_back(key); g.set.save(); }});
        if (d.open) {
            auto wins = d.wins;
            m.push_back({wins.size() > 1 ? L"Close all windows" : L"Close window", [wins] { for (auto& w : wins) PostMessageW(w.hwnd, WM_CLOSE, 0, 0); }});
        }
    }
    openMenu(x, y, m, true);
}

void dock(Surface& s) {
    auto& t = g.th;
    auto items = dockItems();
    float W = s.dipW(), H = s.dipH() - g.bottomInset, mx = g.mx / s.scale, my = g.my / s.scale;
    float base = g.set.dockSize, gap = 14, pad = 11, padT = 12, padB = 17, sepW = 12;
    // Shrink to fit a crowded dock.
    float icons = 0, fixed = pad * 2;
    for (auto& i : items) { if (i.separator) fixed += sepW; else { icons++; fixed += gap; } }
    base = std::min(base, std::max(20.f, (W - 40 - fixed) / std::max(icons, 1.f)));
    float rest = fixed - gap + icons * base;
    if (base < g.set.dockSize) { gap = std::max(5.f, gap * base / g.set.dockSize); fixed = pad * 2 + icons * gap + sepW; }
    rest = fixed - gap + icons * base;
    float h = base + padT + padB, x0 = (W - rest) / 2;

    static bool over = false;
    bool blocked = g.pop != Pop::None && g.pop != Pop::Settings;
    float hide = 0;
    if (g.set.autoHideDock) {
        bool want = (over || my > H - 3) && mx > x0 - 20 && mx < x0 + rest + 20;
        hide = g.anim("dock.hide", want || g.pop == Pop::Menu ? 0.f : 1.f, 300, 32) * (h + 24);
        s.input.push_back({x0, H - 3, rest, 3});
    }
    float y = H - h - 6 + hide;
    over = !blocked && mx > x0 - 12 && mx < x0 + rest + 12 && my > y - (over ? base * g.set.magnify : 0) && my < H;
    float wake = g.anim("dock.wake", over ? 1.f : 0.f, 380, 34);

    // Fisheye: size by distance from the pointer, measured on the resting layout.
    std::vector<float> size(items.size());
    float total = pad * 2 - gap, cx = x0 + pad;
    for (size_t i = 0; i < items.size(); i++) {
        if (items[i].separator) { total += sepW; cx += sepW; continue; }
        float d = (mx - (cx + base / 2)) / (base * 1.5f);
        size[i] = base * (1 + g.set.magnify * wake * expf(-d * d));
        total += size[i] + gap;
        cx += base + gap;
    }
    Rect panel{(W - total) / 2, y, total, h};
    GlassPanel plate{panel, std::min(g.set.radius, h / 2)};
    plate.kind = t.dark ? 1.f : 1.3f;
    plate.blur = 4;
    s.glass(plate);
    if (over) s.input.push_back({panel.x, y - base * g.set.magnify - 4, panel.w, h + base * g.set.magnify + 14});
    s.input.push_back({panel.x, y, panel.w, H - y});

    float x = panel.x + pad;
    for (size_t i = 0; i < items.size(); i++) {
        auto& d = items[i];
        if (d.separator) {
            ui::line(x + sepW / 2 - gap / 2, y + 14, x + sepW / 2 - gap / 2, y + h - 17, t.dark ? rgb(0xFFFFFF, .26f) : rgb(0x0B1220, .26f));
            x += sepW;
            continue;
        }
        float bounce = g.anim("b." + d.id, 0, 210, 9);
        float press = g.activeId == d.id ? .94f : 1.f;
        Rect r{x, y + h - padB - size[i] - fabsf(bounce), size[i], size[i]};
        Rect a{r.cx() - r.w * press / 2, r.b() - r.h * press, r.w * press, r.h * press};
        if (d.tile) drawnTile(d.tile, a, d.top, d.bottom, d.filled); else if (d.key.empty()) bin(a); else appIcon(d.key, a, true);
        if (d.open) ui::circle(r.cx(), y + h - 7.5f, 2.1f, t.dark ? rgb(0xFFFFFF, .9f) : rgb(0x101318));
        auto& hit = s.hit({x - gap / 2, r.y, size[i] + gap, H - r.y}, d.id);
        hit.click = [run = d.run] { run(); };
        hit.right = [=] { dockMenu(d, r.cx(), y - 8); };
        if (g.hover(d.id) && !blocked) {
            float w = ui::measure(d.name, 13, 500) + 24;
            Rect tip{clampf(r.cx() - w / 2, 8, W - w - 8), r.y - 38, w, 24};
            GlassPanel p{tip, 12};
            p.kind = t.dark ? 9.f : 9.3f;
            p.bend = .42f; p.edge = 5; p.blur = 5; p.shadow = .14f; p.soft = 5;
            p.tail = r.cx() - tip.cx();
            s.glass(p);
            ui::text(d.name, {tip.x, tip.y - .5f, tip.w, tip.h}, 13, 500, t.ink, kCenter);
        }
        x += size[i] + gap;
    }
}

// ---------------------------------------------------------------- popovers
// Scales a popover in from its anchor with a little overshoot.
void popIn(Surface& s, const Rect& r, float ax, float ay, GlassPanel p) {
    float k = g.anim("pop", 1, 430, 27), z = .86f + .14f * k, o = clampf(k * 1.5f, 0, 1);
    p.r = {ax + (r.x - ax) * z, ay + (r.y - ay) * z, r.w * z, r.h * z};
    p.opacity = o;
    s.glass(p);
    gfx::dc->SetTransform(D2D1::Matrix3x2F::Scale(z, z, D2D1::Point2F(ax, ay)));
    ui::setOpacity(o);
}
GlassPanel menuGlass(float radius) {
    GlassPanel p{{}, radius};
    p.kind = g.th.dark ? 2.f : 2.3f;
    p.bend = .65f; p.edge = 9; p.blur = 24; p.soft = 18;
    return p;
}
void popDone() { gfx::dc->SetTransform(D2D1::Matrix3x2F::Identity()); ui::setOpacity(1); }

void drawMenu(Surface& s) {
    auto& t = g.th;
    float w = 180, h = 12;
    for (auto& m : menu) { w = std::max(w, ui::measure(m.label, 13, 400) + 54); h += m.separator ? 9 : 28; }
    w = std::min(w, 420.f);
    Rect r{menuAbove ? menuX - w / 2 : menuX, menuAbove ? menuY - h : menuY, w, h};
    r.x = clampf(r.x, 8, s.dipW() - w - 8);
    popIn(s, r, menuAbove ? menuX : r.x + 20, menuAbove ? r.b() : r.y, menuGlass(12));
    float y = r.y + 6;
    s.hit(r, "menu");
    for (size_t i = 0; i < menu.size(); i++) {
        auto& m = menu[i];
        if (m.separator) { ui::line(r.x + 14, y + 4.5f, r.r() - 14, y + 4.5f, t.line); y += 9; continue; }
        Rect c{r.x + 6, y, r.w - 12, 28};
        std::string id = "menu." + std::to_string(i);
        bool hot = g.hover(id) && m.run;
        if (hot) ui::fill(c, 8, t.accent);
        Color ink = hot ? rgb(0xFFFFFF) : m.run ? t.ink : t.ink3;
        if (m.checked) ui::icon("check", {c.x + 7, c.cy() - 7, 14, 14}, ink, 2.6f);
        ui::text(m.label, {c.x + 28, c.y, c.w - 36, c.h}, 13, 400, ink);
        auto run = m.run;
        s.hit(c, id).click = [run] { if (run) { setPop(Pop::None); run(); g.redraw(); } };
        y += 28;
    }
    popDone();
}

// Control Center: every tile is its own piece of glass. They run out of the menu bar as one drop and part.
struct Pieces {
    Surface& s;
    float k, x0, y0;
    int n = 0;
    Pieces(Surface& s, float x, float y) : s(s), k(g.anim("drop", 1, 190, 21)), x0(x), y0(y) {}
    static Rect cell(float x0, float y0, float c, float r, float cw, float rh) {
        const float step = 73.4f, size = 62;
        return {x0 + c * step, y0 + r * step, cw * step - (step - size), rh * step - (step - size)};
    }
    // Draws the glass of one piece and calls `inside` with where its content goes.
    void add(const std::string& id, const Rect& to, float radius, std::function<void()> click, std::function<void(const Rect&)> inside, bool lit = false) {
        float late = .05f * n++, u = clampf((k - late) / (1 - late), 0, 1.08f);
        float down = std::min(u * 1.25f, std::max(1.f, u));     // falls first, then spreads
        Rect f = controlAt, r{mixf(f.x, to.x, u), mixf(f.y, to.y, down), mixf(f.w, to.w, u), mixf(f.h, to.h, u)};
        GlassPanel p{r, mixf(12, radius, clampf(u, 0, 1))};
        p.kind = 8; p.blur = 3; p.flow = 1;
        p.reach = std::max(0.f, 15 * (1 - k * 1.03f));
        p.tint = {.13f, .13f, .15f, lit ? .10f : .20f};
        p.shadow = .22f; p.soft = 9; p.drop = 2;
        p.glow = g.anim("glow." + id, g.activeId == id ? 1.f : g.hover(id) && click ? .35f : 0.f, 300, 30);
        s.glass(p);
        float o = clampf((u - .55f) / .4f, 0, 1);
        if (o <= 0) return;
        gfx::dc->SetTransform(D2D1::Matrix3x2F::Translation(r.cx() - to.cx(), r.cy() - to.cy()));
        ui::setOpacity(o);
        auto& h = s.hit(to, id);
        if (click) h.click = [click] { click(); g.redraw(); };
        inside(to);
        ui::setOpacity(1);
        gfx::dc->SetTransform(D2D1::Matrix3x2F::Identity());
    }
    void capsule(const std::string& id, const Rect& r, const wstring& title, const wstring& sub, bool on, std::function<void()> click, std::function<void(Rect, Color)> icon) {
        add(id, r, 31, click, [=](const Rect& r) {
            ui::circle(r.x + 30, r.cy(), 17.5f, on ? kWhite : dim(.18f));
            icon({r.x + 20, r.cy() - 10, 20, 20}, on ? rgb(0x0A6CFF) : kWhite);
            if (sub.empty()) ui::lit(title, {r.x + 54, r.y, r.w - 60, r.h}, 13, 600, kWhite);
            else {
                ui::lit(title, {r.x + 54, r.cy() - 17, r.w - 62, 18}, 13, 600, kWhite);
                ui::lit(sub, {r.x + 54, r.cy() - 1, r.w - 62, 17}, 11.5f, 500, dim(.95f));
            }
        });
    }
    void round(const std::string& id, const Rect& r, bool on, std::function<void()> click, std::function<void(Rect, Color)> icon) {
        add(id, r, 31, click, [=](const Rect& r) { icon({r.cx() - 13, r.cy() - 13, 26, 26}, kWhite.alpha(on ? 1.f : .8f)); }, on);
    }
};
// Name, small icon, thin line, large icon.
void level(Surface& s, const std::string& id, const Rect& r, const wstring& name, float v, std::function<void(float)> set, bool sound) {
    float o = v < 0 ? .45f : 1.f, x = r.x + 36, w = r.w - (sound ? 112 : 73), y = r.y + 41;
    ui::lit(name, {r.x + 15, r.y + 9, 160, 18}, 13, 600, kWhite);
    if (v < 0) ui::lit(L"Not available", {r.r() - 115, r.y + 9, 100, 18}, 11.5f, 500, dim(.8f), kRight);
    if (sound) {
        ui::glyph("speaker", {r.x + 11, y - 7.5f, 15, 15}, dim(o));
        Rect big{x + w + 8, y - 9, 18, 18};
        ui::glyph("speaker", big, dim(o));
        ui::icon("wave1", big, dim(o), 2);
        ui::icon("wave2", big, dim(o), 2);
    } else {
        ui::icon("sun", {r.x + 14, y - 7, 14, 14}, dim(o), 2.4f);
        ui::icon("sun", {x + w + 8, y - 10, 20, 20}, dim(o), 2);
    }
    ui::fill({x, y - 2, w, 4}, 2, dim(.34f));
    if (v < 0) return;
    ui::softShadow({x, y - 1, w * v, 2}, 1, 3, .12f);
    ui::fill({x, y - 2, std::max(4.f, w * v), 4}, 2, kWhite);
    float grab = g.anim("k." + id, g.hover(id) || g.activeId == id ? 1.f : 0.f, 600, 40);
    if (grab > .02f) {
        Rect knob{x + w * v - 11 * grab, y - 7.5f * grab, 22 * grab, 15 * grab};
        ui::softShadow(knob, 7.5f * grab, 3, .22f);
        ui::fill(knob, 7.5f * grab, kWhite);
    }
    Rect hit{x - 6, r.y + 27, w + 12, r.h - 27};
    s.hit(hit, id).drag = [=](float f, float) { set(clampf((f * (w + 12) - 6) / w, 0, 1)); g.redraw(); };
    s.hits.back().wheel = [=](float n) { set(clampf(v + n * .04f, 0, 1)); g.redraw(); };
}

void controlCenter(Surface& s) {
    float x = s.dipW() - 293, y = 58;
    Pieces p(s, x, y);
    auto at = [&](float c, float r, float w = 1, float h = 1) { return Pieces::cell(x, y, c, r, w, h); };
    auto line = [](const char* n, float width = 2) { return [n, width](Rect r, Color c) { ui::icon(n, r, c, width); }; };
    auto page = [](const wchar_t* u) { return [u] { setPop(Pop::None); sys::open(u); }; };
    auto& st = sys::stats();
    bool cable = sys::wired();
    int bt = sys::bluetooth();
    p.capsule("c.net", at(0, 0, 2), cable ? L"Ethernet" : L"Wi-Fi", st.online ? L"Connected" : L"Off", st.online,
              page(cable ? L"ms-settings:network-ethernet" : L"ms-settings:network-wifi"), line(cable ? "screen" : "wifi", 2.2f));
    p.capsule("c.bt", at(0, 1, 2), L"Bluetooth", bt < 0 ? L"Not available" : bt ? L"On" : L"Off", bt == 1, page(L"ms-settings:bluetooth"), line("bluetooth"));
    p.add("c.media", at(2, 0, 2, 2), 28, nullptr, [&s](const Rect& r) {
        ui::gradient({r.x + 14, r.y + 14, 36, 36}, 8, rgb(0xFB7185), rgb(0xD02F4E));
        ui::icon("music", {r.x + 22, r.y + 22, 20, 20}, kWhite, 2.2f);
        ui::lit(L"Media", {r.x + 14, r.y + 56, r.w - 20, 18}, 13, 600, kWhite);
        ui::lit(L"Play or skip", {r.x + 14, r.y + 71, r.w - 20, 16}, 11.5f, 500, dim(.75f));
        struct { const char* i; WORD k; float at, size; } keys[] = {{"rewind", VK_MEDIA_PREV_TRACK, 28, 20}, {"bigplay", VK_MEDIA_PLAY_PAUSE, 68, 27}, {"skip", VK_MEDIA_NEXT_TRACK, 107, 20}};
        for (int i = 0; i < 3; i++) {
            auto& o = keys[i];
            std::string id = "c.k" + std::to_string(i);
            float cx = r.x + o.at, cy = r.y + 109, z = o.size * (g.activeId == id ? .86f : 1.f);
            if (i == 1) ui::glyph(o.i, {cx - z / 2, cy - z / 2, z, z}, kWhite); else ui::icon(o.i, {cx - z / 2, cy - z / 2, z, z}, kWhite, 1.9f);
            WORD k = o.k;
            s.hit({cx - 18, cy - 18, 36, 36}, id).click = [k] { sys::mediaKey(k); };
        }
    });
    p.capsule("c.near", at(0, 2, 2), L"Nearby", L"Sharing", false, page(L"ms-settings:crossdevice"), line("send"));
    p.round("c.wid", at(2, 2), g.set.widgets, [] { g.set.widgets = !g.set.widgets; g.set.save(); }, [](Rect r, Color c) {
        ui::stroke({r.x + 7, r.y + 5, 19, 16}, 4, c, 1.8f);
        for (int i = 0; i < 3; i++) ui::fill({r.x, r.y + 5 + i * 6.f, 3.6f, 3.6f}, 1.2f, c);
    });
    p.round("c.task", at(3, 2), false, [] { setPop(Pop::None); keyChord({VK_LWIN, VK_TAB}); }, [](Rect r, Color c) {
        ui::stroke({r.x, r.y + 2, 19, 15}, 4, c, 1.8f);
        ui::fill({r.x + 7, r.y + 8, 19, 15}, 4, rgb(0x5E6068));
        ui::stroke({r.x + 7, r.y + 8, 19, 15}, 4, c, 1.8f);
    });
    p.round("c.dark", at(0, 3), g.th.dark, [] { g.set.theme = g.th.dark ? 1 : 2; g.updateTheme(); g.set.save(); }, [](Rect r, Color c) {
        ui::icon("ring", r, c, 1.8f);
        ui::glyph("half", r, c);
    });
    p.round("c.dock", at(1, 3), g.set.autoHideDock, [] { g.set.autoHideDock = !g.set.autoHideDock; g.set.save(); }, [](Rect r, Color c) {
        ui::stroke({r.x + 1, r.y + 4, 24, 18}, 4.5f, c, 1.8f);
        ui::fill({r.x + 6, r.y + 15, 14, 3.4f}, 1.7f, c);
    });
    p.capsule("c.focus", at(2, 3, 2), L"Focus", L"", false, page(L"ms-settings:quiethours"), [](Rect r, Color c) { ui::glyph("moon", r.inset(1), c); });
    p.add("c.brt", at(0, 4, 4), 31, nullptr, [&s](const Rect& r) { level(s, "c.br", r, L"Display", sys::brightness(), sys::setBrightness, false); });
    p.add("c.snd", at(0, 5, 4), 31, nullptr, [&s](const Rect& r) {
        level(s, "c.vol", r, L"Sound", sys::muted() ? 0 : sys::volume(), sys::setVolume, true);
        Rect b{r.r() - 40, r.y + 27, 26, 26};
        ui::circle(b.cx(), b.cy(), 13, dim(g.hover("c.out") ? .34f : .20f));
        ui::stroke({b.cx() - 4.5f, b.cy() - 7, 9, 14}, 2.5f, kWhite, 1.4f);
        ui::circle(b.cx(), b.cy() + 2.2f, 2.2f, kWhite);
        ui::circle(b.cx(), b.cy() - 3.4f, 1, kWhite);
        s.hit(b, "c.out").click = [] { setPop(Pop::None); sys::open(L"ms-settings:sound"); };
        s.hit({r.x + 6, r.y + 27, 24, 28}, "c.mute").click = [] { sys::setMuted(!sys::muted()); g.redraw(); };
    });
}

// Volume popup, top right, when the volume keys are used.
void hud(Surface& s) {
    bool on = GetTickCount64() < hudUntil && g.pop != Pop::Control;
    float k = clampf(g.anim("hud", on ? 1.f : 0.f, 320, 30), 0, 1);
    if (k < .01f) return;
    Rect r{s.dipW() - 293, 58 - 14 * (1 - k), 282, 62};
    GlassPanel p{r, 31};
    p.kind = 8; p.blur = 3; p.tint = {.13f, .13f, .15f, .20f}; p.opacity = k; p.shadow = .22f; p.drop = 2;
    s.glass(p);
    ui::setOpacity(k);
    level(s, "hud.v", r, L"Sound", sys::muted() ? 0 : sys::volume(), [](float v) { sys::setVolume(v); hudUntil = GetTickCount64() + 1500; }, true);
    ui::setOpacity(1);
}

void settingsPanel(Surface& s) {
    auto& t = g.th;
    float w = std::min(700.f, s.dipW() - 24), h = 494;
    Rect r{(s.dipW() - w) / 2, std::max(46.f, (s.dipH() - h) / 2 - 20), w, h};
    GlassPanel win{{}, 18};
    win.kind = t.dark ? 3.f : 4.f; win.blur = 24; win.bend = .65f; win.edge = 9; win.shadow = .34f; win.soft = 24; win.drop = 8;
    popIn(s, r, r.cx(), r.cy(), win);
    s.hit(r, "set");
    ui::text(L"Glass settings", {r.x, r.y + 12, w, 28}, 14, 600, t.ink, kCenter);
    Rect x{r.x + 14, r.y + 17, 18, 18};
    ui::circle(x.cx(), x.cy(), 6.5f, rgb(0xEC6A5E));
    if (g.hover("set.x")) ui::icon("close", x.inset(4), rgb(0x5C1812), 3);
    s.hit(x, "set.x").click = [] { setPop(Pop::None); };

    float cw = (w - 24 * 3) / 2, lx = r.x + 24, rx = lx + cw + 24, y = r.y + 54;
    auto head = [&](const wchar_t* n) { ui::text(n, {lx, y, cw, 18}, 12.5f, 600, t.ink2); y += 21; };
    std::vector<wstring> names;
    for (int i = 0; i < kPresetCount; i++) names.push_back(kPresets[i].name);
    head(L"Look");
    segments(s, "s.look", {lx, y, cw, 30}, names, g.set.preset, applyPreset); y += 39;
    head(L"Appearance");
    segments(s, "s.theme", {lx, y, cw, 30}, {L"Match Windows", L"Light", L"Dark"}, g.set.theme, [](int i) { g.set.theme = i; g.updateTheme(); g.set.save(); }); y += 39;
    head(L"Behind the glass");
    if (g.demo) segments(s, "s.back", {lx, y, cw, 30}, {L"Wallpaper", L"Waves", L"Moving"}, g.set.backdrop - 1, [](int i) { g.set.backdrop = i + 1; g.set.save(); });
    else segments(s, "s.back", {lx, y, cw, 30}, {L"Live screen", L"Wallpaper only"}, g.set.backdrop == kLive && gfx::liveAvailable() ? 0 : 1,
                  [](int i) { g.set.backdrop = i; g.set.save(); });
    y += 39;
    head(L"Frame rate");
    int caps[] = {30, 60, 0}, cur = g.set.fpsCap == 30 ? 0 : g.set.fpsCap == 0 ? 2 : 1;
    segments(s, "s.fps", {lx, y, cw, 30}, {L"30", L"60", L"Display"}, cur, [caps](int i) { g.set.fpsCap = caps[i]; g.set.save(); }); y += 38;
    auto flip = [&](const char* id, const wchar_t* n, bool& v) {
        bool* p = &v;
        toggle(s, id, {lx, y, cw, 26}, n, v, [p] { *p = !*p; g.set.save(); });
        y += 27;
    };
    toggle(s, "s.tb", {lx, y, cw, 26}, L"Hide the Windows taskbar", g.set.replaceTaskbar, toggleTaskbar); y += 27;
    flip("s.hide", L"Hide the dock until needed", g.set.autoHideDock);
    flip("s.room", L"Keep windows clear of the bars", g.set.reserveSpace);
    flip("s.sky", L"Weather widget", g.set.weather);
    flip("s.sys", L"System widget", g.set.system);
    toggle(s, "s.run", {lx, y, cw, 26}, L"Start when I sign in", sys::startsAtSignIn(), [] { sys::setStartAtSignIn(!sys::startsAtSignIn()); });

    y = r.y + 54;
    struct { const char* id; const wchar_t* n; float* v; float lo, hi; bool look; } rows[] = {
        {"r.ref", L"Refraction", &g.set.look.refraction, 0, 8, true}, {"r.edge", L"Edge thickness", &g.set.look.edge, 1, 40, true},
        {"r.blur", L"Blur", &g.set.look.blur, 0, 30, true},            {"r.split", L"Colour split", &g.set.look.split, 0, .12f, true},
        {"r.tint", L"Tint", &g.set.look.tint, 0, 1, true},             {"r.light", L"Edge light", &g.set.look.light, 0, 2, true},
        {"r.shadow", L"Shadow", &g.set.look.shadow, 0, 2, true},       {"r.radius", L"Corner radius", &g.set.radius, 4, 40, false},
        {"r.dock", L"Dock size", &g.set.dockSize, 36, 80, false},      {"r.mag", L"Dock magnify", &g.set.magnify, 0, 1, false}};
    for (auto& o : rows) {
        ui::text(o.n, {rx, y, 104, 30}, 13, 400, t.ink);
        float* v = o.v;
        float lo = o.lo, hi = o.hi;
        bool look = o.look;
        slider(s, o.id, {rx + 104, y, cw - 104, 30}, (*v - lo) / (hi - lo), [=](float f) {
            *v = lo + (hi - lo) * f;
            if (look) g.set.preset = -1;
            saveSoon();
        });
        y += 31;
    }
    Rect b{rx, y + 6, cw, 32};
    ui::fill(b, 10, g.hover("s.reset") ? t.fillHover : t.fill);
    ui::text(L"Reset to defaults", b, 13, 500, t.ink, kCenter);
    s.hit(b, "s.reset").click = [] {
        Settings d;
        g.set.radius = d.radius; g.set.dockSize = d.dockSize; g.set.magnify = d.magnify;
        applyPreset(0);
    };
    popDone();
}

// --------------------------------------------------------------- Spotlight
struct Calc {   // + - * / ^ % ( ) with the usual precedence
    const wchar_t* p; bool ok = true; int depth = 0; bool op = false;
    void ws() { while (*p == L' ') p++; }
    double expr() { double v = term(); for (;;) { ws(); if (*p == L'+') { p++; op = true; v += term(); } else if (*p == L'-') { p++; op = true; v -= term(); } else return v; } }
    double term() { double v = factor(); for (;;) { ws(); if (*p == L'*' || *p == L'x' || *p == 0xD7) { p++; op = true; v *= factor(); } else if (*p == L'/') { p++; op = true; v /= factor(); } else return v; } }
    double factor() {
        ws();
        if (++depth > 200) { ok = false; return 0; }
        double v = 0;
        if (*p == L'-') { p++; v = -factor(); }
        else {
            if (*p == L'(') { p++; v = expr(); ws(); if (*p == L')') p++; else ok = false; }
            else if (iswdigit(*p) || *p == L'.') { wchar_t* e; v = wcstod(p, &e); if (e == p) ok = false; p = e; }
            else ok = false;
            ws();
            if (*p == L'%') { p++; op = true; v /= 100; ws(); if (p[0] == L'o' && p[1] == L'f' && p[2] == L' ') { p += 3; v *= factor(); } }
            if (ok && *p == L'^') { p++; op = true; v = pow(v, factor()); }
        }
        depth--;
        return v;
    }
};
int score(const wstring& name, const wstring& q) {   // both lower case; 0 = no match
    size_t at = name.find(q);
    if (at == 0) return 1000 - (int)std::min<size_t>(name.size(), 200);
    if (at != wstring::npos) return (name[at - 1] == L' ' || name[at - 1] == L'-' || name[at - 1] == L'_' ? 700 : 400) - (int)std::min<size_t>(name.size(), 200);
    size_t j = 0;   // initials: "vsc" finds "Visual Studio Code"
    bool start = true;
    for (wchar_t c : name) { if (start && j < q.size() && c == q[j]) j++; start = c == L' ' || c == L'-'; }
    return q.size() > 1 && j == q.size() ? 500 : 0;
}
wstring urlEncode(const wstring& s) {
    char u[1024];
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)std::min<size_t>(s.size(), 250), u, sizeof u, nullptr, nullptr);
    wstring o;
    wchar_t b[8];
    for (int i = 0; i < n; i++) {
        unsigned char c = u[i];
        if (c < 128 && isalnum(c)) o += (wchar_t)c; else { swprintf(b, 8, L"%%%02X", c); o += b; }
    }
    return o;
}
void search() {
    results.clear();
    selected = 0;
    wstring q = lower(query);
    while (!q.empty() && q.back() == L' ') q.pop_back();
    while (!q.empty() && q.front() == L' ') q.erase(q.begin());
    if (q.empty()) {
        for (auto& p : g.set.pinned) { if (results.size() == 6) break; results.push_back({sys::displayName(p), L"In your dock", p, nullptr, [p] { sys::open(p); }}); }
        return;
    }
    Calc c{q.c_str()};
    double v = c.expr();
    c.ws();
    if (c.ok && !*c.p && c.op && std::isfinite(v)) {
        wchar_t b[64];
        swprintf(b, 64, L"%.12g", v);
        wstring r = b;
        results.push_back({q + L" = " + r, L"Sum", L"", "calc", [r] {
            if (!OpenClipboard(nullptr)) return;
            EmptyClipboard();
            HGLOBAL m = GlobalAlloc(GMEM_MOVEABLE, (r.size() + 1) * 2);
            if (m) { memcpy(GlobalLock(m), r.c_str(), (r.size() + 1) * 2); GlobalUnlock(m); if (!SetClipboardData(CF_UNICODETEXT, m)) GlobalFree(m); }
            CloseClipboard();
        }});
    }
    struct Scored { int s; Result r; };
    std::vector<Scored> found;
    for (auto& a : sys::apps) if (int n = score(lower(a.name), q)) { wstring k = a.key; found.push_back({n + 300, {a.name, L"App", k, nullptr, [k] { sys::open(k); }}}); }
    struct { const wchar_t *n, *u; } pages[] = {
        {L"Display", L"display"}, {L"Sound", L"sound"}, {L"Bluetooth", L"bluetooth"}, {L"Wi-Fi", L"network-wifi"}, {L"Notifications", L"notifications"},
        {L"Power and sleep", L"powersleep"}, {L"Storage", L"storagesense"}, {L"Installed apps", L"appsfeatures"}, {L"Default apps", L"defaultapps"},
        {L"Windows Update", L"windowsupdate"}, {L"Background and wallpaper", L"personalization-background"}, {L"Colours", L"colors"},
        {L"Mouse", L"mousetouchpad"}, {L"Printers", L"printers"}, {L"Date and time", L"dateandtime"}, {L"About this PC", L"about"}};
    for (auto& p : pages) if (int n = score(lower(p.n), q)) { wstring u = wstring(L"ms-settings:") + p.u; found.push_back({n + 100, {p.n, L"Windows settings", L"", "gear", [u] { sys::open(u); }}}); }
    for (int i = 0; i < kPresetCount; i++) if (int n = score(lower(kPresets[i].name) + L" glass", q)) found.push_back({n, {wstring(kPresets[i].name) + L" glass", L"Change the look", L"", "look", [i] { applyPreset(i); }}});
    if (int n = score(L"dark mode", q)) found.push_back({n, {L"Dark mode", L"Appearance", L"", "moon", [] { g.set.theme = 2; g.updateTheme(); g.set.save(); }}});
    if (int n = score(L"light mode", q)) found.push_back({n, {L"Light mode", L"Appearance", L"", "sun", [] { g.set.theme = 1; g.updateTheme(); g.set.save(); }}});
    if (int n = score(L"glass settings", q)) found.push_back({n + 50, {L"Glass settings", L"Liquid Glass", L"", "drop", [] { setPop(Pop::Settings); }}});
    for (auto& f : sys::files) if (int n = score(lower(f.name), q)) {
        wstring k = f.key;
        found.push_back({n, {f.name, k.substr(0, k.find_last_of(L'\\')), k, nullptr, [k] {
            if (GetFileAttributesW(k.c_str()) & FILE_ATTRIBUTE_DIRECTORY) files::openFolder(k); else sys::open(k);
        }}});
    }
    std::stable_sort(found.begin(), found.end(), [](const Scored& a, const Scored& b) { return a.s > b.s; });
    for (auto& f : found) { if (results.size() >= 7) break; results.push_back(f.r); }
    if (q.compare(0, 8, L"weather ") == 0 && q.size() > 9) {
        wstring city = query.substr(query.find(L' ', query.find_first_not_of(L' ')) + 1);
        results.insert(results.begin(), {L"Show the weather for " + city, L"Widget", L"", "cloud", [city] { g.set.city = city; g.set.weather = g.set.widgets = true; g.set.save(); sys::updateWeather(true); }});
    }
    wstring raw = query;
    results.push_back({L"Search the web for \u201C" + raw + L"\u201D", L"Opens your browser", L"", "globe", [raw] { sys::open(L"https://www.bing.com/search?q=" + urlEncode(raw)); }});
}
void runResult(int i) {
    if (i < 0 || i >= (int)results.size()) return;
    auto run = results[i].run;
    setPop(Pop::None);
    run();
    g.redraw();
}
void spotlight(Surface& s) {
    float w = std::min(620.f, s.dipW() - 32), row = 46, top = 82, h = results.empty() ? 76 : top + (row + 4) * results.size() + 6;
    float hh = g.anim("spot.h", h, 520, 40);
    Rect r{(s.dipW() - w) / 2, std::max(58.f, s.dipH() * .17f), w, hh};
    GlassPanel glass = menuGlass(28);
    glass.kind = 2;
    glass.tint = {.015f, .03f, .045f, .60f};
    popIn(s, r, r.cx(), r.y + 30, glass);
    s.hit(r, "spot");
    Rect f{r.x + 28, r.y + 16, w - 56, 52};
    if (query.empty()) ui::text(L"Search", f, 24, 500, dim(.42f));
    ui::text(query, f, 24, 500, kWhite);
    float cx = f.x + std::min(ui::measure(query, 24, 500), f.w) + 1;
    ui::fill({cx, f.cy() - 14, 2, 28}, 1, rgb(0x5AB0FF));
    if (!results.empty()) {
        ui::clip({r.x, r.y, r.w, std::max(hh - 4, 0.f)});
        for (int i = 0; i < (int)results.size(); i++) {
            auto& o = results[i];
            Rect c{r.x + 10, r.y + top + (row + 4) * i, w - 20, row};
            if (i == selected) ui::fill(c, 14, dim(.20f)); else if (g.hover("q." + std::to_string(i))) ui::fill(c, 14, dim(.08f));
            Rect ic{c.x + 14, c.cy() - 13, 26, 26};
            if (o.icon) ui::icon(o.icon, ic.inset(3), dim(.85f), 2); else appIcon(o.path, ic);
            float sw = std::min(ui::measure(o.sub, 13, 400) + 4, c.w * .42f);
            ui::text(o.title, {c.x + 52, c.y, c.w - 72 - sw, c.h}, 15.5f, 500, kWhite);
            ui::text(o.sub, {c.r() - 16 - sw, c.y, sw, c.h}, 13, 400, dim(.62f), kRight);
            s.hit(c, "q." + std::to_string(i)).click = [i] { runResult(i); };
        }
        ui::unclip();
    }
    popDone();
}
}  // namespace

// ------------------------------------------------------------ entry points
bool modal() { return g.pop != Pop::None && g.pop != Pop::Settings; }
bool wantsKeyboard() { return g.pop == Pop::Spotlight; }

void setPop(Pop p) {
    if (p == g.pop) p = Pop::None;
    if (p == Pop::Spotlight) {
        beforeSearch = GetForegroundWindow();
        query.clear();
        search();
        g.setAnim("spot.h", 76);
    } else if (g.pop == Pop::Spotlight && p == Pop::None && !g.demo && IsWindow(beforeSearch)) {
        SetForegroundWindow(beforeSearch);
    }
    g.pop = p;
    g.setAnim("pop", 0);
    g.setAnim("drop", 0);
}
void openMenu(float x, float y, std::vector<MenuItem> items, bool above) {
    menu = std::move(items);
    menuX = x; menuY = y; menuAbove = above;
    g.pop = Pop::Menu;
    g.setAnim("pop", 0);
}
void applyPreset(int i) { g.set.look = kPresets[i].look; g.set.preset = i; g.set.save(); g.redraw(); }

void onChar(wchar_t c) {
    if (g.pop != Pop::Spotlight || c < 32 || c == 127 || query.size() > 200) return;
    query += c;
    search();
    g.redraw();
}
void onKey(WPARAM vk) {
    if (vk == VK_ESCAPE) { if (g.pop != Pop::None) setPop(Pop::None); return; }
    if (g.pop != Pop::Spotlight) return;
    int n = (int)results.size();
    if (vk == VK_BACK && !query.empty()) {
        if (GetKeyState(VK_CONTROL) < 0) query.clear(); else query.pop_back();
        search();
    } else if (vk == VK_DOWN && n) selected = (selected + 1) % n;
    else if (vk == VK_UP && n) selected = (selected + n - 1) % n;
    else if (vk == VK_RETURN) runResult(selected);
    g.redraw();
}

void tick() {
    static ULONGLONG slow = 0, fast = 0;
    ULONGLONG now = GetTickCount64();
    static ULONGLONG ears = 0;
    static bool popup = false;
    if (now - ears > 80) {
        ears = now;
        if (sys::pollVolume()) { hudUntil = now + 1500; g.overlay.dirty = true; }
        if (popup != (now < hudUntil)) { popup = !popup; g.overlay.dirty = true; }
    }
    if (now - fast > 250) {
        fast = now;
        if (!g.demo && g.overlay.w) {
            float l = gfx::brightness({0, 0, g.overlay.w, (LONG)(kBarH * g.overlay.scale)});
            float was = g.barLight;
            g.barLight = l < 0 ? 0 : l;
            if ((was > .70f) != (g.barLight > .70f)) g.overlay.dirty = true;
        }
        auto w = sys::windows();
        HWND f = GetForegroundWindow(), was = g.foreground;
        bool known = false;
        for (auto& i : w) if (i.hwnd == f) { g.foreground = f; known = true; }
        DWORD pid = 0;
        GetWindowThreadProcessId(f, &pid);
        if (!known && (pid != GetCurrentProcessId() || f == g.files.hwnd)) g.foreground = nullptr;   // the desktop, or Files
        if (g.foreground && !IsWindow(g.foreground)) g.foreground = nullptr;
        bool same = w.size() == g.windows.size() && was == g.foreground;
        for (size_t i = 0; same && i < w.size(); i++)
            same = w[i].hwnd == g.windows[i].hwnd && w[i].minimized == g.windows[i].minimized;
        // Keep a steady order in the dock and menus: known windows stay put, new ones join the end.
        std::vector<AppWindow> next;
        for (auto& o : g.windows) for (auto& i : w) if (i.hwnd == o.hwnd) next.push_back(i);
        for (auto& i : w) {
            bool have = false;
            for (auto& o : next) have |= o.hwnd == i.hwnd;
            if (!have) { next.push_back(i); same = false; }
        }
        if (next.size() != g.windows.size()) same = false;
        g.windows = next;
        if (!same) g.overlay.dirty = true;
        if (!g.demo) {
            taskbar::keepHidden();
            float inset = taskbar::heightAtBottom(MonitorFromWindow(g.overlay.hwnd, MONITOR_DEFAULTTOPRIMARY)) / g.overlay.scale;
            if (inset != g.bottomInset) { g.bottomInset = inset; g.redraw(); }
        }
    }
    if (now - slow > 1000) {
        slow = now;
        if (sys::pollStats()) g.overlay.dirty = true;
        if (!g.demo) sys::updateWeather();
        static wstring lang;
        if (lang != sys::language()) { lang = sys::language(); g.overlay.dirty = true; }
        g.widgets.dirty = true;     // second hand
        static WORD minute = 99;
        SYSTEMTIME t;
        GetLocalTime(&t);
        if (t.wMinute != minute) { minute = t.wMinute; g.overlay.dirty = true; }
        if (g.set.theme == 0 && sys::windowsUsesDark() != g.th.dark) g.updateTheme();
    }
}

void buildOverlay(Surface& s) {
    menuBar(s);
    dock(s);
    hud(s);
    switch (g.pop) {
        case Pop::Menu: drawMenu(s); break;
        case Pop::Control: controlCenter(s); break;
        case Pop::Spotlight: spotlight(s); break;
        case Pop::Settings: settingsPanel(s); break;
        default: break;
    }
}

// ----------------------------------------------------------------- widgets
void sky(const Rect& r, int code, bool day) {   // WMO weather code
    bool sun = code <= 2, cloud = code >= 1;
    auto body = [&](Rect b) {
        if (day) { ui::glyph("sun", b, rgb(0xFFC93C)); ui::icon("sun", b, rgb(0xFFC93C), 2.2f); } else ui::glyph("moon", b, rgb(0xFFE7A8));
    };
    if (sun) body(cloud ? Rect{r.x + r.w * .40f, r.y - r.h * .12f, r.w * .62f, r.h * .62f} : r);
    if (cloud) ui::glyph("cloud", {r.x - r.w * .06f, r.y, r.w, r.h}, kWhite);
    bool snow = (code >= 71 && code <= 77) || code == 85 || code == 86;
    if (code >= 95) ui::glyph("bolt", {r.cx() - r.w * .2f, r.y + r.h * .55f, r.w * .5f, r.h * .5f}, rgb(0xFFC93C));
    else if (code >= 51) for (int i = 0; i < 3; i++) {
        float x = r.x + r.w * (.24f + .2f * i), y = r.y + r.h * .90f;
        if (snow) ui::circle(x, y, r.w * .05f, kWhite); else ui::line(x, y, x - r.w * .05f, y + r.h * .15f, rgb(0x8FD0FF), r.w * .06f);
    }
}
const wchar_t* skyName(int c) {
    return c == 0 ? L"Clear" : c == 1 ? L"Mostly Clear" : c == 2 ? L"Partly Cloudy" : c == 3 ? L"Cloudy" : c < 50 ? L"Fog" : c < 60 ? L"Drizzle" :
           c < 70 ? L"Rain" : c < 80 ? L"Snow" : c < 85 ? L"Showers" : c < 90 ? L"Snow Showers" : L"Thunderstorm";
}

void buildWidgets(Surface& s) {
    if (!g.set.widgets) return;
    const float side = 163, gap = 15, x = 46, y = 70, rad = std::min(g.set.radius + 6, 40.f);
    auto card = [&](Rect r) {
        GlassPanel p{r, rad};
        p.kind = 1; p.blur = 14; p.strength = .62f;
        p.tint = {.16f, .15f, .15f, .16f};
        s.glass(p);
    };
    SYSTEMTIME now;
    GetLocalTime(&now);

    // Clock
    Rect c{x, y, side, side};
    card(c);
    float cx = c.cx(), cy = c.cy(), R = 68;
    auto spoke = [&](float turn, float from, float to, float w, Color col) {
        float a = turn * 6.2831853f;
        ui::line(cx + sinf(a) * from, cy - cosf(a) * from, cx + sinf(a) * to, cy - cosf(a) * to, col, w);
    };
    ui::softShadow({cx - R, cy - R, 2 * R, 2 * R}, R, 5, .16f);
    ui::circle(cx, cy, R, rgb(0xF1F2F4));
    for (int i = 0; i < 60; i++) spoke(i / 60.f, i % 5 ? 63.5f : 61.5f, 65.5f, i % 5 ? .8f : 1.5f, rgb(0x14161A, i % 5 ? .38f : .9f));
    for (int i = 1; i <= 12; i++) {
        float a = i / 12.f * 6.2831853f;
        ui::text(std::to_wstring(i), {cx + sinf(a) * 50.5f - 14, cy - cosf(a) * 50.5f - 10, 28, 20}, 13.5f, 600, rgb(0x14161A), kCenter);
    }
    float hour = (now.wHour % 12 + now.wMinute / 60.f) / 12, minute = (now.wMinute + now.wSecond / 60.f) / 60;
    for (auto& h : {std::make_pair(hour, 34.f), std::make_pair(minute, 53.f)}) {
        spoke(h.first, 0, h.second, 1.8f, rgb(0x0E1013));
        spoke(h.first, 9, h.second, 4.4f, rgb(0x0E1013));
    }
    spoke(now.wSecond / 60.f, -11, 60, 1.3f, rgb(0xFF9500));
    ui::circle(cx, cy, 3.4f, rgb(0xFF9500));
    ui::circle(cx, cy, 1.3f, rgb(0xF1F2F4));

    // Calendar, with weeks starting on the user's own first day
    Rect m{x + side + gap, y, side, side};
    card(m);
    wstring month = dateText(L"MMMM");
    for (auto& ch : month) ch = (wchar_t)towupper(ch);
    ui::lit(month, {m.x + 15, m.y + 11, side - 30, 18}, 12, 600, rgb(0xFF5A4F));
    DWORD first = 0;
    GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK | LOCALE_RETURN_NUMBER, (LPWSTR)&first, sizeof first / sizeof(wchar_t));
    int startDow = (first + 1) % 7;   // locale counts from Monday, SYSTEMTIME from Sunday
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int n = days[now.wMonth - 1] + (now.wMonth == 2 && (now.wYear % 4 == 0 && (now.wYear % 100 || now.wYear % 400 == 0)));
    int lead = (((now.wDayOfWeek - (now.wDay - 1)) % 7 + 7) % 7 - startDow + 7) % 7;
    auto cell = [&](int col, int line) { return Rect{m.x + 21 + col * 20 - 12, m.y + 38 + line * 17.7f - 9, 24, 18}; };
    for (int i = 0; i < 7; i++) {
        int dow = (startDow + i) % 7;
        wchar_t b[16] = L"";
        GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SSHORTESTDAYNAME1 + (dow + 6) % 7, b, 16);
        ui::lit(wstring(b).substr(0, 1), cell(i, 0), 11, 600, dim(.66f), kCenter);
    }
    for (int d = 1; d <= n; d++) {
        int k = lead + d - 1, dow = (startDow + k) % 7;
        Rect q = cell(k % 7, 1 + k / 7);
        bool today = d == now.wDay;
        if (today) ui::circle(q.cx(), q.cy() + .5f, 9, rgb(0xFF453A));
        ui::lit(std::to_wstring(d), q, 11.5f, 600, today || (dow != 0 && dow != 6) ? kWhite : dim(.62f), kCenter);
    }

    // Weather
    float left = x;
    if (g.set.weather) {
        Rect u{left, y + side + gap, side, side};
        left += side + gap;
        card(u);
        sys::Weather w = sys::weather();
        if (g.demo && !w.ok) { w.ok = true; w.city = L"Sample"; w.temp = 21; w.high = 24; w.low = 13; w.code = 2; }   // the demo window never goes online
        ui::lit(w.ok ? w.city : L"Weather", {u.x + 15, u.y + 11, side - 24, 20}, 13, 600, kWhite);
        if (w.ok) {
            ui::lit(std::to_wstring(w.temp) + L"\u00B0", {u.x + 14, u.y + 30, side - 20, 52}, 45, 400, kWhite);
            sky({u.x + 14, u.y + 86, 27, 27}, w.code, w.day);
            ui::lit(skyName(w.code), {u.x + 15, u.y + 115, side - 20, 17}, 12, 600, kWhite);
            ui::lit(L"H:" + std::to_wstring(w.high) + L"\u00B0  L:" + std::to_wstring(w.low) + L"\u00B0", {u.x + 15, u.y + 131, side - 20, 17}, 12, 600, kWhite);
        } else ui::lit(L"Waiting for a connection", {u.x + 15, u.y + 115, side - 20, 17}, 11, 500, dim(.8f));
    }

    // System
    if (g.set.system) {
        Rect u{left, y + side + gap, side, side};
        card(u);
        auto& st = sys::stats();
        struct { const wchar_t* n; float v; unsigned col; } rows[] = {{L"Processor", st.cpu, 0x5AC8FA}, {L"Memory", st.mem, 0x63E07A}, {L"Disk", st.disk, 0xFFB340}};
        for (int i = 0; i < 3; i++) {
            float ry = u.y + 14 + i * 46, v = clampf(rows[i].v, 0, 1);
            ui::lit(rows[i].n, {u.x + 15, ry, 90, 18}, 12, 600, kWhite);
            ui::lit(std::to_wstring((int)(v * 100 + .5f)) + L"%", {u.r() - 65, ry, 50, 18}, 12, 600, dim(.85f), kRight);
            ui::fill({u.x + 15, ry + 23, side - 30, 5}, 2.5f, dim(.22f));
            ui::fill({u.x + 15, ry + 23, std::max(5.f, (side - 30) * v), 5}, 2.5f, rgb(rows[i].col));
        }
    }
}
}  // namespace shell
