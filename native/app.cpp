#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <gdiplus.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Data.Json.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <mutex>
#include <thread>
#include <atomic>
#include <functional>
#include <cmath>
using namespace std;
using namespace winrt::Windows::Media::Control;
using namespace winrt::Windows::Data::Json;
using winrt::check_hresult;
using winrt::com_ptr;
using S = wstring;
using Names = set<S>;
using Session = GlobalSystemMediaTransportControlsSession;
using Manager = GlobalSystemMediaTransportControlsSessionManager;
using Status = GlobalSystemMediaTransportControlsSessionPlaybackStatus;
using Tick = ULONGLONG;
struct Config
{
    Names sources{L"Discord"}, players{L"Firefox"}, isolated;
    int delay = 500, duration = 100;
    double threshold = 1.5;
    S route, dest, probe, ref;
    bool enabled = true;
};
struct View
{
    Names sources, players;
    map<S, S> devices, locations, paths;
    map<S, double> levels, other;
    S defaultId, message = L"Starting", relay, report;
    double peak = 0;
};
Config cfg;
View view;
mutex guard;
atomic_bool done = false, refresh = true;
filesystem::path file;
S exe;
HWND window;
bool smoke = false;
atomic_int tested = 0;
S lower(S s)
{
    for (auto &c : s)
        c = towlower(c);
    return s;
}
S appName(S id)
{
    auto k = lower(id.substr(0, id.find(L';')));
    if (k.ends_with(L".exe"))
        k.resize(k.size() - 4);
    if (k.find(L"firefox") != S::npos || k == L"308046b0af4a39cb" || k == L"e7cf176e110c211b")
        return L"Firefox";
    if (k == L"msedge" || k.starts_with(L"microsoft.edge") || k.starts_with(L"microsoft.microsoftedge"))
        return L"Edge";
    if (k.find(L"chrome") != S::npos)
        return L"Chrome";
    if (k.find(L"spotify") != S::npos)
        return L"Spotify";
    if (k == L"teams" || k == L"ms-teams" || k.find(L"msteams") != S::npos)
        return L"Teams";
    if (k.starts_with(L"discord"))
        return L"Discord";
    if (k == L"winamp")
        return L"Winamp";
    if (k.find(L"skype") != S::npos)
        return L"Skype";
    return lower(id).ends_with(L".exe") ? id.substr(0, id.size() - 4) : id;
}
void load()
{
    ifstream f(file, ios::binary);
    if (!f)
        return;
    string data((istreambuf_iterator<char>(f)), {});
    if (data.starts_with("\xef\xbb\xbf"))
        data.erase(0, 3);
    auto j = JsonObject::Parse(winrt::to_hstring(data));
    Config c;
    auto list = [&](auto key, Names &n) {
        if (j.HasKey(key))
        {
            n.clear();
            for (auto v : j.GetNamedArray(key))
                n.insert(S(v.GetString()));
        }
    };
    list(L"Sources", c.sources);
    list(L"Players", c.players);
    list(L"Isolated", c.isolated);
    c.delay = clamp(int(j.GetNamedNumber(L"Delay", 500)), 0, 5000);
    c.duration = clamp(int(j.GetNamedNumber(L"Duration", 100)), 0, 2000);
    c.threshold = clamp(j.GetNamedNumber(L"Level", 1.5), .1, 100.);
    c.route = j.GetNamedString(L"Route", L"");
    c.dest = j.GetNamedString(L"Destination", L"");
    if (!c.route.empty() && !j.HasKey(L"Isolated"))
        c.isolated.insert(L"Discord");
    cfg = c;
}
void save()
{
    Config c;
    {
        lock_guard l(guard);
        c = cfg;
    }
    refresh = true;
    try
    {
        JsonObject j;
        auto list = [&](auto key, const Names &n) {
            JsonArray a;
            for (auto &s : n)
                a.Append(JsonValue::CreateStringValue(s));
            j.SetNamedValue(key, a);
        };
        list(L"Sources", c.sources);
        list(L"Players", c.players);
        list(L"Isolated", c.isolated);
        j.SetNamedValue(L"Level", JsonValue::CreateNumberValue(c.threshold));
        j.SetNamedValue(L"Delay", JsonValue::CreateNumberValue(c.delay));
        j.SetNamedValue(L"Duration", JsonValue::CreateNumberValue(c.duration));
        j.SetNamedValue(L"Route", JsonValue::CreateStringValue(c.route));
        j.SetNamedValue(L"Destination", JsonValue::CreateStringValue(c.dest));
        auto tmp = file.wstring() + L".native.tmp";
        ofstream f(tmp, ios::binary);
        f << winrt::to_string(j.Stringify());
        f.close();
        if (!f || !MoveFileEx(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw 1;
    }
    catch (...)
    {
        MessageBox(window, L"Could not save your settings.", L"AutoPause", MB_OK);
    }
}
template <class T> com_ptr<T> activate(IMMDevice *d)
{
    com_ptr<T> p;
    check_hresult(d->Activate(__uuidof(T), CLSCTX_ALL, nullptr, p.put_void()));
    return p;
}
S deviceID(IMMDevice *d)
{
    wchar_t *p = nullptr;
    check_hresult(d->GetId(&p));
    S s = p;
    CoTaskMemFree(p);
    return s;
}
struct Relay
{
    jthread thread;
    atomic_bool failed = false;
    void start(S from, S to)
    {
        failed = false;
        thread = jthread([this, from, to](stop_token stop) {
            winrt::init_apartment();
            try
            {
                auto e = winrt::create_instance<IMMDeviceEnumerator>(__uuidof(MMDeviceEnumerator));
                com_ptr<IMMDevice> a, b;
                check_hresult(e->GetDevice(from.c_str(), a.put()));
                check_hresult(e->GetDevice(to.c_str(), b.put()));
                auto in = activate<IAudioClient>(a.get()), out = activate<IAudioClient>(b.get());
                WAVEFORMATEX *fmt = nullptr;
                check_hresult(in->GetMixFormat(&fmt));
                unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> mem(fmt, CoTaskMemFree);
                check_hresult(in->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 1000000,
                                             0, fmt, nullptr));
                check_hresult(out->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                              AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                                  AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                              1000000, 0, fmt, nullptr));
                com_ptr<IAudioCaptureClient> cap;
                com_ptr<IAudioRenderClient> play;
                check_hresult(in->GetService(IID_PPV_ARGS(cap.put())));
                check_hresult(out->GetService(IID_PPV_ARGS(play.put())));
                UINT32 size;
                check_hresult(out->GetBufferSize(&size));
                check_hresult(in->Start());
                bool started = false;
                while (!stop.stop_requested())
                {
                    UINT32 n = 0, padding = 0;
                    check_hresult(cap->GetNextPacketSize(&n));
                    check_hresult(out->GetCurrentPadding(&padding));
                    if (!n || n > size - padding)
                    {
                        Sleep(3);
                        continue;
                    }
                    BYTE *src, *dst;
                    DWORD flags;
                    check_hresult(cap->GetBuffer(&src, &n, &flags, nullptr, nullptr));
                    check_hresult(play->GetBuffer(n, &dst));
                    if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT))
                        memcpy(dst, src, n * fmt->nBlockAlign);
                    check_hresult(play->ReleaseBuffer(n, flags & AUDCLNT_BUFFERFLAGS_SILENT));
                    check_hresult(cap->ReleaseBuffer(n));
                    if (!started)
                    {
                        check_hresult(out->Start());
                        started = true;
                    }
                }
                in->Stop();
                out->Stop();
            }
            catch (...)
            {
                failed = true;
            }
            winrt::uninit_apartment();
        });
    }
    ~Relay()
    {
        thread = jthread();
    }
};
struct Meter
{
    S name, id;
    com_ptr<IAudioMeterInformation> peak;
    com_ptr<ISimpleAudioVolume> vol;
};
int query(HWND h, int code)
{
    DWORD_PTR r = 0;
    return SendMessageTimeout(h, WM_USER, 0, code, SMTO_ABORTIFHUNG, 150, &r) ? int(r) : -1;
}
void toggle(HWND h)
{
    PostMessage(h, WM_COMMAND, 40046, 0);
}
struct Audio
{
    com_ptr<IMMDeviceEnumerator> devices =
        winrt::create_instance<IMMDeviceEnumerator>(__uuidof(MMDeviceEnumerator));
    Manager manager = Manager::RequestAsync().get();
    vector<Meter> meters;
    vector<pair<Session, S>> held;
    HWND wa = nullptr;
    int track = 0;
    Relay relay;
    S route;
    View v;
    Config c;
    Tick scanAt = 0, loud = 0, last = 0;
    bool triggered = false;
    void scan()
    {
        meters.clear();
        v = View{};
        com_ptr<IMMDevice> def;
        if (SUCCEEDED(devices->GetDefaultAudioEndpoint(eRender, eMultimedia, def.put())))
            v.defaultId = deviceID(def.get());
        com_ptr<IMMDeviceCollection> all;
        check_hresult(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, all.put()));
        UINT count = 0;
        all->GetCount(&count);
        for (UINT i = 0; i < count; i++)
            try
            {
                com_ptr<IMMDevice> d;
                check_hresult(all->Item(i, d.put()));
                S id = deviceID(d.get());
                com_ptr<IPropertyStore> props;
                check_hresult(d->OpenPropertyStore(STGM_READ, props.put()));
                PROPVARIANT value{};
                props->GetValue(PKEY_Device_FriendlyName, &value);
                v.devices[id] = value.vt == VT_LPWSTR ? value.pwszVal : L"Output";
                PropVariantClear(&value);
                auto mgr = activate<IAudioSessionManager2>(d.get());
                com_ptr<IAudioSessionEnumerator> sessions;
                check_hresult(mgr->GetSessionEnumerator(sessions.put()));
                int n = 0;
                sessions->GetCount(&n);
                for (int j = 0; j < n; j++)
                    try
                    {
                        com_ptr<IAudioSessionControl> sc;
                        check_hresult(sessions->GetSession(j, sc.put()));
                        AudioSessionState state;
                        check_hresult(sc->GetState(&state));
                        if (state == AudioSessionStateExpired)
                            continue;
                        DWORD pid = 0;
                        sc.as<IAudioSessionControl2>()->GetProcessId(&pid);
                        if (!pid || pid == GetCurrentProcessId())
                            continue;
                        winrt::handle h(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
                        wchar_t path[4096];
                        DWORD len = 4096;
                        if (!h || !QueryFullProcessImageName(h.get(), 0, path, &len))
                            continue;
                        auto name = appName(filesystem::path(path).filename().wstring());
                        if (lower(name).starts_with(L"autopause"))
                            continue;
                        meters.push_back(
                            {name, id, sc.as<IAudioMeterInformation>(), sc.as<ISimpleAudioVolume>()});
                        v.sources.insert(name);
                        v.paths[name] = path;
                        if (c.isolated.contains(name) && !c.route.empty())
                        {
                            if (id == c.route)
                                v.locations[name] = L"Only " + v.devices[id];
                            else if (v.locations[name].empty())
                                v.locations[name] = L"Check output / " + v.devices[id];
                        }
                        else
                            v.locations[name] = v.devices[id];
                    }
                    catch (...)
                    {
                    }
            }
            catch (...)
            {
            }
        for (auto s : manager.GetSessions())
            try
            {
                auto ctrl = s.GetPlaybackInfo().Controls();
                if (ctrl.IsPlayEnabled() || ctrl.IsPauseEnabled() || ctrl.IsPlayPauseToggleEnabled())
                    v.players.insert(appName(S(s.SourceAppUserModelId())));
            }
            catch (...)
            {
            }
        if (FindWindow(L"Winamp v1.x", nullptr))
            v.players.insert(L"Winamp");
        S dest = c.dest.empty() ? v.defaultId : c.dest, key;
        if (c.route.empty())
            v.relay = L"Off";
        else if (c.route == dest)
            v.relay = L"Choose two different outputs";
        else if (!v.devices.contains(c.route) || !v.devices.contains(dest))
            v.relay = L"Output unavailable";
        else if (!smoke)
        {
            key = c.route + L"|" + dest;
            v.relay = relay.failed ? L"Retrying relay" : L"Forwarding";
        }
        if (key != route || relay.failed)
        {
            relay.thread = jthread();
            relay.failed = false;
            route = key;
            if (!key.empty())
                relay.start(c.route, dest);
        }
    }
    bool target(S name)
    {
        return c.players.contains(name) && !(c.sources.contains(name) && v.levels[name] >= c.threshold);
    }
    S title(Session s)
    {
        try
        {
            return S(s.TryGetMediaPropertiesAsync().get().Title());
        }
        catch (...)
        {
            return {};
        }
    }
    bool control(Session s, bool pause)
    {
        auto p = s.GetPlaybackInfo();
        if (p.PlaybackStatus() != (pause ? Status::Playing : Status::Paused))
            return false;
        auto ctrl = p.Controls();
        if (ctrl.IsPlayPauseToggleEnabled() && !(pause ? ctrl.IsPauseEnabled() : ctrl.IsPlayEnabled()))
            return s.TryTogglePlayPauseAsync().get();
        return pause ? s.TryPauseAsync().get() : s.TryPlayAsync().get();
    }
    void pause()
    {
        bool nativeWA = false;
        for (auto s : manager.GetSessions())
            try
            {
                S name = appName(S(s.SourceAppUserModelId()));
                if (!target(name) || s.GetPlaybackInfo().PlaybackStatus() != Status::Playing)
                    continue;
                S t = title(s);
                if (control(s, true))
                {
                    held.emplace_back(s, t);
                    if (name == L"Winamp")
                        nativeWA = true;
                }
            }
            catch (...)
            {
            }
        HWND h = FindWindow(L"Winamp v1.x", nullptr);
        if (!nativeWA && h && target(L"Winamp") && query(h, 104) == 1)
        {
            wa = h;
            track = query(h, 125);
            toggle(h);
        }
    }
    void resume()
    {
        if (wa && wa == FindWindow(L"Winamp v1.x", nullptr) && query(wa, 104) == 3 && query(wa, 125) == track)
            toggle(wa);
        wa = nullptr;
        for (auto &[s, t] : held)
            try
            {
                if (title(s) == t)
                    control(s, false);
            }
            catch (...)
            {
            }
        held.clear();
        triggered = false;
        loud = 0;
    }
    ~Audio()
    {
        resume();
    }
#include "monitor.inl"
};
#include "ui.inl"
