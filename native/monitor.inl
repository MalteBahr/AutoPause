struct Stats
{
    double x = 0, y = 0, xx = 0, yy = 0, xy = 0;
    int n = 0, active = 0, both = 0;
    void add(double a, double b)
    {
        n++;
        x += a;
        y += b;
        xx += a * a;
        yy += b * b;
        xy += a * b;
        if (a >= 1)
            active++;
    }
    int result()
    {
        if (n < 100 || active < 40)
            return 0;
        if (both < 3)
            return 1;
        double a = xx - x * x / n, b = yy - y * y / n;
        if (a < .25 * n || b < .01 * n)
            return 2;
        return both >= 15 && (xy - x * y / n) / sqrt(a * b) >= .8 ? 3 : 2;
    }
};
map<S, Stats> stats;
Tick start = 0;
S report;
void tick()
{
    {
        lock_guard l(guard);
        c = cfg;
    }
    auto now = GetTickCount64();
    if (refresh.exchange(false) || now >= scanAt)
    {
        scan();
        scanAt = now + 1200;
    }
    v.levels.clear();
    v.other.clear();
    v.peak = 0;
    S source;
    map<S, map<S, double>> readings;
    for (auto &m : meters)
    {
        BOOL muted = FALSE;
        float volume = 0, peak = 0;
        if (FAILED(m.vol->GetMute(&muted)) || muted || FAILED(m.vol->GetMasterVolume(&volume)) ||
            volume <= 0 || FAILED(m.peak->GetPeakValue(&peak)))
            continue;
        double value = peak * 100.;
        if (!c.probe.empty())
            readings[m.id][m.name] = max(readings[m.id][m.name], value);
        bool accept = accepts(m.name, m.id);
        auto &levels = accept ? v.levels : v.other;
        levels[m.name] = max(levels[m.name], value);
        if (accept && c.sources.contains(m.name) && value > v.peak)
        {
            v.peak = value;
            source = m.name;
        }
    }
    if (!c.probe.empty())
    {
        resume();
        if (!start)
        {
            start = now;
            stats.clear();
        }
        for (auto &[id, a] : readings)
            if (a.contains(c.ref) && a.contains(c.probe))
            {
                auto &s = stats[id];
                s.add(a[c.ref], a[c.probe]);
                if (a[c.ref] >= 1 && a[c.probe] >= c.threshold)
                    s.both++;
            }
        report = L"Checking " + c.probe + L" against " + c.ref + L" · " +
                 to_wstring(8 - min<Tick>(8, (now - start) / 1000)) + L" s";
        if (now - start >= 8000)
        {
            int result = 0;
            for (auto &[id, s] : stats)
                result = max(result, s.result());
            report = c.probe + L": " +
                     vector<S>{L"Insufficient shared playback", L"Direct monitoring likely sufficient",
                               L"Inconclusive. Repeat with varied sound",
                               L"Possible loopback. Consider isolation"}[result];
            lock_guard l(guard);
            cfg.probe.clear();
            start = 0;
        }
        v.message = L"Loopback check";
    }
    else
    {
        if (start)
        {
            start = 0;
            report = L"Cancelled";
        }
        if (!c.enabled || smoke)
        {
            resume();
            v.message = smoke ? L"Audio preview" : L"Monitoring off";
        }
        else
        {
            int event = transition(now);
            if (event == 1)
                pause();
            if (event == 2)
                resume();
            v.message = triggered        ? (!held.empty() || wa ? L"Media paused" : L"Audio detected")
                        : source.empty() ? L"Listening"
                                         : L"Listening · " + source;
        }
    }
    v.report = report;
    {
        lock_guard l(guard);
        view = v;
    }
    tested++;
}

// Return an action only at a state transition so we never toggle repeatedly.
int transition(Tick now)
{
    if (v.peak >= c.threshold)
    {
        last = now;
        if (!loud)
            loud = now;
        if (!triggered && now - loud >= c.duration)
        {
            triggered = true;
            return 1;
        }
    }
    else
    {
        loud = 0;
        if (triggered && now - last >= c.delay)
        {
            triggered = false;
            return 2;
        }
    }
    return 0;
}
bool accepts(const S &name, const S &id) const
{
    return c.route.empty() || c.route == id || !c.isolated.contains(name);
}
bool selfTest()
{
    c = Config{};
    c.route = L"digital";
    c.isolated.insert(L"Discord");
    if (accepts(L"Discord", L"speakers") || !accepts(L"Discord", L"digital") ||
        !accepts(L"Edge", L"speakers"))
        return false;
    c.sources.insert(L"Edge");
    c.players.insert(L"Edge");
    v.levels[L"Edge"] = 30;
    if (target(L"Edge") || !target(L"Firefox"))
        return false;
    v.peak = 20;
    if (transition(1000) || transition(1099) || transition(1100) != 1 || transition(1200))
        return false;
    v.peak = 0;
    if (transition(1699) || transition(1700) != 2 || transition(1800))
        return false;
    Stats mirrored, quiet;
    for (int i = 0; i < 180; i++)
    {
        double x = i % 19;
        mirrored.add(x, x * .4);
        if (x * .4 >= 1.5)
            mirrored.both++;
        quiet.add(x, 0);
    }
    return mirrored.result() == 3 && quiet.result() == 1;
}
