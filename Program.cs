using System.Windows;
using System.Windows.Threading;
using System.Text.Json;
using Microsoft.Win32;
using Microsoft.Web.WebView2.Wpf;
using Microsoft.Web.WebView2.Core;
using Forms = System.Windows.Forms;

sealed class Dashboard : Window
{
    static readonly string folder = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "AutoPause");
    static readonly string file = Path.Combine(folder, "settings.json");
    const string run = @"Software\Microsoft\Windows\CurrentVersion\Run";
    readonly WebView2 web = new();
    readonly Forms.NotifyIcon tray = new();
    readonly DispatcherTimer timer = new() { Interval = TimeSpan.FromMilliseconds(40) };
    readonly Settings cfg;
    readonly Engine engine;
    readonly bool test;
    bool busy, exiting, ready, started;
    int frames;
    string? lastCatalog;
    static string Read(string name)
    {
        using var reader = new StreamReader(typeof(Dashboard).Assembly.GetManifestResourceStream("AutoPause." + name)!);
        return reader.ReadToEnd();
    }
    public Dashboard(bool test)
    {
        this.test = test;
        Directory.CreateDirectory(folder);
        try { cfg = test ? new Settings() : Settings.Load(File.ReadAllText(file)); } catch { cfg = new(); }
        engine = new(cfg);
        Title = "AutoPause"; Width = 756; Height = Math.Min(826, SystemParameters.WorkArea.Height);
        MinHeight = 460; MinWidth = 560; WindowStartupLocation = WindowStartupLocation.CenterScreen; Content = web;
        tray.Icon = System.Drawing.Icon.ExtractAssociatedIcon(Environment.ProcessPath!);
        tray.Text = "AutoPause"; tray.ContextMenuStrip = new Forms.ContextMenuStrip();
        tray.ContextMenuStrip.Items.Add("Open AutoPause", null, (_, _) => Open());
        tray.ContextMenuStrip.Items.Add("Exit", null, (_, _) => ExitApp());
        tray.DoubleClick += (_, _) => Open(); tray.Visible = !test;
        Closing += (_, e) => { if (!exiting) { e.Cancel = true; Hide(); } };
        Loaded += async (_, _) =>
        {
            if (started) return; started = true;
            try
            {
                var env = await CoreWebView2Environment.CreateAsync(null, Path.Combine(folder, test ? "Preview" : "WebView"));
                await web.EnsureCoreWebView2Async(env);
                var core = web.CoreWebView2;
                core.Settings.AreDefaultContextMenusEnabled = false;
                core.Settings.AreDevToolsEnabled = false;
                core.Settings.AreBrowserAcceleratorKeysEnabled = false;
                core.NavigationStarting += (_, e) => { if (ready) e.Cancel = true; };

                core.NewWindowRequested += (_, e) => e.Handled = true;
                core.WebMessageReceived += (_, e) => Receive(e.WebMessageAsJson);
                core.NavigateToString(Read("Dashboard.html"));
            }
            catch (WebView2RuntimeNotFoundException) { Fail(new InvalidOperationException("Install Microsoft Edge WebView2 Runtime to open AutoPause.")); ExitApp(); }
            catch (Exception e) { Fail(e); ExitApp(); }
        };
        timer.Tick += async (_, _) => await Tick();
        timer.Start();
    }
    void Fail(Exception e)
    {
        if (test) { Environment.ExitCode = 1; System.Diagnostics.Debug.WriteLine(e); }
        else MessageBox.Show(e.Message, "AutoPause");
    }
    void Send(object message) => web.CoreWebView2.PostWebMessageAsJson(JsonSerializer.Serialize(message));
    void Receive(string json)
    {
        try
        {
            using var doc = JsonDocument.Parse(json); var data = doc.RootElement;
            switch (data.GetProperty("type").GetString())
            {
                case "ready":
                    using (var key = Registry.CurrentUser.OpenSubKey(run))
                        Send(new { cfg, engine.Outputs, auto = key?.GetValue("AutoPause") != null, engine.Enabled });
                    frames = 0; ready = true; lastCatalog = null; return;
                case "probe":
                    engine.Probe.Start(data.GetProperty("source").GetString()!, data.GetProperty("reference").GetString()!); return;
                case "cancel": engine.Probe.Cancel(); return;
                case "cable":
                case "mixer":
                    var target = data.GetProperty("type").GetString() == "cable" ? "https://vb-audio.com/Cable/" : "ms-settings:apps-volume";
                    if (!test) System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(target) { UseShellExecute = true });
                    return;
                case "exit": ExitApp(); return;
                case "monitor": engine.Enabled = data.GetProperty("on").GetBoolean(); return;
                case "startup":
                    using (var key = Registry.CurrentUser.CreateSubKey(run))
                    {
                        if (data.GetProperty("on").GetBoolean()) key.SetValue("AutoPause", $"\"{Environment.ProcessPath}\" --tray");
                        else key.DeleteValue("AutoPause", false);
                    }
                    return;
                case "save":
                    var next = data.GetProperty("cfg").Deserialize<Settings>()!;
                    cfg.Sources = next.Sources; cfg.Players = next.Players; cfg.Level = next.Level;
                    cfg.Delay = next.Delay; cfg.Duration = next.Duration; cfg.Route = next.Route; cfg.Destination = next.Destination; cfg.Isolated = next.Isolated;
                    File.WriteAllText(file + ".tmp", JsonSerializer.Serialize(cfg)); File.Move(file + ".tmp", file, true);
                    engine.Refresh(); return;
            }
        }
        catch (Exception e) { Fail(e); }
    }
    async Task Tick()
    {
        if (busy || exiting) return;
        busy = true;
        try
        {
            try { await engine.Tick(test); timer.Interval = TimeSpan.FromMilliseconds(40); }
            catch (Exception e)
            {
                engine.Message = e.Message; engine.RelayStatus = "Audio unavailable"; engine.Reset(); await engine.Resume(); timer.Interval = TimeSpan.FromSeconds(2);
                if (test) Fail(e);
            }
            if (!ready || !IsVisible) { if (test && ++frames > 250) throw new TimeoutException("Page not ready"); return; }
            var catalog = JsonSerializer.Serialize(new { engine.Sources, engine.Players, engine.Outputs, engine.DefaultId, engine.Locations, engine.RelayStatus });
            if (lastCatalog != catalog) { web.CoreWebView2.PostWebMessageAsJson(catalog); lastCatalog = catalog; Send(new { icons = engine.Icons }); }
            Send(new { engine.Message, engine.Levels, engine.Other, engine.Peak, engine.Probe.Running, engine.Probe.Result });
            if (test && ++frames == 18)
            {
                var ok = await web.CoreWebView2.ExecuteScriptAsync("(()=>{for(let b of buttons)b.click();buttons[0].click();return document.querySelectorAll('.meter').length===apps[0].length && document.querySelectorAll('input[type=range]').length===3 && document.querySelectorAll('select').length===4})()");
                if (ok != "true") throw new Exception("View test failed");
                var routes = await web.CoreWebView2.ExecuteScriptAsync("""
                  (()=>{
                    const original=cfg,live=devices;
                    try{
                      cfg={...cfg,Route:"",Isolated:[],Destination:""};
                      devices={Outputs:{},Locations:{},DefaultId:"",RelayStatus:"Off"};
                      routing();
                      if(!$("destination").disabled||!$("relayInfo").hidden)return false;
                      devices.Outputs={speakers:"Speakers"};devices.DefaultId="speakers";routing();
                      if(!$("guide").open || !$("advice").textContent.includes("one output"))return false;
                      devices.Outputs.cable="CABLE Input (VB-Audio Virtual Cable)";routing();
                      if($("useCable").hidden)return false;
                      delete devices.Outputs.cable;
                      cfg.Route="usb";cfg.Isolated=["ExampleApp"];
                      routing();
                      if($("route").value!=="usb"||!$("isolation").textContent.includes("ExampleApp"))return false;
                      devices.Outputs={usb:"USB",speakers:"Speakers"};devices.DefaultId="speakers";
                      devices.Locations={ExampleApp:["speakers","usb"]};
                      routing();
                      return $("isolation").textContent.includes("Only USB")&&$("relayInfo").textContent.includes("Speakers");
                    }finally{cfg=original;devices=live;routing()}
                  })()
                  """);
                if (routes != "true") throw new Exception("Routing view test failed");
                CompatibilityTests.Run();
                var options = new Settings { Sources = ["Discord", "Edge"], Players = ["Edge", "Firefox"] };
                using var check = new Engine(options);
                check.Levels["Edge"] = 25;
                if (check.IsTarget("Edge") || !check.IsTarget("Firefox")) throw new Exception("Self pause test failed");

            }
            if (test && frames == 18)
            {
                ExitApp();
            }
        }
        catch (Exception e) { Fail(e); ExitApp(); }
        finally { busy = false; }
    }
    void Open() { Show(); WindowState = WindowState.Normal; Activate(); }
    async void ExitApp()
    {
        if (exiting) return;
        exiting = true; timer.Stop();
        while (busy) await Task.Delay(20);
        try { await engine.Resume(); } finally { web.Dispose(); engine.Dispose(); tray.Dispose(); Application.Current.Shutdown(Environment.ExitCode); }
    }
    [STAThread]
    static void Main(string[] args)
    {
        bool test = args.Contains("--smoke");
        using var mutex = new Mutex(false, test ? "Local\\AutoPauseTest" : "Local\\DiscordFirefoxAutoPause", out bool first);
        if (!first) { if (!args.Contains("--tray")) MessageBox.Show("AutoPause is running. Open it from the tray, or stop the old console version with Ctrl+C.", "AutoPause"); return; }
        var app = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var window = new Dashboard(test);
        if (test) { window.Left = -30000; window.WindowStartupLocation = WindowStartupLocation.Manual; window.ShowInTaskbar = false; window.Show(); }
        else if (!args.Contains("--tray")) window.Show();
        Environment.ExitCode = app.Run();
    }
}
