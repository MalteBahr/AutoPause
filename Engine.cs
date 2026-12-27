global using System;
global using System.IO;
global using System.Linq;
global using System.Collections.Generic;
global using System.Threading;
global using System.Threading.Tasks;
using System.Diagnostics;
using System.Runtime.InteropServices;
using NAudio.CoreAudioApi;
using Windows.Media.Control;
using Session = Windows.Media.Control.GlobalSystemMediaTransportControlsSession;
using Status = Windows.Media.Control.GlobalSystemMediaTransportControlsSessionPlaybackStatus;

sealed class Settings
{
    public List<string> Sources { get; set; } = ["Discord"];
    public List<string> Players { get; set; } = ["Firefox"];
    public int Delay { get; set; } = 500;
    public int Duration { get; set; } = 100;
    public double Level { get; set; } = 1.5;
    public string Route { get; set; } = "";
    public List<string> Isolated { get; set; } = [];
    public static Settings Load(string json)
    {
        using var doc = System.Text.Json.JsonDocument.Parse(json);
        var c = System.Text.Json.JsonSerializer.Deserialize<Settings>(json) ?? new();
        c.Route ??= ""; c.Destination ??= ""; c.Sources ??= []; c.Players ??= []; c.Isolated ??= [];
        if (c.Route != "" && !doc.RootElement.TryGetProperty("Isolated", out _)) c.Isolated = ["Discord"];
        c.Delay = Math.Clamp(c.Delay, 0, 5000); c.Duration = Math.Clamp(c.Duration, 0, 2000); c.Level = Math.Clamp(c.Level, .1, 100);
        return c;
    }
    public bool OnRoute(string name, string device) =>
        Route == "" || !Isolated.Contains(name, StringComparer.OrdinalIgnoreCase) || device == Route;
    public string? RouteProblem(Dictionary<string, string> outputs, string destination)
    {
        if (Route == "") return null;
        if (!outputs.ContainsKey(Route)) return "Dedicated output disconnected";
        if (!outputs.ContainsKey(destination)) return "Playback device unavailable";
        if (Route == destination) return "Choose two different outputs to prevent feedback";
        return null;
    }
    public string Destination { get; set; } = "";
}

