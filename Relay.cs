using NAudio.CoreAudioApi;
using NAudio.Wave;

// Forward a dedicated render mix without changing the system audio configuration.
sealed class Relay : IDisposable
{
    readonly WasapiLoopbackCapture capture;
    readonly WasapiOut output;
    volatile Exception? failure;
    public int BytesReceived;
    public void Check() { if (failure != null) throw new IOException("Audio relay stopped", failure); }

    public Relay(MMDevice source, MMDevice destination)
    {
        if (source.ID == destination.ID) throw new InvalidOperationException("Choose a different speaker output.");
        capture = new WasapiLoopbackCapture(source);
        try
        {
            var buffer = new BufferedWaveProvider(capture.WaveFormat)
            {
                BufferDuration = TimeSpan.FromMilliseconds(150),
                DiscardOnBufferOverflow = true
            };
            capture.DataAvailable += (_, e) =>
            {
                buffer.AddSamples(e.Buffer, 0, e.BytesRecorded);
                Interlocked.Add(ref BytesReceived, e.BytesRecorded);
            };
            capture.RecordingStopped += (_, e) => failure = e.Exception ?? new IOException("Capture ended");
            output = new WasapiOut(destination, AudioClientShareMode.Shared, true, 40);
            output.PlaybackStopped += (_, e) => failure = e.Exception ?? new IOException("Playback ended");
            output.Init(buffer);
            output.Play();
            capture.StartRecording();
        }
        catch { output?.Dispose(); capture.Dispose(); throw; }
    }

    public void Dispose()
    {
        capture.Dispose();
        output.Dispose();
    }
}
