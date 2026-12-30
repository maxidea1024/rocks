using System.Net;
using System.Net.Sockets;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static partial class RemoteImageTests
{
    private const string PixelImagePath = "/gray.jpg";

    // UiDemo --web-image-test: 내려받은 회색 JPEG을 실제 렌더러로 그린 픽셀이 회색(sRGB 왕복 범위
    // 안)인지 UiDemo가 확인한다(Docs/Design/UiToolkit 16.8절). 시한은 이 바깥 실행에만 둔다.
    private static async Task RunPixelsAsync(IReadOnlyDictionary<string, string?> environment, string executable)
    {
        using TemporaryDirectory directory = new();
        using var stop = new CancellationTokenSource(TimeSpan.FromMinutes(2));
        using var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        string origin = $"http://127.0.0.1:{((IPEndPoint)listener.LocalEndpoint).Port}";
        int requests = 0;
        Task serving = new LoopbackGetServer((path, headers, cancel) =>
        {
            if (path != PixelImagePath)
            {
                return Task.FromResult(new LoopbackReply("404 Not Found", "text/plain", [], "Cache-Control: no-store\r\n"));
            }

            Interlocked.Increment(ref requests);
            return Task.FromResult(new LoopbackReply("200 OK", "image/jpeg", GrayJpeg, "Cache-Control: no-store\r\n"));
        }).ServeAsync(listener, stop.Token);
        try
        {
            var child = await ProcessRunner.RunAsync(new(executable, ["--web-image-test=" + origin + PixelImagePath],
                directory.Root, environment, Timeout: TimeSpan.FromMinutes(1)), stop.Token);
            Verify.Equal(0, child.ExitCode, $"UiDemo web image pixels: {child.StdOut} {child.StdErr}");
            Verify.Equal(1, Volatile.Read(ref requests), "HTTP requests for the pixel image");
        }
        finally
        {
            await stop.CancelAsync();
            await serving;
        }
    }
}
