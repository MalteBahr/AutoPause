static class CompatibilityTests
{
    static void Check(bool ok, string name)
    {
        if (!ok) throw new Exception("Compatibility check failed: " + name);
    }
    public static void Run()
    {
        var peaks = Enumerable.Range(0, 180).Select(i => (double)(i % 19)).ToList();
        Check(LoopbackCheck.Evaluate(peaks.Select(x => (x, x * .35)).ToList(), 1) == 3, "mirrored peaks");
        Check(LoopbackCheck.Evaluate(peaks.Select(x => (x, 0d)).ToList(), 1) == 1, "quiet source");
        Check(LoopbackCheck.Evaluate(peaks.Select(x => (0d, x)).ToList(), 1) == 0, "silent reference");
        Check(LoopbackCheck.Evaluate(peaks.Select(x => (x, 18 - x)).ToList(), 1) == 2, "independent peaks");
        Check(LoopbackCheck.Evaluate([], 1) == 0, "different devices");
        var devices = new Dictionary<string, string> { { "a", "Haut-parleurs" }, { "b", "USB headphones" }, { "c", "Realtek Digital Output" } };
        var c = Settings.Load("{}");
        Check(c.Route == "" && c.OnRoute("Discord", "a"), "fresh installation");
        c = Settings.Load("""{"Route":"c"}""");
        Check(c.Isolated.SequenceEqual(["Discord"]), "legacy configuration");
        Check(c.OnRoute("Discord", "c") && !c.OnRoute("Discord", "b") && c.OnRoute("Edge", "b"), "legacy isolation");
        c.Isolated = ["Teams", "Slack"];
        foreach (var app in new[] { "Teams", "Slack", "Discord", "Edge" })
            foreach (var id in devices.Keys)
                Check(c.OnRoute(app, id) == (id == "c" || app == "Edge" || app == "Discord"), app + " on " + id);
        Check(c.RouteProblem(devices, "c") != null, "feedback");
        Check(c.RouteProblem(devices, "b") == null, "default headphones");
        Check(c.RouteProblem(devices, "") != null, "missing default");
        devices.Remove("c");
        Check(c.RouteProblem(devices, "a") != null && c.OnRoute("Edge", "a"), "device unplug");
        devices["c"] = "USB audio";
        Check(c.RouteProblem(devices, "a") == null, "device return");
        c.Route = "";
        Check(c.RouteProblem(new(), "") == null && c.OnRoute("Teams", "b"), "no outputs");
        c = Settings.Load("""{"Route":"a","Isolated":[],"Level":-5,"Delay":9000,"Duration":-1}""");
        Check(c.Isolated.Count == 0 && c.Level == .1 && c.Delay == 5000 && c.Duration == 0, "bounds and empty choice");
    }
}
