using System.Net.Sockets;
using System.Text;

namespace Rocks.ToolTests;

internal sealed record LoopbackReply(string Status, string Type, byte[] Body, string Fields);

internal sealed class LoopbackGetServer(
    Func<string, IReadOnlyDictionary<string, string>, CancellationToken, Task<LoopbackReply>> respond)
{
    // 시험 서버가 받는 GET 요청 헤더의 상한이다.
    private const int MaxRequestHeaderBytes = 16 * 1024;

    public async Task ServeAsync(TcpListener listener, CancellationToken stop)
    {
        List<Task> requests = [];
        try
        {
            while (!stop.IsCancellationRequested)
            {
                TcpClient client = await listener.AcceptTcpClientAsync(stop);
                requests.Add(HandleAsync(client, stop));
            }
        }
        catch (OperationCanceledException) when (stop.IsCancellationRequested)
        {
        }
        finally
        {
            await Task.WhenAll(requests);
        }
    }

    private async Task HandleAsync(TcpClient client, CancellationToken stop)
    {
        using (client)
        {
            try
            {
                NetworkStream stream = client.GetStream();
                using var reader = new StreamReader(stream, Encoding.ASCII, false, leaveOpen: true);
                string? requestLine = await reader.ReadLineAsync(stop);
                // 취소가 연결 직후 도착하면 GET을 쓰기 전에 TCP를 정상적으로 닫을 수 있다.
                if (requestLine is null)
                {
                    return;
                }

                string[] fields = requestLine.Split(' ');
                Verify.That(fields.Length == 3 && fields[0] == "GET" && fields[2] == "HTTP/1.1",
                    "unexpected GET request: " + requestLine);
                string path = fields[1];
                var requestHeaders = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                int headerBytes = 0;
                string line;
                do
                {
                    line = await reader.ReadLineAsync(stop) ??
                        throw new EndOfStreamException("GET request ended before its headers");
                    headerBytes += line.Length + 2;
                    Verify.That(headerBytes <= MaxRequestHeaderBytes, "GET request headers exceed test limit");
                    if (line.Length != 0)
                    {
                        int colon = line.IndexOf(':');
                        Verify.That(colon > 0, "malformed GET request header");
                        requestHeaders.Add(line[..colon], line[(colon + 1)..].Trim());
                    }
                } while (line.Length != 0);

                var reply = await respond(path, requestHeaders, stop);
                string headers = $"HTTP/1.1 {reply.Status}\r\nDate: {DateTimeOffset.UtcNow:R}\r\n{reply.Fields}" +
                    $"Content-Type: {reply.Type}\r\nConnection: close\r\n";
                if (!reply.Status.StartsWith("304 ", StringComparison.Ordinal))
                {
                    headers += $"Content-Length: {reply.Body.Length}\r\n";
                }

                byte[] response = [.. Encoding.ASCII.GetBytes(headers + "\r\n"), .. reply.Body];
                await stream.WriteAsync(response, stop);
            }
            catch (OperationCanceledException) when (stop.IsCancellationRequested)
            {
            }
        }
    }
}
