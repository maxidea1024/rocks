using System.Globalization;
using System.Net;
using System.Net.Sockets;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static partial class RemoteImageTests
{
    private const int GallerySampleCount = 384;

    private static async Task RunGalleryAsync(IReadOnlyDictionary<string, string?> environment, string executable)
    {
        using TemporaryDirectory directory = new();
        using var stop = new CancellationTokenSource(TimeSpan.FromMinutes(3));
        using var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        string origin = $"http://127.0.0.1:{((IPEndPoint)listener.LocalEndpoint).Port}";
        var fixture = new GalleryFixture();
        Task serving = new LoopbackGetServer(fixture.RespondAsync).ServeAsync(listener, stop.Token);
        try
        {
            var child = await ProcessRunner.RunAsync(new(executable, ["--web-images-gallery-test=" + origin],
                directory.Root, environment, Timeout: TimeSpan.FromMinutes(2)), stop.Token);
            Verify.Equal(0, child.ExitCode, $"UiDemo gallery: {child.StdOut} {child.StdErr}");
            fixture.VerifyCompleted();
        }
        finally
        {
            await stop.CancelAsync();
            await serving;
        }
    }

    private sealed class GalleryFixture
    {
        private static readonly string[] Checkpoints = ["/startup", "/cold", "/stopped", "/warm", "/cleared", "/complete"];
        private readonly int[] requests = new int[GallerySampleCount];
        private readonly Lock sync = new();
        private readonly TaskCompletionSource firstWave = new(TaskCreationOptions.RunContinuationsAsynchronously);
        private int checkpoint;
        private int active;
        private int peak;

        public void VerifyCompleted()
        {
            lock (sync)
            {
                Verify.Equal(Checkpoints.Length, checkpoint, "completed gallery phases");
                Verify.Equal(4, peak, "peak concurrent gallery requests");
            }
        }

        public async Task<LoopbackReply> RespondAsync(string path, IReadOnlyDictionary<string, string> headers,
            CancellationToken stop)
        {
            if (!path.StartsWith("/sample/", StringComparison.Ordinal))
            {
                lock (sync)
                {
                    Verify.That(checkpoint < Checkpoints.Length, "unexpected checkpoint " + path);
                    Verify.Equal(Checkpoints[checkpoint], path, "gallery phase");
                    int successes = path switch { "/startup" => 0, "/complete" => 2, _ => 1 };
                    int failures = path switch { "/startup" => 0, "/cold" or "/stopped" => 1, "/complete" => 3, _ => 2 };
                    for (int i = 0; i < requests.Length; ++i)
                    {
                        Verify.Equal(i == requests.Length - 1 ? failures : successes, requests[i], $"GET {i} at {path}");
                    }

                    ++checkpoint;
                }

                return new("200 OK", "image/png", RgbaPng, Fresh);
            }

            int index = int.Parse(path.AsSpan("/sample/".Length), NumberStyles.None, CultureInfo.InvariantCulture);
            lock (sync)
            {
                Verify.That(checkpoint > 0 && (uint)index < (uint)requests.Length, "unexpected gallery GET " + path);
                Verify.That(!headers.ContainsKey("If-None-Match") && !headers.ContainsKey("If-Modified-Since"),
                    "cleared or fresh representation unexpectedly revalidated");
                ++requests[index];
                peak = Math.Max(peak, ++active);
                Verify.That(active <= 4, "more than four simultaneous gallery requests");
                if (active == 4)
                {
                    firstWave.TrySetResult();
                }
            }

            try
            {
                // 네 요청이 동시에 도착할 때까지 첫 응답들을 묶는다(동시 전송 상한 확인 — 명시 gate).
                await firstWave.Task.WaitAsync(stop);
                return index == requests.Length - 1
                    ? new("404 Not Found", "image/png", [], "Cache-Control: no-store\r\n")
                    : new("200 OK", "image/png", RgbaPng, Fresh + $"ETag: \"gallery-{index}\"\r\nLast-Modified: {Modified}\r\n");
            }
            finally
            {
                lock (sync)
                {
                    --active;
                }
            }
        }
    }
}
