using namespace Gdiplus;
constexpr int W = 720, H = 762;
S searchText;
int tab = 0, scroll = 0, maxScroll = 0, drag = -1;
double scale = 1;
NOTIFYICONDATA tray{sizeof(tray)};
S runKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
bool startup = false;
map<S, HICON> icons;
struct Hit
{
    int x, y, w, h;
    function<void()> click;
};
vector<Hit> hits;
void hit(int x, int y, int w, int h, function<void()> action)
{
    hits.push_back({x, y, w, h, action});
}
void change(function<void(Config &)> edit, bool persist = true)
{
    {
        lock_guard l(guard);
        edit(cfg);
    }
    if (persist)
        save();
    InvalidateRect(window, nullptr, FALSE);
}
void setOf(Names &n, const S &s)
{
    if (n.contains(s))
        n.erase(s);
    else
        n.insert(s);
}
int menu(vector<S> labels)
{
    HMENU m = CreatePopupMenu();
    int i = 0;
    for (auto &label : labels)
        AppendMenu(m, MF_STRING, ++i, label.c_str());
    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(window);
    int id = TrackPopupMenu(m, TPM_RETURNCMD, p.x, p.y, 0, window, nullptr);
    DestroyMenu(m);
    return id - 1;
}
void openUrl(const wchar_t *url)
{
    ShellExecute(window, L"open", url, nullptr, nullptr, SW_SHOW);
}
S number(double n)
{
    wchar_t out[40];
    swprintf_s(out, L"%.1f", n);
    return out;
}
constexpr int dark = 0x20211f, muted = 0x686966, orange = 0xeb5028, white = 0xffffff;
Color color(int value)
{
    return Color(0xff000000u | value);
}
struct Picker
{
    S title;
    vector<S> labels;
    int selected = -1, offset = 0, focus = 0;
    bool multi = false, guide = false;
    function<void(int)> select;
    void move(int delta)
    {
        if (labels.empty())
            return;
        focus = clamp(focus + delta, 0, int(labels.size()) - 1);
        offset = clamp(offset, max(0, focus - 6), focus);
    }
    void choose(int index)
    {
        if (index < 0 || index >= int(labels.size()))
            return;
        auto callback = select;
        if (!multi)
            title.clear();
        callback(index);
    }
} picker;
void pick(S title, vector<S> labels, int selected, function<void(int)> action, bool multi = false)
{
    picker = {title, labels, selected, max(0, selected - 6), max(0, selected), multi, false, action};
}
struct Motion
{
    double from, target;
    Tick at;
};
map<S, Motion> motions;
bool animating = false;
int mx = -1, my = -1;
bool hover(int x, int y, int w, int h)
{
    return mx >= x && mx < x + w && my >= y && my < y + h;
}
struct Page
{
    Graphics g;
    Page(HDC dc) : g(dc)
    {
        g.ScaleTransform(float(scale), float(scale));
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    }
    void rect(int x, int y, int w, int h, int r, int col)
    {
        if (w <= 0 || h <= 0)
            return;
        SolidBrush b(color(col));
        int d = min({w, h, r * 2});
        if (!d)
        {
            g.FillRectangle(&b, x, y, w, h);
            return;
        }
        GraphicsPath p;
        p.AddArc(x, y, d, d, 180, 90);
        p.AddArc(x + w - d, y, d, d, 270, 90);
        p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
        p.AddArc(x, y + h - d, d, d, 90, 90);
        p.CloseFigure();
        g.FillPath(&b, &p);
    }
    void text(S s, int x, int y, int width, int size = 14, int col = dark, bool bold = false)
    {
        Gdiplus::Font f(L"Segoe UI", float(size), bold ? FontStyleBold : FontStyleRegular, UnitPixel);
        SolidBrush b(color(col));
        StringFormat fmt;
        fmt.SetFormatFlags(StringFormatFlagsNoWrap);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        g.DrawString(s.c_str(), -1, &f, RectF(float(x), float(y), float(width), float(size * 2)), &fmt, &b);
    }
    void sw(int x, int y, bool on, S key)
    {
        auto now = GetTickCount64();
        auto &a = motions.try_emplace(key, Motion{double(on), double(on), 0}).first->second;
        auto position = [&] {
            double t = min(1., (now - a.at) / 190.);
            return a.from + (a.target - a.from) * t * t * (3 - 2 * t);
        };
        if (a.target != double(on))
            a = {position(), double(on), now};
        double f = position();
        if (now - a.at < 190)
            animating = true;
        auto blend = [&](int a, int b) { return int(round(a + (b - a) * f)); };
        rect(x, y, 38, 22, 11, (blend(201, 235) << 16) | (blend(202, 80) << 8) | blend(198, 40));
        SolidBrush knob(color(white));
        g.FillEllipse(&knob, float(x + 3 + 16 * f), float(y + 3), 16.f, 16.f);
    }
    void field(S label, int x, int y, int width, function<void()> action)
    {
        bool hot = hover(x, y, width, 36);
        rect(x, y, width, 36, 10, hot ? orange : 0xdededa);
        rect(x + 1, y + 1, width - 2, 34, 9, hot ? 0xfff6f1 : 0xf9f9f7);
        text(label, x + 12, y + 8, width - 48, 14);
        Pen pen(color(hot ? orange : muted), 1.7f);
        int end = x + width - 19;
        g.DrawLine(&pen, end - 5, y + 16, end, y + 21);
        g.DrawLine(&pen, end, y + 21, end + 5, y + 16);
        hit(x, y, width, 36, action);
    }
    void overlay(const Config &c, const View &v)
    {
        auto &p = picker;
        if (p.title.empty())
            return;
        SolidBrush shade(Color(104, 24, 22, 19));
        g.FillRectangle(&shade, 0, 0, W, H);
        hits.clear();
        auto close = []() { picker.title.clear(); };
        hit(0, 0, W, H, close);
        int count = min(7, int(p.labels.size())), height = p.guide ? 370 : 157 + max(count, 1) * 49;
        int top = (H - height) / 2;
        rect(84, top, 552, height, 22, white);
        hit(84, top, 552, height, [] {});
        text(p.title, 110, top + 21, 436, 22, dark, true);
        button(L"Close", 540, top + 17, 70, close);
        text(p.guide   ? L"Optional  /  For apps that mirror unrelated audio"
             : p.multi ? L"Select all apps that should use the dedicated output."
                       : L"Choose one option",
             110, top + 55, 492, 13, muted);
        if (p.guide)
        {
            vector<S> steps = {L"Download VB-CABLE, extract the package, run setup as",
                               L"administrator and restart Windows.",
                               L"Keep speakers as default. Choose CABLE Input here and",
                               L"in each affected app. Forward to your speakers.",
                               L"Enable the apps under Isolate apps and Sources. Restore",
                               L"their default outputs before quitting AutoPause."};
            for (int i = 0; i < 3; i++)
            {
                int y = top + 99 + i * 66;
                rect(110, y, 28, 28, 14, 0xffe6da);
                text(to_wstring(i + 1), 118, y + 4, 18, 14, orange, true);
                text(steps[i * 2], 149, y, 460);
                text(steps[i * 2 + 1], 149, y + 21, 460);
            }
            button(L"Open VB-Audio website", 110, top + height - 56, 201,
                   [] { openUrl(L"https://vb-audio.com/Cable/"); });
            return;
        }
        if (!count)
            text(L"Start playback in an app to see it here.", 110, top + 100, 460);
        for (int i = 0; i < count; i++)
        {
            int k = i + p.offset, y = top + 88 + i * 49;
            auto name = p.labels[k];
            bool active = p.multi ? c.isolated.contains(name) : k == p.selected;
            bool hot = hover(103, y, 508, 45);
            rect(103, y, 508, 45, 11, active ? 0xffebe1 : hot || k == p.focus ? 0xf1f1ee : white);
            int left = 117;
            if (v.paths.contains(name))
            {
                auto path = v.paths.at(name);
                if (icons[path])
                {
                    Bitmap img(icons[path]);
                    g.DrawImage(&img, 117, y + 10, 25, 25);
                    left += 37;
                }
            }
            text(name, left, y + 12, 546 - left, 15, active ? 0xa63316 : dark, active);
            if (p.multi)
                sw(557, y + 11, active, L"isolate:" + name);
            else
            {
                rect(570, y + 13, 19, 19, 10, active ? orange : 0xcacac6);
                rect(572, y + 15, 15, 15, 8, white);
                if (active)
                    rect(575, y + 18, 9, 9, 5, orange);
            }
            hit(103, y, 508, 45, [k] { picker.choose(k); });
        }
        int bottom = top + height - 53;
        if (p.labels.size() > 7)
        {
            button(L"Previous", 110, bottom, 88, [] {
                picker.offset = max(0, picker.offset - 7);
                picker.focus = picker.offset;
            });
            button(L"Next", 205, bottom, 67, [] {
                picker.offset = min(int(picker.labels.size()) - 7, picker.offset + 7);
                picker.focus = picker.offset;
            });
            text(to_wstring(p.offset + 1) + L" - " + to_wstring(p.offset + count) + L" of " +
                     to_wstring(p.labels.size()),
                 282, bottom + 7, 200, 13, muted);
        }
        button(p.multi ? L"Done" : L"Cancel", 521, bottom, 88, close);
    }
    void button(S s, int x, int y, int width, function<void()> fn)
    {
        rect(x, y, width, 34, 9, hover(x, y, width, 34) ? 0xffdfd0 : 0xecece7);
        text(s, x + 11, y + 7, width - 16, 13, dark, true);
        hit(x, y, width, 34, fn);
    }
    void icon(S path, S name, int y)
    {
        if (!icons.contains(path) && !path.empty() && !path.starts_with(L"\\\\"))
        {
            SHFILEINFO info{};
            SHGetFileInfo(path.c_str(), 0, &info, sizeof(info), SHGFI_ICON | SHGFI_LARGEICON);
            icons[path] = info.hIcon;
        }
        if (icons[path])
        {
            Bitmap image(icons[path]);
            g.DrawImage(&image, 51, y + 15, 28, 28);
        }
        else
        {
            rect(51, y + 15, 28, 28, 8, 0xeaeae5);
            text(name.substr(0, 1), 58, y + 19, 19, 14, dark, true);
        }
    }
    void render()
    {
        hits.clear();
        View v;
        Config c;
        {
            lock_guard l(guard);
            v = view;
            c = cfg;
        }
        g.Clear(color(0xf8f8f5));
        rect(32, 20, 34, 34, 10, orange);
        for (int i = 0; i < 6; i++)
        {
            int a = 3 + min(i, 5 - i) * 4;
            rect(38 + i * 4, 37 - a, 3, 2 * a, 2, white);
        }
        text(L"AutoPause", 76, 19, 260, 23, dark, true);
        text(L"Monitoring", 557, 26, 91, 14, dark, true);
        sw(650, 26, c.enabled, L"power");
        hit(550, 16, 142, 40, [] { change([](Config &a) { a.enabled = !a.enabled; }, false); });
        rect(32, 73, 656, 148, 21, 0x1c1c1c);
        for (int j = 0; j < 34; j++)
        {
            double t = j / 34.;
            Pen p(Color(175, 255, BYTE(75 + 92 * t), BYTE(35 + 70 * t)), .85f);
            PointF points[141];
            for (int i = 0; i <= 140; i++)
            {
                double x = i / 140., a = sin(9 * x + 2.6 * t) * .08 + sin(14 * x - 3.5 * t) * .09 -
                                         .4 * exp(-pow(x - .59 - .26 * t, 2) / .012) +
                                         .23 * exp(-pow(x - .25 - .34 * t, 2) / .024);
                points[i] = {float(350 + 325 * x),
                             float(148 + min(x * 3, 1.) * (a * (110 + min(25., v.peak)) + 13 * t))};
            }
            g.DrawLines(&p, points, 141);
        }
        rect(57, 100, 8, 8, 4, orange);
        text(L"LIVE INPUT    /    " + number(v.peak) + L"%", 74, 94, 260, 12, white, true);
        text(v.message, 53, 118, 310, 30, white, true);
        text(number(c.threshold) + L"% threshold   /   " + to_wstring(c.duration) + L" ms detection   /   " +
                 to_wstring(c.delay) + L" ms resume",
             55, 184, 340, 12, white);
        if (!c.route.empty())
        {
            text(v.relay + L"   /   " + v.devices[c.route] + L"  →  " +
                     v.devices[c.dest.empty() ? v.defaultId : c.dest],
                 35, 230, 648, 12, muted);
            hit(32, 222, 654, 25, [] {
                tab = 3;
                scroll = 0;
            });
        }
        vector<S> tabs = {L"Sources", L"Players", L"Timing", L"Settings", L"Check loopback"};
        rect(32, 288, 656, 1, 0, 0xdededa);
        for (int i = 0; i < 5; i++)
        {
            int x = 32 + 124 * i;
            text(tabs[i], x, 256, 150, 15, i == tab ? dark : muted, true);
            if (tab == i)
                rect(x, 286, i == 4 ? 125 : 75, 3, 1, orange);
            hit(x, 250, i == 4 ? 150 : 120, 38, [i] {
                tab = i;
                scroll = 0;
                searchText.clear();
            });
        }
        text(vector<S>{L"Listen to", L"Pause media in", L"Detection & playback", L"Audio routing",
                       L"Do I need isolation?"}[tab],
             32, 304, 580, 21, dark, true);
        rect(32, 349, 656, 354, 16, white);
        maxScroll = 0;
        if (tab < 2)
        {
            text(tab ? L"Live media sessions. Active sources never pause themselves."
                     : L"Green shows monitored audio. Amber shows audio outside the isolated output.",
                 33, 332, 650, 12, muted);
            text(searchText.empty() ? L"Type to search" : L"Search: " + searchText, 465, 310, 215, 13, muted);
            auto list = tab ? v.players : v.sources;
            if (!searchText.empty())
                erase_if(list, [](const S &n) { return lower(n).find(lower(searchText)) == S::npos; });
            auto &selected = tab ? c.players : c.sources;
            maxScroll = max(0, int(list.size()) - 6);
            scroll = min(scroll, maxScroll);
            int i = 0;
            for (auto name : list)
            {
                int k = i++ - scroll;
                if (k < 0 || k >= 6)
                    continue;
                int y = 349 + k * 59;
                if (k)
                    rect(51, y, 615, 1, 0, 0xeeeeea);
                icon(v.paths[name], name, y);
                text(name, 92, y + (tab ? 19 : 8), tab ? 490 : 220, 15, dark, true);
                if (!tab)
                {
                    text(v.locations[name], 92, y + 30, 225, 12, muted);
                    double a = v.levels[name], b = v.other[name], level = max(a, b);
                    for (int z = 0; z < 33; z++)
                        rect(335 + z * 6, y + 22, 3, 15, 0,
                             z < 33 * sqrt(level / 100) ? (b > a ? 0xed9d24 : 0x20aa82) : 0xecece8);
                    text(number(level) + L"%", 549, y + 19, 68, 13, muted);
                }
                sw(625, y + 19, selected.contains(name), to_wstring(tab) + L":" + name);
                hit(40, y, 628, 58,
                    [name] { change([&](Config &a) { setOf(tab ? a.players : a.sources, name); }); });
            }
            if (list.empty())
                text(L"Start playback in an app to discover it here.", 56, 378, 590, 15, muted);
        }
        else if (tab == 2)
        {
            for (int i = 0; i < 3; i++)
            {
                int y = 369 + i * 110;
                text(vector<S>{L"Detection level", L"Detection duration", L"Resume delay"}[i], 55, y, 450, 16,
                     dark, true);
                text(vector<S>{number(c.threshold) + L"%", to_wstring(c.duration) + L" ms",
                               to_wstring(c.delay) + L" ms"}[i],
                     573, y, 90, 15, orange, true);
                double f = i == 0 ? sqrt(c.threshold / 100) : i == 1 ? c.duration / 2000. : c.delay / 5000.;
                rect(60, y + 51, 600, 6, 3, 0xe7e6e2);
                rect(60, y + 51, int(600 * f), 6, 3, orange);
                rect(51 + int(600 * f), y + 45, 18, 18, 9, orange);
                hit(51, y + 33, 620, 42, [i] {
                    drag = i;
                    SetCapture(window);
                });
            }
        }
        else if (tab == 3)
        {
            text(L"Direct monitoring works for most apps. Only isolate apps that mirror other audio.", 51,
                 362, 620, 13, muted);
            for (int i = 0; i < 2; i++)
            {
                S id = i ? c.dest : c.route;
                text(i ? L"Forward to" : L"Dedicated output", 51, 397 + i * 43, 150, 14, dark, true);
                field(id.empty() ? (i ? L"Default / " + v.devices[v.defaultId] : L"Off / all outputs")
                      : v.devices.contains(id) ? v.devices[id]
                                               : L"Device unavailable",
                      202, 390 + i * 43, 461, [i, v, id] {
                          vector<S> labels = {i ? L"Default speakers" : L"Off / all outputs"}, ids = {L""};
                          for (auto &[id, name] : v.devices)
                              if (!id.empty())
                              {
                                  ids.push_back(id);
                                  labels.push_back(name);
                              }
                          int k = int(find(ids.begin(), ids.end(), id) - ids.begin());
                          pick(i ? L"Forward to" : L"Dedicated output", labels, k < int(ids.size()) ? k : -1,
                               [ids, i](int index) {
                                   change([&](Config &a) { (i ? a.dest : a.route) = ids[index]; });
                               });
                      });
            }
            text(L"Route isolated apps manually. The entire dedicated mix is forwarded until exit.", 51, 479,
                 621, 13, muted);
            button(L"Isolate apps (" + to_wstring(c.isolated.size()) + L")", 51, 506, 158, [v, c] {
                auto names = v.sources;
                names.insert(c.isolated.begin(), c.isolated.end());
                vector<S> ids(names.begin(), names.end());
                pick(
                    L"Isolate apps", ids, -1,
                    [ids](int i) { change([&](Config &a) { setOf(a.isolated, ids[i]); }); }, true);
            });
            button(L"Windows mixer", 221, 506, 150, [] { openUrl(L"ms-settings:apps-volume"); });
            bool cable = false;
            for (auto &[id, name] : v.devices)
                if (lower(name).find(L"cable input") != S::npos)
                    cable = true;
            button(cable ? L"VB-CABLE detected" : L"Virtual cable setup", 383, 506, 180, [] {
                picker = {};
                picker.title = L"Virtual cable setup";
                picker.guide = true;
            });
            text(v.devices.size() < 2
                     ? L"Only one output detected. Use direct monitoring or see virtual cable setup."
                     : L"Keep media on your speakers. Restore isolated apps to Default before quitting.",
                 51, 555, 620, 13, muted);
            text(L"Start with Windows", 51, 633, 390, 16, dark, true);
            sw(624, 633, startup, L"startup");
            hit(48, 617, 619, 56, [] {
                S command = L"\"" + exe + L"\" --tray";
                LONG err = startup ? RegDeleteKeyValue(HKEY_CURRENT_USER, runKey.c_str(), L"AutoPause")
                                   : RegSetKeyValue(HKEY_CURRENT_USER, runKey.c_str(), L"AutoPause", REG_SZ,
                                                    command.c_str(), DWORD((command.size() + 1) * 2));
                if (!err)
                    startup = !startup;
                else
                    MessageBox(window, L"Cannot change startup.", L"AutoPause", MB_OK);
            });
        }
        else
        {
            text(L"Keep the source connected but quiet. Play varied sound in another app on the same", 51,
                 370, 620, 14);
            text(L"output. Auto-pause is suspended for eight seconds. Only meter levels are compared.", 51,
                 392, 620, 14);
            static S quiet, playing;
            for (int i = 0; i < 2; i++)
            {
                text(i ? L"Playing app" : L"Quiet source", 51, 442 + i * 50, 148, 14, dark, true);
                S selected = i ? playing : quiet;
                field(selected.empty() ? L"Choose an app" : selected, 210, 434 + i * 50, 442,
                      [i, v, c, selected] {
                          if (!c.probe.empty())
                              return;
                          vector<S> names(v.sources.begin(), v.sources.end());
                          erase(names, i ? quiet : playing);
                          int k = int(find(names.begin(), names.end(), selected) - names.begin());
                          pick(i ? L"Playing app" : L"Quiet source", names, k < int(names.size()) ? k : -1,
                               [names, i](int index) { (i ? playing : quiet) = names[index]; });
                      });
            }
            button(c.probe.empty() ? L"Run check" : L"Cancel", 51, 548, 126, [] {
                change(
                    [](Config &a) {
                        if (!a.probe.empty())
                            a.probe.clear();
                        else if (quiet != playing && !quiet.empty() && !playing.empty())
                        {
                            a.probe = quiet;
                            a.ref = playing;
                        }
                    },
                    false);
            });
            text(v.report.empty() ? L"Select two different apps. Matching peaks may indicate loopback."
                                  : v.report,
                 51, 609, 615, 14, muted);
        }
        if (maxScroll)
        {
            rect(677, 361, 4, 328, 2, 0xf1f1ee);
            rect(677, 361 + scroll * 270 / maxScroll, 4, 58, 2, 0xb8b8b4);
            button(L"↑", 337, 714, 40, [] { scroll = max(0, scroll - 1); });
            button(L"↓", 385, 714, 40, [] { scroll = min(maxScroll, scroll + 1); });
        }
        text(L"Close hides AutoPause in the tray", 33, 721, 300, 13, muted);
        button(L"Quit AutoPause", 554, 714, 134, [] { PostQuitMessage(0); });
        overlay(c, v);
    }
};
void adjust(int x)
{
    double f = clamp((x - 60) / 600., 0., 1.);
    change(
        [&](Config &a) {
            if (drag == 0)
                a.threshold = max(.1, round(f * f * 1000) / 10);
            if (drag == 1)
                a.duration = int(round(f * 80)) * 25;
            if (drag == 2)
                a.delay = int(round(f * 100)) * 50;
        },
        false);
}
LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int x = int(short(LOWORD(l)) / scale), y = int(short(HIWORD(l)) / scale);
    switch (m)
    {
    case WM_KEYDOWN:
        if (!picker.title.empty())
        {
            if (w == VK_ESCAPE)
                picker.title.clear();
            else if (w == VK_UP || w == VK_DOWN)
                picker.move(w == VK_UP ? -1 : 1);
            else if (w == VK_RETURN || w == VK_SPACE)
                picker.choose(picker.focus);
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_CHAR:
        if (!picker.title.empty())
            return 0;
        if (tab < 2)
        {
            if (w == VK_ESCAPE)
                searchText.clear();
            else if (w == VK_BACK)
            {
                if (!searchText.empty())
                    searchText.pop_back();
            }
            else if (w >= 32 && searchText.size() < 48)
                searchText += wchar_t(w);
            scroll = 0;
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_CLOSE:
        ShowWindow(h, SW_HIDE);
        return 0;
    case WM_ENDSESSION:
        if (w)
            PostQuitMessage(0);
        return 0;
    case WM_TIMER:
        if (smoke && (tested >= 32 || w > 1))
        {
            int result = tested >= 32 ? 0 : 2;
            HDC screen = GetDC(h), buffer = CreateCompatibleDC(screen);
            auto bmp = CreateCompatibleBitmap(screen, int(W * scale), int(H * scale));
            auto old = SelectObject(buffer, bmp);
            for (tab = 0; tab < 5; tab++)
            {
                Page page(buffer);
                page.render();
                if (hits.size() < 7 || page.g.GetLastStatus() != Ok)
                    result = 5;
            }
            {
                tab = 3;
                int selection = -1;
                pick(L"Dedicated output", vector<S>(12, L"Example speakers"), 0,
                     [&](int n) { selection = n; });
                picker.move(9);
                Page page(buffer);
                page.render();
                if (picker.offset != 3 || hits.size() < 10 || page.g.GetLastStatus() != Ok)
                    result = 6;
                picker.choose(9);
                if (selection != 9 || !picker.title.empty())
                    result = 7;
                pick(L"Isolate apps", {L"Example"}, -1, [&](int n) { selection = n; }, true);
                page.render();
                picker.choose(0);
                if (selection != 0 || picker.title.empty())
                    result = 8;
                picker = {};
                page.sw(20, 20, false, L"test");
                page.sw(20, 20, true, L"test");
                if (!animating || motions[L"test"].target != 1)
                    result = 9;
            }
            SelectObject(buffer, old);
            DeleteObject(bmp);
            DeleteDC(buffer);
            ReleaseDC(h, screen);
            PostQuitMessage(result);
            return 0;
        }
        if (IsWindowVisible(h))
            InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        HDC buffer = CreateCompatibleDC(dc);
        auto bmp = CreateCompatibleBitmap(dc, r.right, r.bottom);
        auto old = SelectObject(buffer, bmp);
        {
            Page page(buffer);
            animating = false;
            page.render();
            if (animating)
                SetTimer(h, 3, 16, nullptr);
            else
                KillTimer(h, 3);
        }
        BitBlt(dc, 0, 0, r.right, r.bottom, buffer, 0, 0, SRCCOPY);
        SelectObject(buffer, old);
        DeleteObject(bmp);
        DeleteDC(buffer);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEWHEEL:
        if (!picker.title.empty())
        {
            picker.offset = clamp(picker.offset + (GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1), 0,
                                  max(0, int(picker.labels.size()) - 7));
            picker.focus = picker.offset;
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        scroll = clamp(scroll + (GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1), 0, maxScroll);
        return 0;
    case WM_LBUTTONDOWN:
        for (int j = int(hits.size()) - 1; j >= 0; j--)
        {
            auto b = hits[j];
            if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h)
            {
                b.click();
                break;
            }
        }
        if (drag >= 0)
            adjust(x);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_MOUSEMOVE:
        mx = x;
        my = y;
        InvalidateRect(h, nullptr, FALSE);
        if (drag >= 0)
            adjust(x);
        return 0;
    case WM_LBUTTONUP:
        if (drag >= 0)
        {
            adjust(x);
            drag = -1;
            ReleaseCapture();
            save();
        }
        return 0;
    case WM_CAPTURECHANGED:
        drag = -1;
        return 0;
    case WM_APP + 1:
        if (l == WM_LBUTTONUP)
        {
            ShowWindow(h, SW_RESTORE);
            SetForegroundWindow(h);
        }
        if (l == WM_RBUTTONUP)
        {
            int k = menu({L"Open AutoPause", L"Quit"});
            if (k == 0)
                ShowWindow(h, SW_RESTORE);
            if (k == 1)
                PostQuitMessage(0);
        }
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR args, int)
{
    smoke = wcsstr(args, L"--smoke") != nullptr;
    winrt::handle instance(CreateMutex(
        nullptr, FALSE, smoke ? L"Local\\AutoPauseNativeTest" : L"Local\\DiscordFirefoxAutoPause"));
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        if (!smoke)
            MessageBox(nullptr, L"Quit the running AutoPause from the tray first.", L"AutoPause", MB_OK);
        return 1;
    }
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    GdiplusStartupInput input;
    ULONG_PTR token;
    GdiplusStartup(&token, &input, nullptr);
    wchar_t path[32768];
    GetModuleFileName(nullptr, path, 32768);
    exe = path;
    GetEnvironmentVariable(L"LOCALAPPDATA", path, 32768);
    file = filesystem::path(path) / L"AutoPause" / L"settings.json";
    if (!smoke)
        try
        {
            filesystem::create_directories(file.parent_path());
            load();
        }
        catch (...)
        {
            MessageBox(nullptr, L"Could not read settings. Using defaults.", L"AutoPause", MB_OK);
        }
    DWORD bytes = 0;
    startup = RegGetValue(HKEY_CURRENT_USER, runKey.c_str(), L"AutoPause", RRF_RT_REG_SZ, nullptr, nullptr,
                          &bytes) == 0;
    if (startup)
    {
        vector<wchar_t> cmd(bytes / 2 + 1);
        startup = RegGetValue(HKEY_CURRENT_USER, runKey.c_str(), L"AutoPause", RRF_RT_REG_SZ, nullptr,
                              cmd.data(), &bytes) == 0 &&
                  lower(cmd.data()).find(lower(exe)) != S::npos;
    }
    WNDCLASS wc{};
    wc.hInstance = inst;
    wc.lpszClassName = L"AutoPauseNative";
    wc.lpfnWndProc = proc;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(1));
    RegisterClass(&wc);
    RECT work;
    SystemParametersInfo(SPI_GETWORKAREA, 0, &work, 0);
    scale = min(
        {GetDpiForSystem() / 96., (work.bottom - work.top - 60.) / H, (work.right - work.left - 20.) / W});
    DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rect{0, 0, LONG(W * scale), LONG(H * scale)};
    AdjustWindowRectExForDpi(&rect, style, FALSE, 0, GetDpiForSystem());
    int width = rect.right - rect.left, height = rect.bottom - rect.top;
    window =
        CreateWindow(wc.lpszClassName, L"AutoPause", style, (work.left + work.right - width) / 2,
                     (work.top + work.bottom - height) / 2, width, height, nullptr, nullptr, inst, nullptr);
    if (!window)
        return 3;
    tray.hWnd = window;
    tray.uID = 1;
    tray.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    tray.uCallbackMessage = WM_APP + 1;
    tray.hIcon = wc.hIcon;
    wcscpy_s(tray.szTip, L"AutoPause");
    if (!smoke)
    {
        bool added = Shell_NotifyIcon(NIM_ADD, &tray);
        if (!added || !wcsstr(args, L"--tray"))
            ShowWindow(window, SW_SHOW);
    }
    else
    {
        SetTimer(window, 2, 12000, nullptr);
        for (tab = 0; tab < 5; tab++)
            RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        tab = 0;
    }
    thread worker([] {
        winrt::init_apartment();
        while (!done)
            try
            {
                Audio audio;
                if (smoke && !audio.selfTest())
                {
                    PostMessage(window, WM_TIMER, 2, 0);
                    break;
                }
                while (!done)
                {
                    audio.tick();
                    Sleep(40);
                }
            }
            catch (...)
            {
                {
                    lock_guard l(guard);
                    view.message = L"Audio unavailable";
                }
                Sleep(1000);
            }
        winrt::uninit_apartment();
    });
    SetTimer(window, 1, 65, nullptr);
    MSG msg{};
    while (GetMessage(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    done = true;
    worker.join();
    if (!smoke)
        Shell_NotifyIcon(NIM_DELETE, &tray);
    DestroyWindow(window);
    for (auto &[path, icon] : icons)
        if (icon)
            DestroyIcon(icon);
    GdiplusShutdown(token);
    winrt::uninit_apartment();
    return int(msg.wParam);
}
