<img src="assets/icon.svg" width="56" alt="">

# AutoPause

AutoPause pauses selected media when another app produces sound, then resumes it after a quiet interval. For example, pause Firefox while someone speaks in Discord.

## Run on Windows

Download **AutoPause.exe** from [Releases](https://github.com/MalteBahr/AutoPause/releases). Quit any older instance from its tray menu first. The native x64 build targets Windows 10 version 2004 or later. No installer, .NET, WebView2 or separate Visual C++ redistributable is required.

1. Start playback so Windows exposes your audio and media sessions.
2. Select triggering apps under **Sources** and controllable apps under **Players**. Type to filter and use the mouse wheel to scroll.
3. Adjust the peak threshold, minimum detection duration and resume delay under **Timing**. Sampling is approximately every 40 ms.
4. Close the window to keep monitoring in the tray. Click the tray icon to reopen. Use **Quit AutoPause** to exit.

Existing settings carry over from the first alpha. Enable **Start with Windows** in Settings to register the new executable if its path changed. This writes the current user's AutoPause Run entry.

Windows media support varies. Browser sessions can cover multiple tabs. A triggering app above threshold is protected from pausing itself. AutoPause checks the media title before resuming when available. It cannot reliably distinguish a manual pause on the same title. Classic Winamp uses playlist position.

## Optional audio isolation

Start with direct monitoring. If a quiet source reacts to another app, open **Check loopback**. Keep the source connected but quiet and play varied sound in another app on the same device. The eight-second check suspends auto-pause and resumes held media. Correlated peaks suggest possible loopback, but unrelated simultaneous sounds can cause false positives.

If isolation is necessary, keep media on normal speakers and follow these steps.

1. In **Settings**, choose a spare playback device as the dedicated output. With one output, an optional [VB-CABLE](https://vb-audio.com/Cable/) setup guide is available. AutoPause does not install drivers.
2. Forward to your normal speakers or headphones. Select the affected apps under **Isolate apps** and enable them under **Sources**.
3. Select that same dedicated output in each affected app or the Windows mixer. For VB-CABLE use CABLE Input. Green meter readings are monitored. Amber indicates a stronger signal outside the selected route.

The relay forwards the entire dedicated mix, including unrelated audio. Attached receivers may hear it. Forwarding adds latency and continues when monitoring is off. Restore apps to their usual outputs before disabling the relay or quitting.

## Privacy

The app reads session peak levels, process names, local app icons, device identifiers and media metadata. Relay audio is buffered in memory. AutoPause saves preferences in `%LOCALAPPDATA%\AutoPause\settings.json`. It does not record audio files or send telemetry.

## Build and test

Install Visual Studio 2022 or newer with the x64 C++ desktop tools, a recent Windows SDK and C++/WinRT headers. From the repository root in PowerShell, run

```powershell
.\native\build.cmd
if ($LASTEXITCODE) { throw 'Build failed' }
$p = Start-Process .\dist\AutoPause.exe -ArgumentList '--smoke' -Wait -PassThru
if ($p.ExitCode) { throw 'Smoke test failed' }
```

The smoke test checks session discovery, simulated timing and isolation, loopback analysis, offscreen rendering and picker behavior without controlling playback or starting a relay. Hardware routing and live calls need separate testing.

## License

[MIT](LICENSE)
