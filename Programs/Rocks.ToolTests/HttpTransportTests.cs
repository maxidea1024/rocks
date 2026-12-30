using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static class HttpTransportTests
{
    // 시험 서버가 받는 요청의 상한과 읽기 버퍼다.
    private const int MaxRequestBytes = 16 * 1024;
    private const int ReadBufferBytes = 1024;

    // 시한은 이 바깥 실행에만 둔다(프로브는 완료 알림을 기다린다). 자식 프로세스 시한이 전체보다 짧아
    // 자식이 멈추면 그 출력을 보고한다.
    private static readonly TimeSpan TestTimeout = TimeSpan.FromSeconds(15);
    private static readonly TimeSpan ProbeTimeout = TimeSpan.FromSeconds(12);

    private static readonly byte[] ProbeResponse =
        Encoding.ASCII.GetBytes("HTTP/1.1 404 Not Found\r\nContent-Length: 4\r\nX-Reply: yes\r\nConnection: close\r\n\r\ntest");

    private static readonly byte[] BarrierResponse =
        Encoding.ASCII.GetBytes("HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");

    // HttpRequest가 libcurl 전송 백엔드를 빌드하는 호스트다(HttpRequest.Build.cs — Windows x64, macOS; Android는 기기에서만 돈다).
    // 원격 이미지·HTTP 캐시 시험도 같은 호스트에서 돈다.
    internal static bool HostHasCurlBackend() =>
        (OperatingSystem.IsWindows() && RuntimeInformation.ProcessArchitecture == Architecture.X64) || OperatingSystem.IsMacOS();

    public static void Register(TestSuite suite, Options options, IReadOnlyDictionary<string, string?> environment, string executable)
    {
        string name = Path.GetFileNameWithoutExtension(executable);
        if (!HttpTransportTests.HostHasCurlBackend() || (name != "EngineTests" && name != "EngineModularTests"))
        {
            return;
        }

        string[] probes = name == "EngineTests" ? ["http-curl", "http-client"] : ["http-client"];
        foreach (string probe in probes)
        {
            foreach (string scenario in new[] { "get", "post", "limited", "header-limited" })
            {
                suite.Add("Native.HttpTransport." + probe + "." + scenario,
                    () => RunExchangeAsync(probe, scenario, options, environment, executable));
            }
        }

        foreach (string mode in new[] { "shutdown", "cancel" })
        {
            suite.Add("Native.HttpTransport.http-client.running-and-pending-" + mode,
                () => RunHoldAsync(mode, options, environment, executable));
        }

        suite.Add("Native.HttpTransport.http-client.timeout", () => RunTimeoutAsync(options, environment, executable));
    }

    // 요청 하나를 받아 검사하고 고정 응답을 보낸다.
    private static async Task RunExchangeAsync(string probe, string scenario, Options options,
        IReadOnlyDictionary<string, string?> environment, string executable)
    {
        using var timeout = new CancellationTokenSource(TestTimeout);
        var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        Task<ProcessResult>? child = null;
        try
        {
            int port = ((IPEndPoint)listener.LocalEndpoint).Port;
            string url = $"http://127.0.0.1:{port}/probe";
            child = ProcessRunner.RunAsync(new(executable,
                ["--process-probe", probe, scenario, url], options.Root, environment,
                Timeout: ProbeTimeout), timeout.Token);

            using TcpClient socket = await AcceptAsync(listener, child, "HTTP probe", timeout.Token);
            await using NetworkStream stream = socket.GetStream();
            (byte[] request, int headerEnd, int bodyLength) = await ReadRequestAsync(stream, timeout.Token);
            string headers = Encoding.Latin1.GetString(request, 0, headerEnd);
            Verify.That(headers.StartsWith((scenario == "post" ? "POST" : "GET") + " /probe HTTP/1.1\r\n",
                StringComparison.Ordinal), "unexpected request line: " + headers);
            if (scenario == "post")
            {
                string[] probeHeaders = [.. headers.Split("\r\n").Where(line => line.StartsWith("X-Probe:", StringComparison.OrdinalIgnoreCase))];
                Verify.That(probeHeaders.Length == 1 && probeHeaders[0]["X-Probe:".Length..].Trim() == "one", "request header");
                Verify.That(request.AsSpan(headerEnd + 4).SequenceEqual(new byte[] { 0x41, 0, 0xff, 0x42 }), "binary request body");
            }
            else
            {
                Verify.That(bodyLength == 0 && request.Length == headerEnd + 4, "GET unexpectedly contained a body");
            }

            await stream.WriteAsync(ProbeResponse, timeout.Token);
            var result = await child;
            Verify.Equal(0, result.ExitCode, $"HTTP probe {scenario}: {result.StdOut} {result.StdErr}");
        }
        finally
        {
            await StopAsync(timeout, listener, [], child);
        }
    }

    // /hold(답하지 않음)와 /barrier(/hold를 받은 뒤에만 답함)로 진행 중·대기 요청의 취소를 본다.
    private static async Task RunHoldAsync(string mode, Options options, IReadOnlyDictionary<string, string?> environment,
        string executable)
    {
        using var timeout = new CancellationTokenSource(TestTimeout);
        var listener = new TcpListener(IPAddress.Loopback, 0);
        var sockets = new List<TcpClient>();
        Task<ProcessResult>? child = null;
        listener.Start();
        try
        {
            int port = ((IPEndPoint)listener.LocalEndpoint).Port;
            child = ProcessRunner.RunAsync(new(executable,
                ["--process-probe", "http-shutdown", $"http://127.0.0.1:{port}/hold", $"http://127.0.0.1:{port}/barrier", mode],
                options.Root, environment, Timeout: ProbeTimeout), timeout.Token);

            TcpClient? barrier = null;
            bool held = false;
            for (int index = 0; index < 2; ++index)
            {
                TcpClient socket = await AcceptAsync(listener, child, "Hold probe", timeout.Token);
                sockets.Add(socket);
                string headers = await ReadHeadersAsync(socket.GetStream(), timeout.Token);
                if (headers.StartsWith("GET /hold ", StringComparison.Ordinal))
                {
                    held = true;
                }
                else if (headers.StartsWith("GET /barrier ", StringComparison.Ordinal))
                {
                    barrier = socket;
                }
                else
                {
                    throw new InvalidOperationException("Unexpected request: " + headers);
                }
            }

            Verify.That(held && barrier is not null, "both running and barrier requests must arrive");
            await barrier!.GetStream().WriteAsync(BarrierResponse, timeout.Token);
            var result = await child;
            Verify.Equal(0, result.ExitCode, $"Hold probe {mode}: {result.StdOut} {result.StdErr}");
        }
        finally
        {
            await StopAsync(timeout, listener, sockets, child);
        }
    }

    // 요청을 받고 답하지 않는다 — 프로브의 전체 시한이 TimedOut으로 끝나야 한다.
    private static async Task RunTimeoutAsync(Options options, IReadOnlyDictionary<string, string?> environment, string executable)
    {
        using var timeout = new CancellationTokenSource(TestTimeout);
        var listener = new TcpListener(IPAddress.Loopback, 0);
        var sockets = new List<TcpClient>();
        Task<ProcessResult>? child = null;
        listener.Start();
        try
        {
            int port = ((IPEndPoint)listener.LocalEndpoint).Port;
            child = ProcessRunner.RunAsync(new(executable,
                ["--process-probe", "http-timeout", $"http://127.0.0.1:{port}/hold"],
                options.Root, environment, Timeout: ProbeTimeout), timeout.Token);

            TcpClient socket = await AcceptAsync(listener, child, "Timeout probe", timeout.Token);
            sockets.Add(socket);
            _ = await ReadHeadersAsync(socket.GetStream(), timeout.Token);
            var result = await child;
            Verify.Equal(0, result.ExitCode, $"Timeout probe: {result.StdOut} {result.StdErr}");
        }
        finally
        {
            await StopAsync(timeout, listener, sockets, child);
        }
    }

    private static async Task<TcpClient> AcceptAsync(TcpListener listener, Task<ProcessResult> child, string label,
        CancellationToken cancel)
    {
        Task<TcpClient> accept = listener.AcceptTcpClientAsync(cancel).AsTask();
        if (await Task.WhenAny(accept, child) == child)
        {
            var early = await child;
            throw new InvalidOperationException($"{label} exited before connecting ({early.ExitCode}): {early.StdOut} {early.StdErr}");
        }

        return await accept;
    }

    private static async Task<(byte[] Request, int HeaderEnd, int BodyLength)> ReadRequestAsync(NetworkStream stream,
        CancellationToken cancel)
    {
        using var received = new MemoryStream();
        byte[] buffer = new byte[ReadBufferBytes];
        int headerEnd = -1;
        int bodyLength = 0;
        while (headerEnd < 0 || received.Length < headerEnd + 4 + bodyLength)
        {
            int count = await stream.ReadAsync(buffer, cancel);
            Verify.That(count > 0, "client closed before completing the request");
            received.Write(buffer, 0, count);
            Verify.That(received.Length <= MaxRequestBytes, "request exceeds test limit");
            string text = Encoding.Latin1.GetString(received.GetBuffer(), 0, (int)received.Length);
            if (headerEnd >= 0)
            {
                continue;
            }

            headerEnd = text.IndexOf("\r\n\r\n", StringComparison.Ordinal);
            if (headerEnd < 0)
            {
                continue;
            }

            foreach (string line in text[..headerEnd].Split("\r\n"))
            {
                if (line.StartsWith("Content-Length:", StringComparison.OrdinalIgnoreCase))
                {
                    bodyLength = int.Parse(line["Content-Length:".Length..].Trim());
                }
            }
        }

        return (received.ToArray(), headerEnd, bodyLength);
    }

    private static async Task<string> ReadHeadersAsync(NetworkStream stream, CancellationToken cancel)
    {
        using var request = new MemoryStream();
        byte[] buffer = new byte[ReadBufferBytes];
        string headers;
        do
        {
            int count = await stream.ReadAsync(buffer, cancel);
            Verify.That(count > 0, "request closed before headers");
            request.Write(buffer, 0, count);
            Verify.That(request.Length <= MaxRequestBytes, "request exceeds test limit");
            headers = Encoding.ASCII.GetString(request.GetBuffer(), 0, (int)request.Length);
        } while (!headers.Contains("\r\n\r\n", StringComparison.Ordinal));

        return headers;
    }

    private static async Task StopAsync(CancellationTokenSource timeout, TcpListener listener, List<TcpClient> sockets,
        Task<ProcessResult>? child)
    {
        timeout.Cancel();
        listener.Stop();
        foreach (TcpClient socket in sockets)
        {
            socket.Dispose();
        }

        if (child is null)
        {
            return;
        }

        try
        {
            await child;
        }
        catch (OperationCanceledException)
        {
        }
    }
}
