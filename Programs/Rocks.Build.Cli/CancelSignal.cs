namespace Rocks.Build.Cli;

/// <summary>
/// 러너의 정상 취소 신호다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 M1). 편집기는 러너를 입력 pipe와 함께 띄우고
/// <c>--cancel-signal stdin</c>을 넘긴다. 취소할 때 자식을 죽이지 않고 pipe를 닫으면, 러너가 표준 입력의 끝(EOF)을 보고 Ctrl+C와 같은
/// 취소 토큰을 당긴다. 그 뒤는 기존 취소 경로다(Sparks 단계는 도구가 끝나기를 기다린다 — 도구가 잠금을 남기지 않는다). 편집기가 죽어도 pipe가
/// 닫히므로 러너가 스스로 취소한다.
/// </summary>
internal static class CancelSignal
{
    /// <summary>최상위 옵션 이름이다. 명령 해석 전에 어느 자리에서든 떼어 낸다.</summary>
    public const string Option = "--cancel-signal";

    /// <summary>표준 입력의 끝을 취소로 보는 값이다(유일한 값).</summary>
    public const string StandardInput = "stdin";

    /// <summary>취소로 끝난 실행의 종료 코드다.</summary>
    public const int CancelledExitCode = 130;

    // 취소로 끝난 실행이 표준 오류에 쓰는 줄이다.
    private const string CancelledLine = "ROCKS-BUILD-CANCELLED: Build cancelled before successful completion.";

    // 표준 입력을 읽어 버리는 칸 크기다.
    private const int DrainBufferBytes = 256;

    /// <summary>
    /// 러너 진입점의 취소 배선이다(Program과 시험이 같은 코드를 쓴다 — 32.123절 리뷰 nit). args에서 신호를 떼고, 있으면 표준 입력의 끝을
    /// 감시한 뒤 나머지 인자와 토큰으로 body를 돈다. 취소 예외는 그대로 올린다(<see cref="ReportCancelled"/>가 받는다).
    /// </summary>
    public static Task<int> RunAsync(string[] args, CancellationTokenSource cancellation, Func<string[], CancellationToken, Task<int>> body)
    {
        string[] rest = Take(args, out bool standardInput);
        if (standardInput)
        {
            _ = WatchAsync(Console.OpenStandardInput(), cancellation);
        }

        return body(rest, cancellation.Token);
    }

    /// <summary>취소로 끝났음을 표준 오류에 한 줄로 알리고 <see cref="CancelledExitCode"/>를 돌려준다.</summary>
    public static int ReportCancelled()
    {
        Console.Error.WriteLine(CancelledLine);
        return CancelledExitCode;
    }

    /// <summary>
    /// args에서 <c>--cancel-signal &lt;값&gt;</c> 쌍을 떼어 낸 나머지를 돌려준다. standardInput은 쌍이 있었는지다. 값이 없거나, <c>stdin</c>이
    /// 아니거나, 두 번 오면 <see cref="ArgumentException"/>이다.
    /// </summary>
    public static string[] Take(string[] args, out bool standardInput)
    {
        standardInput = false;
        var rest = new List<string>(args.Length);
        for (int index = 0; index < args.Length; ++index)
        {
            if (args[index] != Option)
            {
                rest.Add(args[index]);
                continue;
            }

            if (standardInput)
            {
                throw new ArgumentException($"Option {Option} is given twice.");
            }

            if (index + 1 >= args.Length)
            {
                throw new ArgumentException($"Option {Option} needs a value.");
            }

            string value = args[++index];
            if (value != StandardInput)
            {
                throw new ArgumentException($"Option {Option} takes {StandardInput}, not '{value}'.");
            }

            standardInput = true;
        }

        return [.. rest];
    }

    /// <summary>
    /// input을 끝까지 읽어 버린 뒤 cancellation을 취소하는 작업을 시작한다. 읽기 오류(끊긴 pipe)도 끝으로 본다 — 쓰는 쪽(편집기)이 사라진 것이다.
    /// 처음부터 닫힌 입력이면 바로 취소한다. 돌려준 작업은 취소한 뒤 끝난다(시험이 기다린다).
    /// </summary>
    public static Task WatchAsync(Stream input, CancellationTokenSource cancellation)
    {
        return Task.Run(async () =>
        {
            byte[] buffer = new byte[DrainBufferBytes];
            try
            {
                while (await input.ReadAsync(buffer) > 0)
                {
                }
            }
            catch (IOException)
            {
                // 끊긴 pipe는 쓰는 쪽이 닫힌 것과 같다.
            }

            try
            {
                cancellation.Cancel();
            }
            catch (ObjectDisposedException)
            {
                // 명령이 이미 끝나 토큰을 정리했다 — 취소할 일이 없다.
            }
        });
    }
}
