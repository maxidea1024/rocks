using System.Globalization;
using System.Net;
using System.Net.Sockets;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static partial class RemoteImageTests
{
    private static async Task RunPriorityGalleryAsync(IReadOnlyDictionary<string, string?> environment, string executable)
    {
        using TemporaryDirectory directory = new();
        using var stop = new CancellationTokenSource(TimeSpan.FromMinutes(2));
        using var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        string origin = $"http://127.0.0.1:{((IPEndPoint)listener.LocalEndpoint).Port}";
        var fixture = new PriorityGalleryFixture();
        Task serving = new LoopbackGetServer(fixture.RespondAsync).ServeAsync(listener, stop.Token);
        try
        {
            var child = await ProcessRunner.RunAsync(new(executable,
                ["--web-images-gallery-test=" + origin, "--web-images-priority-test"], directory.Root,
                environment, Timeout: TimeSpan.FromMinutes(1)), stop.Token);
            Verify.Equal(0, child.ExitCode, $"UiDemo viewport priority: {child.StdOut} {child.StdErr}");
            fixture.VerifyCompleted();
        }
        finally
        {
            await stop.CancelAsync();
            await serving;
        }
    }

    private sealed class PriorityGalleryFixture
    {
        private readonly Lock sync = new();
        private readonly HashSet<int> initial = [];
        private readonly HashSet<int> visible = [];
        private readonly TaskCompletionSource firstWave = new(TaskCreationOptions.RunContinuationsAsynchronously);
        private bool complete;

        public void VerifyCompleted()
        {
            lock (sync)
            {
                Verify.That(complete && initial.Count == 4 && visible.Count >= 4 &&
                    visible.Contains(GallerySampleCount - 1), "viewport priority phases were not completed");
            }
        }

        public async Task<LoopbackReply> RespondAsync(string path, IReadOnlyDictionary<string, string> headers,
            CancellationToken stop)
        {
            if (path == "/priority-complete")
            {
                lock (sync)
                {
                    Verify.That(initial.Count == 4 && visible.Count >= 4, "visible images did not bypass blocked transfers");
                    complete = true;
                }

                return new("200 OK", "image/png", RgbaPng, Fresh);
            }

            Verify.That(path.StartsWith("/sample/", StringComparison.Ordinal), "unexpected priority request " + path);
            int index = int.Parse(path.AsSpan("/sample/".Length), NumberStyles.None, CultureInfo.InvariantCulture);
            lock (sync)
            {
                if (index is >= 64 and < 68)
                {
                    initial.Add(index);
                    if (initial.Count == 4)
                    {
                        firstWave.TrySetResult();
                    }
                }

                if (index >= GallerySampleCount - 8)
                {
                    Verify.That(initial.Count == 4, "last viewport was requested before the initial viewport");
                    visible.Add(index);
                }
            }

            if (index == 64)
            {
                await firstWave.Task.WaitAsync(TimeSpan.FromSeconds(10), stop);
            }
            else if (index < GallerySampleCount - 8)
            {
                // 먼저 들어온 느린 응답은 끝내지 않는다. 새 화면의 요청이 도착하는지로 선점을 확인한다.
                await Task.Delay(Timeout.InfiniteTimeSpan, stop);
            }

            return new("200 OK", "image/png", RgbaPng, Fresh);
        }
    }
}
