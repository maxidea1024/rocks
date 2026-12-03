using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static partial class RemoteImageTests
{
    // 한 픽셀짜리 독립 기준 이미지. PNG는 RGBA8(200,101,33,129) 및 GA16(0x4444,0x8888),
    // baseline JPEG는 중립 회색(128) DC 블록과 EOB만 가진 단일 성분 이미지다.
    private static readonly byte[] RgbaPng = Convert.FromBase64String(
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4nGM4karYCAAFFwHQWqTYXwAAAABJRU5ErkJggg==");

    private static readonly byte[] GrayAlphaPng = Convert.FromBase64String(
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABEAQAAADljNBBAAAADUlEQVR4nGNwcenoAAADeQGZZv+8EwAAAABJRU5ErkJggg==");

    private static readonly byte[] GrayJpeg = Convert.FromBase64String(
        "/9j/2wBDAAEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQH/wAALCAABAAEBAREA/8QAJgABAAAAAAAAAAAAAAAAAAAAABABAAAAAAAAAAAAAAAAAAAAAP/aAAgBAQAAPwA//9k=");

    // 256×256 완전 투명 RGBA8 PNG. 전송 본문 334바이트와 디코딩 출력 256KiB를 구분한다.
    private static readonly byte[] TransparentPng = Convert.FromBase64String(
        "iVBORw0KGgoAAAANSUhEUgAAAQAAAAEACAYAAABccqhmAAABFUlEQVR42u3BMQEAAADCoPVP7WsIoAAAAAAAAAAAAAAAAAAA" +
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA" +
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA" +
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA" +
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAeAMBPAAB2ClDBAAAAABJRU5ErkJggg==");

    public static void Register(TestSuite suite, Options options, IReadOnlyDictionary<string, string?> environment, string executable)
    {
        string name = Path.GetFileNameWithoutExtension(executable);
        if (!OperatingSystem.IsWindows() || RuntimeInformation.ProcessArchitecture != Architecture.X64 ||
            (name != "EngineTests" && name != "EngineModularTests"))
        {
            return;
        }

        foreach (string scenario in new[] { "shared-cache", "no-store", "out-of-order", "http-error", "corrupt",
                                            "shutdown", "bounded-entries", "encoded-limit", "pixel-limit",
                                            "ui-share", "ui-replace", "ui-failure", "ui-upload-budget", "decode-budget" })
        {
            suite.Add("Native.RemoteImage." + scenario, () => RunAsync(scenario, options, environment, executable));
        }

        RegisterDiskTests(suite, options, environment, executable);
    }

    private static async Task RunAsync(string scenario, Options options, IReadOnlyDictionary<string, string?> environment,
        string executable)
    {
        using var stop = new CancellationTokenSource(TimeSpan.FromSeconds(35));
        using var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        int port = ((IPEndPoint)listener.LocalEndpoint).Port;
        string origin = $"http://127.0.0.1:{port}";
        var server = new ImageServer(scenario);
        Task serving = server.ServeAsync(listener, stop.Token);
        try
        {
            string probe = scenario.StartsWith("ui-", StringComparison.Ordinal) ? "ui-remote-image" : "remote-image";
            var child = await ProcessRunner.RunAsync(new(executable,
                ["--process-probe", probe, scenario, origin + "/first", origin + "/second", origin + "/release"],
                options.Root, environment, Timeout: TimeSpan.FromSeconds(30)), stop.Token);
            Verify.Equal(0, child.ExitCode, $"remote image {scenario}: {child.StdOut} {child.StdErr}");
        }
        finally
        {
            await stop.CancelAsync();
            await serving;
        }

        int first = scenario is "http-error" or "corrupt" or "no-store" or "bounded-entries" or "decode-budget" ? 2 : 1;
        int second = scenario is "out-of-order" or "shutdown" or "bounded-entries" or "ui-replace" or "ui-failure"
            or "ui-upload-budget" or "decode-budget" ? 1 : 0;
        int release = scenario is "out-of-order" or "ui-replace" ? 1 : 0;
        Verify.Equal(first, server.Count("/first"), "HTTP requests for first image");
        Verify.Equal(second, server.Count("/second"), "HTTP requests for second image");
        Verify.Equal(release, server.Count("/release"), "HTTP requests releasing delayed image");
    }

    private sealed class ImageServer(string scenario, string? cacheDirectory = null)
    {
        private readonly ConcurrentDictionary<string, int> counts = new(StringComparer.Ordinal);
        private readonly TaskCompletionSource firstArrived = new(TaskCreationOptions.RunContinuationsAsynchronously);
        private readonly TaskCompletionSource releaseFirst = new(TaskCreationOptions.RunContinuationsAsynchronously);

        public int Count(string path) => counts.GetValueOrDefault(path);

        public Task ServeAsync(TcpListener listener, CancellationToken stop) =>
            new LoopbackGetServer(RespondAsync).ServeAsync(listener, stop);

        private async Task<LoopbackReply> RespondAsync(string path, IReadOnlyDictionary<string, string> requestHeaders,
            CancellationToken stop)
        {
            Verify.That(path is "/first" or "/second" or "/release" or DiskPath, "unexpected image URL " + path);
            int ordinal = counts.AddOrUpdate(path, 1, (_, count) => count + 1);
            if (path == "/first")
            {
                firstArrived.TrySetResult();
                if (scenario is "out-of-order" or "shutdown" or "ui-replace")
                {
                    await releaseFirst.Task.WaitAsync(stop);
                }
            }
            else if (path == "/second")
            {
                await firstArrived.Task.WaitAsync(stop);
            }
            else
            {
                releaseFirst.TrySetResult();
            }

            return path == DiskPath ? DiskReply(scenario, ordinal, requestHeaders, cacheDirectory!) : ReplyFor(path, ordinal);
        }

        private LoopbackReply ReplyFor(string path, int ordinal)
        {
            var (status, type, body) = Response(path, ordinal);
            string cache = scenario == "no-store" ? "no-store, max-age=300" : "public, max-age=300";
            return new(status, type, body, $"Cache-Control: {cache}\r\n");
        }

        private (string Status, string Type, byte[] Body) Response(string path, int ordinal)
        {
            if (scenario == "decode-budget")
            {
                return ("200 OK", "image/png", TransparentPng);
            }
            if (path == "/second" || (ordinal > 1 && scenario is "http-error" or "corrupt"))
            {
                return ("200 OK", "image/jpeg", GrayJpeg);
            }
            if (path == "/release" || (scenario == "no-store" && ordinal > 1))
            {
                return ("200 OK", "image/png", GrayAlphaPng);
            }
            if (scenario is "http-error" or "ui-failure")
            {
                // 디코딩 가능한 본문도 HTTP 오류를 성공 이미지로 바꿀 수 없다.
                return ("404 Not Found", "image/png", RgbaPng);
            }
            if (scenario == "corrupt")
            {
                return ("200 OK", "image/png", RgbaPng[..16]);
            }
            return ("200 OK", "image/png", RgbaPng);
        }
    }
}
