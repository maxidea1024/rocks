using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static class HttpTransportTests
{
    public static void Register(TestSuite suite, Options options, IReadOnlyDictionary<string, string?> environment, string executable)
    {
        string name = Path.GetFileNameWithoutExtension(executable);
        if (!OperatingSystem.IsWindows() || RuntimeInformation.ProcessArchitecture != Architecture.X64 ||
            (name != "EngineTests" && name != "EngineModularTests"))
        {
            return;
        }

        string[] probes = name == "EngineTests" ? ["http-curl", "http-client"] : ["http-client"];
        foreach (string probe in probes)
        {
            foreach (string scenario in new[] { "get", "post", "limited" })
            {
                suite.Add("Native.HttpTransport." + probe + "." + scenario, async () =>
                {
                    using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
                    var listener = new TcpListener(IPAddress.Loopback, 0);
                    listener.Start();
                    Task<ProcessResult>? child = null;
                    try
                    {
                        int port = ((IPEndPoint)listener.LocalEndpoint).Port;
                        string url = $"http://127.0.0.1:{port}/probe";
                        child = ProcessRunner.RunAsync(new(executable,
                            ["--process-probe", probe, scenario, url], options.Root, environment,
                            Timeout: TimeSpan.FromSeconds(12)), timeout.Token);

                        Task<TcpClient> accept = listener.AcceptTcpClientAsync(timeout.Token).AsTask();
                        if (await Task.WhenAny(accept, child) == child)
                        {
                            var early = await child;
                            throw new InvalidOperationException($"HTTP probe exited before connecting ({early.ExitCode}): {early.StdOut} {early.StdErr}");
                        }

                        using TcpClient socket = await accept;
                        await using NetworkStream stream = socket.GetStream();
                        using var received = new MemoryStream();
                        byte[] buffer = new byte[1024];
                        int headerEnd = -1;
                        int bodyLength = 0;
                        while (headerEnd < 0 || received.Length < headerEnd + 4 + bodyLength)
                        {
                            int count = await stream.ReadAsync(buffer, timeout.Token);
                            Verify.That(count > 0, "client closed before completing the request");
                            received.Write(buffer, 0, count);
                            Verify.That(received.Length <= 16 * 1024, "request exceeds test limit");
                            string text = Encoding.Latin1.GetString(received.GetBuffer(), 0, (int)received.Length);
                            if (headerEnd < 0)
                            {
                                headerEnd = text.IndexOf("\r\n\r\n", StringComparison.Ordinal);
                                if (headerEnd >= 0)
                                {
                                    foreach (string line in text[..headerEnd].Split("\r\n"))
                                    {
                                        if (line.StartsWith("Content-Length:", StringComparison.OrdinalIgnoreCase))
                                        {
                                            bodyLength = int.Parse(line["Content-Length:".Length..].Trim());
                                        }
                                    }
                                }
                            }
                        }

                        byte[] request = received.ToArray();
                        string headers = Encoding.Latin1.GetString(request, 0, headerEnd);
                        Verify.That(headers.StartsWith((scenario == "post" ? "POST" : "GET") + " /probe HTTP/1.1\r\n",
                            StringComparison.Ordinal), "unexpected request line: " + headers);
                        if (scenario == "post")
                        {
                            string[] probeHeaders = headers.Split("\r\n").Where(line => line.StartsWith("X-Probe:", StringComparison.OrdinalIgnoreCase)).ToArray();
                            Verify.That(probeHeaders.Length == 1 && probeHeaders[0]["X-Probe:".Length..].Trim() == "one", "request header");
                            Verify.That(request.AsSpan(headerEnd + 4).SequenceEqual(new byte[] { 0x41, 0, 0xff, 0x42 }), "binary request body");
                        }
                        else
                        {
                            Verify.That(bodyLength == 0 && request.Length == headerEnd + 4, "GET unexpectedly contained a body");
                        }

                        byte[] response = Encoding.ASCII.GetBytes("HTTP/1.1 404 Not Found\r\nContent-Length: 4\r\nX-Reply: yes\r\nConnection: close\r\n\r\ntest");
                        await stream.WriteAsync(response, timeout.Token);
                        var result = await child;
                        Verify.Equal(0, result.ExitCode, $"HTTP probe {scenario}: {result.StdOut} {result.StdErr}");
                    }
                    finally
                    {
                        timeout.Cancel();
                        listener.Stop();
                        if (child is not null)
                        {
                            try
                            {
                                await child;
                            }
                            catch (OperationCanceledException) { }
                        }
                    }
                });
            }
        }

        suite.Add("Native.HttpTransport.http-client.running-and-pending-shutdown", async () =>
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
            var listener = new TcpListener(IPAddress.Loopback, 0);
            var sockets = new List<TcpClient>();
            Task<ProcessResult>? child = null;
            listener.Start();
            try
            {
                int port = ((IPEndPoint)listener.LocalEndpoint).Port;
                child = ProcessRunner.RunAsync(new(executable,
                    ["--process-probe", "http-shutdown", $"http://127.0.0.1:{port}/hold", $"http://127.0.0.1:{port}/barrier"],
                    options.Root, environment, Timeout: TimeSpan.FromSeconds(12)), timeout.Token);

                TcpClient? hold = null;
                TcpClient? barrier = null;
                for (int index = 0; index < 2; ++index)
                {
                    Task<TcpClient> accept = listener.AcceptTcpClientAsync(timeout.Token).AsTask();
                    if (await Task.WhenAny(accept, child) == child)
                    {
                        var early = await child;
                        throw new InvalidOperationException($"Shutdown probe exited before connecting ({early.ExitCode}): {early.StdOut} {early.StdErr}");
                    }

                    TcpClient socket = await accept;
                    sockets.Add(socket);
                    using var request = new MemoryStream();
                    byte[] buffer = new byte[512];
                    string headers;
                    do
                    {
                        int count = await socket.GetStream().ReadAsync(buffer, timeout.Token);
                        Verify.That(count > 0, "request closed before headers");
                        request.Write(buffer, 0, count);
                        Verify.That(request.Length <= 16 * 1024, "request exceeds test limit");
                        headers = Encoding.ASCII.GetString(request.GetBuffer(), 0, (int)request.Length);
                    } while (!headers.Contains("\r\n\r\n", StringComparison.Ordinal));

                    if (headers.StartsWith("GET /hold ", StringComparison.Ordinal))
                    {
                        hold = socket;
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

                Verify.That(hold is not null && barrier is not null, "both running and barrier requests must arrive");
                byte[] response = Encoding.ASCII.GetBytes("HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                await barrier!.GetStream().WriteAsync(response, timeout.Token);
                var result = await child;
                Verify.Equal(0, result.ExitCode, $"Shutdown probe: {result.StdOut} {result.StdErr}");
            }
            finally
            {
                timeout.Cancel();
                listener.Stop();
                foreach (TcpClient socket in sockets)
                {
                    socket.Dispose();
                }

                if (child is not null)
                {
                    try
                    {
                        await child;
                    }
                    catch (OperationCanceledException) { }
                }
            }
        });
    }
}
