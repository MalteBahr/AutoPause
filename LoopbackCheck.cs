// A guided comparison of simultaneous session peaks on the same render endpoint.
// Only numeric levels are sampled. No audio samples are retained.
sealed class LoopbackCheck
{
    readonly Dictionary<string, List<(double x, double y)>> samples = new();
    long started;
    string source = "", reference = "";
    public bool Running { get; private set; }
    public string Result { get; private set; } = "";
    public void Start(string app, string player)
    {
        if (string.IsNullOrWhiteSpace(app) || string.IsNullOrWhiteSpace(player) || app == player) return;
        samples.Clear(); source = app; reference = player; started = Environment.TickCount64;
        Running = true; Result = "Starting check...";
    }
    public void Cancel() { Running = false; Result = "Check cancelled."; }
    public void Update(Dictionary<(string name, string device), double> levels, double threshold)
    {
        foreach (var pair in levels)
        {
            if (pair.Key.name != reference || !levels.TryGetValue((source, pair.Key.device), out var value)) continue;
            if (!samples.TryGetValue(pair.Key.device, out var list)) samples[pair.Key.device] = list = [];
            list.Add((pair.Value, value));
        }
        var remaining = 8000 - (Environment.TickCount64 - started);
        Result = $"Checking {source} against {reference} - {Math.Max(0, (remaining + 999) / 1000)} s left. Auto-pause is temporarily suspended.";
        if (remaining > 0) return;
        Running = false;
        var verdict = samples.Values.Select(l => Evaluate(l, threshold)).DefaultIfEmpty(0).Max();
        Result = source + " / " + reference + " - " + (verdict switch
        {
            3 => "Possible loopback. Repeat with the source quiet. If it repeats, try isolation for this app.",
            2 => "Inconclusive. Use varied playback, keep the source quiet and repeat.",
            1 => "No triggering overlap detected. Direct monitoring is likely sufficient for this app.",
            _ => "Insufficient shared playback. Keep both audio sessions active on the same output and play media in the reference app."
        });
    }
    internal static int Evaluate(List<(double x, double y)> data, double threshold)
    {
        if (data.Count < 100 || data.Count(p => p.x >= 1) < 40) return 0;
        if (data.Count(p => p.x >= 1 && p.y >= threshold) < 3) return 1;
        double a = data.Average(p => p.x), b = data.Average(p => p.y);
        double xx = 0, yy = 0, xy = 0;
        foreach (var (x, y) in data) { xx += (x - a) * (x - a); yy += (y - b) * (y - b); xy += (x - a) * (y - b); }
        if (xx < .25 * data.Count || yy < .01 * data.Count) return 2;
        return xy / Math.Sqrt(xx * yy) >= .8 && data.Count(p => p.x >= 1 && p.y >= threshold) >= 15 ? 3 : 2;
    }
}
