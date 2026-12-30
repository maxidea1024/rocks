using System.Text.Encodings.Web;
using System.Text.Json;

namespace Rocks.Build.Cli;

/// <summary>
/// Sparks compile 러너의 출력이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.114절 b-D3). 글 모드는 러너 줄을 표준 출력에, 도구 stderr를 표준
/// 오류에 그대로 쓴다. JSON 모드(<c>--format json</c>)는 러너 줄을 <c>{"kind":"log","level":...,"message":...}</c>로, 도구 stdout(이미 JSON
/// Lines)을 그대로, 도구 stderr를 <c>log</c> error로 쓴다 — 편집기는 stderr를 stdout에 합쳐 받으므로 표준 출력의 모든 줄이 JSON이다. 도구의 두
/// stream 콜백은 서로 다른 스레드에서 오므로 쓰기를 lock 하나로 직렬화한다.
/// </summary>
internal sealed class SparksRunOutput(bool json)
{
    // 도구의 알림 줄 머리다(SparksTools 7.6절 — 링크 note).
    private const string ToolNotePrefix = "sparks: note: ";

    // 문자열 값은 JSON 규칙대로만 escape하고 비 ASCII(한글 경로)는 그대로 둔다(HTML에 넣지 않는다).
    private static readonly JsonSerializerOptions LogOptions = new() { Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping };

    private readonly Lock gate = new();

    /// <summary>JSON 모드인가다.</summary>
    public bool Json => json;

    public void Info(string message) => Log("info", message);

    public void Error(string message) => Log("error", message);

    /// <summary>도구 표준 출력 줄 하나다(두 모드 모두 그대로).</summary>
    public void ToolLine(string line)
    {
        lock (gate)
        {
            Console.WriteLine(line);
        }
    }

    /// <summary>
    /// 도구 표준 오류 줄 하나다. 글 모드는 표준 오류에 그대로, JSON 모드는 <c>log</c>다: <c>sparks: note: </c>로 시작하면 info, 나머지는
    /// error다(36-EI6f4.ko.md 32.116절 N3).
    /// </summary>
    public void ToolErrorLine(string line)
    {
        if (json)
        {
            Log(line.StartsWith(ToolNotePrefix, StringComparison.Ordinal) ? "info" : "error", line);
            return;
        }

        lock (gate)
        {
            Console.Error.WriteLine(line);
        }
    }

    /// <summary><c>log</c> 객체 한 줄이다(최상위 예외를 쓸 때도 쓴다).</summary>
    public static string LogLine(string level, string message) =>
        "{\"kind\":\"log\",\"level\":" + JsonSerializer.Serialize(level, LogOptions) + ",\"message\":" + JsonSerializer.Serialize(message, LogOptions) + "}";

    private void Log(string level, string message)
    {
        lock (gate)
        {
            // 글 모드의 러너 줄은 지금처럼 표준 출력이다(실패 요약 포함 — 32.86절).
            Console.WriteLine(json ? LogLine(level, message) : message);
        }
    }
}
