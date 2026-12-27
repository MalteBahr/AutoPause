<img src="assets/icon.svg" width="56" alt="">

# AutoPause

AutoPause pauses selected media players when another Windows app produces sound, then resumes them after a quiet interval. For example, it can pause a Firefox video while someone speaks in Discord.

## Getting started

Use Windows 10 version 2004 or later on x64 with the [Microsoft Edge WebView2 Runtime](https://developer.microsoft.com/microsoft-edge/webview2/). If you have the published build, launch `AutoPause.exe`. To run from source, install the .NET 10 SDK and run `dotnet run`. The app adds no drivers or virtual audio devices.

## Normal setup

Start media, then select audio-producing apps in Sources and controllable apps in Players. Saved choices return when sessions reappear. Browsers can group multiple tabs. A selected source above threshold is protected from pausing itself. Windows media controls vary by app. Classic Winamp also supports window commands.

Timing controls the peak percentage, continuous detection duration and quiet delay. Sampling is about 40 ms, with additional player and device latency. AutoPause checks the media title before resuming when available. It cannot reliably distinguish a manual pause on the same title.

Closing hides the window. Double-click the tray icon to reopen. Start with Windows registers the current executable in the current user Run key. Toggle again after moving the executable. Settings are in %LOCALAPPDATA%\AutoPause\settings.json.

## Check before adding a device

Use direct monitoring first. Most apps do not need isolation. If a quiet source triggers pauses during playback elsewhere, select Check loopback. Keep the source session connected but quiet and play varied audio in the reference app on the same endpoint. The eight-second check suspends auto-pause, resumes auto-paused media and compares numeric peaks. Normal monitoring resumes automatically. It does not change settings.

A strong correlation with repeated above-threshold peaks suggests a possible mirror. Independent simultaneous sounds can cause false positives. A silent or disconnected reference, short playback, delay or already separated devices may be inconclusive. Repeat with the source quiet. No triggering overlap only applies to the tested interval and level.

When only one output is detected the optional guide opens in Settings. If isolation is needed, follow the official instructions at https://vb-audio.com/Cable/ and reboot. Keep Windows default playback on normal speakers. Use CABLE Input for playback in isolated apps and as the dedicated output here. AutoPause uses Windows render loopback and does not require the CABLE Output recording endpoint. Detection uses device names, so renamed devices may need manual selection. No driver is bundled, downloaded or installed by AutoPause.

## Isolating apps that mirror speaker audio

Fresh installations monitor all outputs. Previous dedicated Discord settings are retained. The app can forward one shared dedicated output to another existing output. No audio files are saved.

1. In Settings choose a spare playback device under Dedicated output. Use a device separate from your normal speakers. If you have only one device, leave the relay off.
2. Select your headphones or speakers under Forward to. Default follows the Windows multimedia default. Using the same endpoint for both is blocked.
3. Under Isolate sources enable any apps that should be measured only on the dedicated device. Enable their Sources switches separately.
4. In each isolated app or the Windows volume mixer, manually select the dedicated device as its output. Leave media players on your regular speakers.
5. Check the relay banner and source labels. Green shows monitored audio. Amber shows a stronger signal outside the selected route. Hover for levels. A listed session may be idle.

Windows loopback forwards the entire device mix, including unrelated apps. An attached physical receiver may hear it too. Forwarding adds latency and continues when monitoring is switched off. To undo, set the apps back to normal speakers first, then choose Off in Settings. Quitting stops the relay. Device lists refresh automatically. A missing route never silently switches an isolated app to all outputs.

## Privacy

Audio monitoring reads Windows session peak levels. The optional relay buffers the entire selected output in memory. AutoPause does not save audio or send telemetry. It reads app names, local executable icons, device identifiers and media titles for local use. WebView2 stores its profile and AutoPause saves preferences under `%LOCALAPPDATA%\AutoPause`. The optional driver download link opens the vendor website in your browser.

Review screenshots, diagnostic output and settings before sharing them. They may identify devices, installed applications or local accounts.

## Build and verification

With the .NET 10 SDK on Windows, run these PowerShell commands from the repository root.

```powershell
dotnet restore --locked-mode
dotnet publish -c Release --no-restore -o dist
$process = Start-Process .\dist\AutoPause.exe -ArgumentList '--smoke' -Wait -PassThru
if ($process.ExitCode -ne 0) { throw 'AutoPause smoke test failed' }
```

The smoke test checks the embedded interface, audio discovery, app selection and simulated routing cases without sending media controls or starting the relay. It uses default settings and does not export a screenshot or device catalog. The published executable includes .NET. See [Third-party notices](THIRD_PARTY_NOTICES.md) before distributing builds.

Testing has been limited to one Windows 10 x64 computer. Live calls, physical hot-plugging, Bluetooth profile changes, exclusive-mode audio, Windows 11 and third-party virtual audio drivers still need broader testing.

## License

AutoPause is available under the [MIT License](LICENSE). Dependencies retain their own [licenses and notices](THIRD_PARTY_NOTICES.md).
