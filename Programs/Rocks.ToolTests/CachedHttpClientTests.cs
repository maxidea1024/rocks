using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static class CachedHttpClientTests
{
    public static void Register(TestSuite suite, Options options, IReadOnlyDictionary<string, string?> environment, string executable)
    {
        string name = Path.GetFileNameWithoutExtension(executable);
        if (!OperatingSystem.IsWindows() || RuntimeInformation.ProcessArchitecture != Architecture.X64 ||
            (name != "EngineTests" && name != "EngineModularTests"))
        {
            return;
        }

        suite.Add("Native.HttpCache.NegotiatedRepresentations", () => RunAsync(options, environment, executable));
        suite.Add("Native.HttpCache.StarvedPolicyQueue", () => StarvedPolicyQueueAsync(options, environment, executable));
    }

    private static async Task StarvedPolicyQueueAsync(Options options, IReadOnlyDictionary<string, string?> environment, string executable)
    {
        using var stop = new CancellationTokenSource(TimeSpan.FromSeconds(25));
        using var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        int port = ((IPEndPoint)listener.LocalEndpoint).Port;
        int received = 0;
        var server = new LoopbackGetServer((path, _, _) =>
        {
            Verify.Equal("/starved", path, "starved queue resource");
            Interlocked.Increment(ref received);
            return Task.FromResult(new LoopbackReply("200 OK", "text/plain", "ready"u8.ToArray(), "Cache-Control: max-age=300\r\n"));
        });
        Task serving = server.ServeAsync(listener, stop.Token);
        try
        {
            var child = await ProcessRunner.RunAsync(new(executable,
                ["--process-probe", "http-cache-starved", $"http://127.0.0.1:{port}/starved"], options.Root,
                environment, Timeout: TimeSpan.FromSeconds(20)), stop.Token);
            Verify.Equal(0, child.ExitCode, $"cache policy queue saturation: {child.StdOut} {child.StdErr}");
        }
        finally
        {
            await stop.CancelAsync();
            await serving;
        }

        Verify.Equal(4, received, "primary GET and FIFO barrier for each scenario");
    }

    private static async Task RunAsync(Options options, IReadOnlyDictionary<string, string?> environment, string executable)
    {
        using TemporaryDirectory directory = new();
        using var stop = new CancellationTokenSource(TimeSpan.FromSeconds(35));
        using var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        int port = ((IPEndPoint)listener.LocalEndpoint).Port;
        var requests = new ConcurrentDictionary<string, int>(StringComparer.Ordinal);
        var server = new LoopbackGetServer((path, headers, _) => Task.FromResult(Respond(path, headers, requests)));
        Task serving = server.ServeAsync(listener, stop.Token);
        try
        {
            var child = await ProcessRunner.RunAsync(new(executable,
                ["--process-probe", "http-cache", $"http://127.0.0.1:{port}/representation", directory.Root],
                options.Root, environment, Timeout: TimeSpan.FromSeconds(30)), stop.Token);
            Verify.Equal(0, child.ExitCode, $"cached HTTP public client: {child.StdOut} {child.StdErr}");
        }
        finally
        {
            await stop.CancelAsync();
            await serving;
        }

        string[] keys = ["application/json|ko", "application/json|en", "application/octet-stream|ko",
                         "Authorization", "Cookie", "X-Profile"];
        foreach (string key in keys)
        {
            Verify.Equal(2, requests.GetValueOrDefault(key), $"network requests for {key}");
        }

        foreach (string path in Directory.EnumerateFiles(directory.Root, "*", SearchOption.AllDirectories))
        {
            byte[] stored = File.ReadAllBytes(path);
            Verify.That(stored.AsSpan().IndexOf("{\"private\":true}"u8) < 0, "bypassed body written to disk");
            Verify.That(stored.AsSpan().IndexOf("fixture-private"u8) < 0, "bypassed request header written to disk");
        }
    }

    private static LoopbackReply Respond(string path, IReadOnlyDictionary<string, string> headers,
        ConcurrentDictionary<string, int> requests)
    {
        Verify.Equal("/representation", path, "negotiated resource path");
        string? accept = headers.GetValueOrDefault("Accept");
        string? language = headers.GetValueOrDefault("Accept-Language");
        Verify.That(accept is "application/json" or "application/octet-stream", "expected Accept");
        Verify.That(language is "en" or "ko", "expected Accept-Language");
        foreach ((string name, string value) in new[] { ("Authorization", "Bearer fixture-private"), ("Cookie", "fixture=private"), ("X-Profile", "fixture-private") })
        {
            if (headers.TryGetValue(name, out string? supplied))
            {
                Verify.Equal(value, supplied, "private request header");
                Verify.That(!headers.ContainsKey("If-None-Match"), "bypassed request reused an anonymous validator");
                requests.AddOrUpdate(name, 1, (_, count) => count + 1);
                return new("200 OK", "application/json", "{\"private\":true}"u8.ToArray(), "Cache-Control: public, max-age=300\r\n");
            }
        }

        string key = accept + "|" + language;
        int ordinal = requests.AddOrUpdate(key, 1, (_, count) => count + 1);
        string tag = $"\"{(accept == "application/json" ? "json" : "binary")}-{language}\"";
        string fields = $"ETag: {tag}\r\nVary: Accept, Accept-Language\r\n";
        if (ordinal == 1)
        {
            Verify.That(!headers.ContainsKey("If-None-Match"), "cold request has another representation's validator");
            byte[] body = accept == "application/json"
                ? Encoding.UTF8.GetBytes($"{{\"lang\":\"{language}\"}}") : [0, 0xff, 0x13, 0x37];
            return new("200 OK", accept!, body, fields + "Cache-Control: max-age=0\r\n");
        }

        Verify.Equal(2, ordinal, "a fresh representation went back to the network");
        Verify.Equal(tag, headers.GetValueOrDefault("If-None-Match"), "variant ETag");
        return new("304 Not Modified", accept!, [], fields + "Cache-Control: max-age=300\r\n");
    }
}