sealed class Engine(Settings config) : IDisposable
{
    readonly MMDeviceEnumerator devices = new();
    readonly List<(AudioSessionControl meter, string name, string device)> meters = [];
    readonly List<(Session session, string title)> held = [];
    GlobalSystemMediaTransportControlsSessionManager? manager;
    Relay? relay;
    string? routeKey;
    long nextScan, last, start = -1;
    bool triggered;
    IntPtr winamp;
    string track = "";
    public HashSet<string> Sources = new(StringComparer.OrdinalIgnoreCase);
    public HashSet<string> Players = new(StringComparer.OrdinalIgnoreCase);
    public Dictionary<string, string> Outputs = new();
    public readonly Dictionary<string, double> Levels = new(StringComparer.OrdinalIgnoreCase), Other = new(StringComparer.OrdinalIgnoreCase);
    public LoopbackCheck Probe { get; } = new();
    readonly Dictionary<(string name, string device), double> readings = new();
    // Retrieve installed app artwork locally. Never send executable paths to WebView.
    public Dictionary<string, string> Icons { get; } = new(StringComparer.OrdinalIgnoreCase);
    void ReadIcon(Process process, string name)
    {
        if (Icons.ContainsKey(name)) return;
        try
        {
            var path = process.MainModule?.FileName;
            if (string.IsNullOrEmpty(path) || new Uri(path).IsUnc) return;
            using var icon = System.Drawing.Icon.ExtractAssociatedIcon(path);
            if (icon == null) return;
            using var image = icon.ToBitmap();
            using var stream = new MemoryStream();
            image.Save(stream, System.Drawing.Imaging.ImageFormat.Png);
            Icons[name] = "data:image/png;base64," + Convert.ToBase64String(stream.ToArray());
        }
        catch (Exception e) when (e is System.ComponentModel.Win32Exception or InvalidOperationException or ArgumentException or IOException or UnauthorizedAccessException or ExternalException or NotSupportedException)
        { /* Protected and short-lived processes use a letter instead. */ }
    }
    public double Peak;
    public string Message = "Starting audio…";
    public bool Enabled = true;
    public void Refresh() => nextScan = 0;
    public void Discover()
    {
        Outputs.Clear();
        foreach (var d in devices.EnumerateAudioEndPoints(DataFlow.Render, DeviceState.Active))
            using (d) Outputs[d.ID] = d.FriendlyName;
    }
    static string Name(string id)
    {
        var key = id.Split(';')[0].ToLowerInvariant();
        if (key is "308046b0af4a39cb" or "e7cf176e110c211b" || key.Contains("firefox")) return "Firefox";
        if (key is "winamp" or "winamp.exe") return "Winamp";
        if (key.Contains("spotify")) return "Spotify";
        if (key is "msedge" or "msedge.exe" or "microsoftedge" || key.StartsWith("microsoft.microsoftedge_") || key.StartsWith("microsoft.edge.")) return "Edge";
        if (key.Contains("chrome")) return "Chrome";
        if (key.Contains("skype")) return "Skype";
        if (key is "teams" or "ms-teams" || key.Contains("msteams")) return "Teams";
        if (key is "discordcanary" or "discordptb" or "discord") return "Discord";
        return key.EndsWith(".exe") ? id[..^4] : id;
    }
    public string RelayStatus = "Checking outputs";
    public string DefaultId = "";
    public Dictionary<string, List<string>> Locations = new(StringComparer.OrdinalIgnoreCase);
    void UpdateRelay(bool test)
    {
        DefaultId = "";
        try
        {
            if (devices.HasDefaultAudioEndpoint(DataFlow.Render, Role.Multimedia))
            {
                using var current = devices.GetDefaultAudioEndpoint(DataFlow.Render, Role.Multimedia);
                DefaultId = current.ID;
            }
            if (config.Route == "") { if (relay != null) Reset(); RelayStatus = "Off"; return; }
            var destination = config.Destination == "" ? DefaultId : config.Destination;
            var problem = config.RouteProblem(Outputs, destination);
            if (problem != null) { if (relay != null) Reset(); RelayStatus = problem; return; }
            if (test) { RelayStatus = "Preview only"; return; }
            var key = config.Route + "|" + destination;
            if (routeKey != key)
            {
                Reset();
                using var source = devices.GetDevice(config.Route);
                using var dest = devices.GetDevice(destination);
                relay = new Relay(source, dest);
                routeKey = key;
            }
            relay?.Check();
            RelayStatus = "Forwarding";
        }
        catch (Exception e) { Reset(); RelayStatus = "Relay stopped - " + e.Message; }
    }
    void Scan(bool test)
    {
        foreach (var m in meters) m.meter.Dispose();
        meters.Clear();
        Sources.Clear(); Players.Clear();
        Discover(); Locations.Clear(); UpdateRelay(test);
        foreach (var d in devices.EnumerateAudioEndPoints(DataFlow.Render, DeviceState.Active))
            using (d)
            {
                try
                {
                    var sessions = d.AudioSessionManager.Sessions;
                    for (int i = 0; i < sessions.Count; i++)
                    {
                        var m = sessions[i];
                        try
                        {
                            if ((int)m.State == 2 || m.GetProcessID == 0 || m.GetProcessID == Environment.ProcessId) continue;
                            using var p = Process.GetProcessById((int)m.GetProcessID);
                            if (p.ProcessName.Equals("AutoPause", StringComparison.OrdinalIgnoreCase)) continue;
                            var name = Name(p.ProcessName);
                            Sources.Add(name);
                            ReadIcon(p, name);
                            if (!Locations.TryGetValue(name, out var locations)) Locations[name] = locations = [];
                            if (!locations.Contains(d.ID)) locations.Add(d.ID);
                            meters.Add((m, name, d.ID));
                            m = null!;
                        }
                        catch (Exception e) when (e is ArgumentException or InvalidOperationException or COMException or System.ComponentModel.Win32Exception) { }
                        finally { m?.Dispose(); }
                    }
                }
                catch (COMException) { }
            }
        foreach (var s in manager!.GetSessions())
        {
            try
            {
                var controls = s.GetPlaybackInfo()?.Controls;
                if (controls != null && (controls.IsPauseEnabled || controls.IsPlayEnabled || controls.IsPlayPauseToggleEnabled))
                    Players.Add(Name(s.SourceAppUserModelId));
            }
            catch (COMException) { }
        }
        if (FindWindow("Winamp v1.x", null) != 0) Players.Add("Winamp");
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindow(string cls, string? title);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr SendMessageTimeout(IntPtr h, uint msg, nint w, nint l, uint flags, uint timeout, out nint result);
    static int Query(IntPtr h, int code) => SendMessageTimeout(h, 1024, 0, code, 2, 150, out var r) == 0 ? -1 : (int)r;
    static void Command(IntPtr h, int code) => SendMessageTimeout(h, 273, code, 0, 2, 150, out _);
    internal bool IsTarget(string name) =>
        config.Players.Contains(name, StringComparer.OrdinalIgnoreCase) &&
        !(config.Sources.Contains(name, StringComparer.OrdinalIgnoreCase) && Levels.GetValueOrDefault(name) >= config.Level);

    static async Task<bool> Control(Session session, bool pause)
    {
        var info = session.GetPlaybackInfo();
        if (info?.PlaybackStatus != (pause ? Status.Playing : Status.Paused)) return false;
        if (pause && info.Controls.IsPauseEnabled) return await session.TryPauseAsync();
        if (!pause && info.Controls.IsPlayEnabled) return await session.TryPlayAsync();
        if (info.Controls.IsPlayPauseToggleEnabled) return await session.TryTogglePlayPauseAsync();
        return pause ? await session.TryPauseAsync() : await session.TryPlayAsync();
    }

    static async Task<string> Title(Session s)
    {
        try { return (await s.TryGetMediaPropertiesAsync())?.Title ?? ""; }
        catch (Exception e) when (e is COMException or UnauthorizedAccessException or NotSupportedException) { return ""; }
    }
    async Task Pause()
    {
        bool nativeWinamp = false;
        foreach (var s in manager!.GetSessions())
        {
            try
            {
                var name = Name(s.SourceAppUserModelId);
                if (!IsTarget(name) || s.GetPlaybackInfo()?.PlaybackStatus != Status.Playing) continue;
                var title = await Title(s);
                if (await Control(s, true))
                {
                    held.Add((s, title));
                    nativeWinamp |= name.Equals("winamp", StringComparison.OrdinalIgnoreCase);
                }
            }
            catch (Exception e) when (e is COMException or InvalidOperationException or UnauthorizedAccessException) { }
        }
        var h = FindWindow("Winamp v1.x", null);
        if (!nativeWinamp && IsTarget("Winamp") && h != 0 && Query(h, 104) == 1)
        {
            track = Query(h, 125).ToString();
            Command(h, 40046);
            winamp = h;
        }
    }
    public async Task Resume()
    {
        triggered = false;
        start = -1;
        if (winamp != 0 && winamp == FindWindow("Winamp v1.x", null) && Query(winamp, 104) == 3 && Query(winamp, 125).ToString() == track)
            Command(winamp, 40046);
        winamp = 0;
        foreach (var (s, title) in held)
            try
            {
                if (s.GetPlaybackInfo()?.PlaybackStatus == Status.Paused && await Title(s) == title)
                    await Control(s, false);
            }
            catch (Exception e) when (e is COMException or InvalidOperationException or UnauthorizedAccessException or NotSupportedException) { }
        held.Clear();
    }
    public async Task Tick(bool test = false)
    {
        manager ??= await GlobalSystemMediaTransportControlsSessionManager.RequestAsync();
        long now = Environment.TickCount64;
        if (now >= nextScan) { Scan(test); nextScan = now + 1200; }
        Peak = 0;
        string source = "";
        Levels.Clear(); Other.Clear(); readings.Clear();
        foreach (var (m, name, device) in meters)
        {
            try
            {
                if ((int)m.State != 1 || m.SimpleAudioVolume.Mute || m.SimpleAudioVolume.Volume <= 0) continue;
                var level = 100 * m.AudioMeterInformation.MasterPeakValue;
                if (Probe.Running) readings[(name, device)] = Math.Max(level, readings.GetValueOrDefault((name, device)));
                var levels = config.OnRoute(name, device) ? Levels : Other;
                levels[name] = Math.Max(level, levels.GetValueOrDefault(name));
                if (levels != Levels || !config.Sources.Contains(name, StringComparer.OrdinalIgnoreCase)) continue;
                if (level > Peak) { Peak = level; source = name; }
            }
            catch (COMException) { Refresh(); }
        }
        if (test) { Message = "Audio preview"; return; }
        if (Probe.Running)
        {
            await Resume();
            Probe.Update(readings, config.Level);
            Message = "Loopback check";
            return;
        }
        if (!Enabled) { await Resume(); Message = "Monitoring off"; return; }
        if (Peak >= config.Level)
        {
            last = now;
            if (start < 0) start = now;
            if (!triggered && now - start >= config.Duration) { triggered = true; await Pause(); }
        }
        else
        {
            start = -1;
            if (triggered && now - last >= config.Delay) await Resume();
        }
        Message = triggered ? (held.Count > 0 || winamp != 0 ? "Media paused" : "Audio detected") :
            source != "" ? "Listening · " + source : !config.Sources.Any(Levels.ContainsKey) ? "Waiting for a selected app" : "Listening";
    }
    public void Reset() { nextScan = 0; routeKey = null; relay?.Dispose(); relay = null; }
    public void Dispose() { Reset(); foreach (var m in meters) m.meter.Dispose(); devices.Dispose(); }
}
