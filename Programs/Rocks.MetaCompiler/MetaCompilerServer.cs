using System.Text;
using System.Text.Json;

namespace Rocks.MetaCompiler;

/// <summary>
/// <c>serve</c> 명령이다(Docs/Design/ReflectionHeaderParser.ko.md HP7c — 빌드당 MetaCompiler 프로세스 하나). 표준 입력의 한 줄이 요청 하나다:
/// <c>{"id": 7, "args": ["@module.rsp"]}</c>. 요청마다 단독 실행과 같은 명령(<see cref="Program.RunAsync"/>)을 비동기 작업으로 돌리고, 끝나면 표준 출력에 응답 한
/// 줄을 쓴다: <c>{"id": 7, "exit": 0, "stdout": "…", "stderr": "…"}</c>. 요청들은 함께 돌 수 있다(순서·동시성은 요청하는 쪽이 정한다).
/// <list type="bullet">
/// <item>콘솔 출력은 요청마다의 버퍼로 간다(<see cref="RoutedWriter"/> — 비동기 흐름별). 요청 밖 출력은 표준 오류로 간다.</item>
/// <item>요청 안의 예상하지 못한 예외는 종료 코드 <see cref="InternalErrorExitCode"/>와 표준 오류의 예외 문구로 알린다(조용히 넘기지 않는다).</item>
/// <item>표준 입력이 끝나면 남은 요청을 모두 마치고 0으로 끝난다. 잘못된 요청 줄은 서버를 멈춘다(종료 코드 2).</item>
/// </list>
/// 셰이더 파라미터 생성(<c>shader-parameters</c>)은 실행 사이에 공유되는 캐시가 있어 받지 않는다(HP8).
/// </summary>
internal static class MetaCompilerServer
{
    /// <summary>요청 안에서 예상하지 못한 예외가 난 종료 코드다.</summary>
    public const int InternalErrorExitCode = 70;

    private static readonly AsyncLocal<TextWriter?> CurrentOut = new();

    private static readonly AsyncLocal<TextWriter?> CurrentError = new();

    public static async Task<int> RunAsync()
    {
        var encoding = new UTF8Encoding(false);
        TextWriter protocol = new StreamWriter(Console.OpenStandardOutput(), encoding) { AutoFlush = true };
        TextWriter fallbackError = new StreamWriter(Console.OpenStandardError(), encoding) { AutoFlush = true };
        Console.SetOut(new RoutedWriter(CurrentOut, fallbackError));
        Console.SetError(new RoutedWriter(CurrentError, fallbackError));
        using TextReader input = new StreamReader(Console.OpenStandardInput(), encoding);
        var running = new List<Task>();
        var protocolGate = new Lock();
        string? line;
        while ((line = await input.ReadLineAsync()) is not null)
        {
            if (line.Length == 0)
            {
                continue;
            }

            (long id, string[] arguments)? request = Parse(line);
            if (request is not (long id, string[] arguments))
            {
                fallbackError.WriteLine("error RMC1000: invalid serve request line: " + line);
                await Task.WhenAll(running);
                return 2;
            }

            if (arguments.Length != 0 && arguments[0] is "serve" or "shader-parameters")
            {
                Respond(protocol, protocolGate, id, 2, "", $"error RMC1000: '{arguments[0]}' is not served (run it as its own process)\n");
                continue;
            }

            running.Add(Task.Run(async () =>
            {
                var output = new StringWriter();
                var error = new StringWriter();
                CurrentOut.Value = TextWriter.Synchronized(output);
                CurrentError.Value = TextWriter.Synchronized(error);
                int exit;
                try
                {
                    exit = await Program.RunAsync(arguments);
                }
                catch (Exception failure)
                {
                    error.WriteLine("error RMC1000: internal MetaCompiler failure: " + failure);
                    exit = InternalErrorExitCode;
                }

                Respond(protocol, protocolGate, id, exit, output.ToString(), error.ToString());
            }));
        }

        await Task.WhenAll(running);
        return 0;
    }

    private static (long Id, string[] Arguments)? Parse(string line)
    {
        try
        {
            using JsonDocument document = JsonDocument.Parse(line);
            JsonElement root = document.RootElement;
            if (root.ValueKind != JsonValueKind.Object || !root.TryGetProperty("id", out JsonElement id) || !id.TryGetInt64(out long value) ||
                !root.TryGetProperty("args", out JsonElement args) || args.ValueKind != JsonValueKind.Array)
            {
                return null;
            }

            string[] arguments = [.. args.EnumerateArray().Select(item => item.GetString() ?? throw new JsonException("null argument"))];
            return (value, arguments);
        }
        catch (Exception error) when (error is JsonException or InvalidOperationException)
        {
            return null;
        }
    }

    private static void Respond(TextWriter protocol, Lock gate, long id, int exit, string stdout, string stderr)
    {
        string json = JsonSerializer.Serialize(new { id, exit, stdout, stderr });
        lock (gate)
        {
            protocol.WriteLine(json);
        }
    }

    // Console.Out·Error를 비동기 흐름의 현재 요청 버퍼로 보낸다(요청 밖이면 fallback).
    private sealed class RoutedWriter(AsyncLocal<TextWriter?> current, TextWriter fallback) : TextWriter
    {
        public override Encoding Encoding => Encoding.UTF8;

        private TextWriter Target => current.Value ?? fallback;

        public override void Write(char value) => Target.Write(value);

        public override void Write(string? value) => Target.Write(value);

        public override void Write(char[] buffer, int index, int count) => Target.Write(buffer, index, count);

        public override void WriteLine(string? value) => Target.WriteLine(value);

        public override void Flush() => Target.Flush();
    }
}
