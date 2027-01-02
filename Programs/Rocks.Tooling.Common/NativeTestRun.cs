namespace Rocks.Tooling.Common;

/// <summary>
/// <see cref="NativeTestRunner"/>의 한 실행이다. 사용 예:
/// <code>
/// NativeTestRun run = new(executable, root, Path.Combine(output, "tests"), report) { DefaultJobs = 8 };
/// NativeTestSummary summary = await NativeTestRunner.RunAsync(run, cancellationToken);
/// return summary.Succeeded ? 0 : 1;
/// </code>
/// </summary>
/// <param name="Executable">시험 실행 파일이다.</param>
/// <param name="WorkingDirectory">시험 프로세스의 현재 폴더다. 시험은 저장소 루트를 기대한다.</param>
/// <param name="ResultsDirectory">이름 목록, 진행 파일, 로그를 두는 폴더다. 한 번에 한 실행만 쓴다.</param>
/// <param name="ReportPath">합친 보고서(JSON)를 쓰는 곳이다.</param>
public sealed record NativeTestRun(string Executable, string WorkingDirectory, string ResultsDirectory, string ReportPath)
{
    /// <summary>자식의 환경 변수다. null이면 부모의 것을 물려준다.</summary>
    public IReadOnlyDictionary<string, string?>? Environment { get; init; }

    /// <summary>돌릴 시험의 정확한 이름을 한 줄에 하나씩 적은 파일이다.</summary>
    public string? TestsFile { get; init; }

    /// <summary>고를 이름의 일부다. 쉼표로 여럿이다. 비어 있으면 모두 고른다.</summary>
    public string Filter { get; init; } = "";

    /// <summary>뺄 이름의 일부다. 쉼표로 여럿이다.</summary>
    public string Exclude { get; init; } = "";

    /// <summary>함께 도는 프로세스 수다. null이면 <see cref="DefaultJobs"/>, CPU, 메모리, 시험 수로 정한다.</summary>
    public int? Jobs { get; init; }

    /// <summary><see cref="Jobs"/>가 없을 때의 상한이다.</summary>
    public int DefaultJobs { get; init; } = System.Environment.ProcessorCount;

    /// <summary>시험 하나의 결과가 이만큼 나오지 않으면 멈춘 것으로 보고 그 프로세스를 끊는다.</summary>
    public TimeSpan IdleLimit { get; init; } = TimeSpan.FromMinutes(30);

    /// <summary>시험 전체의 제한이다. 넘으면 남은 시험을 돌지 않은 것으로 적고 끝낸다. null이면 없다.</summary>
    public TimeSpan? TotalLimit { get; init; }

    /// <summary><see cref="ResultsDirectory"/>에 통과로 확정된 시험을 다시 돌리지 않는가.</summary>
    public bool Resume { get; init; }

    /// <summary>결과와 요약을 한 줄씩 받는다. 여러 스레드가 동시에 부르지 않는다.</summary>
    public Action<string> WriteLine { get; init; } = Console.WriteLine;

    // 시험이 실행 파일 대신 도구 자신을 띄울 때 앞에 붙이는 인자다.
    internal IReadOnlyList<string> LeadingArguments { get; init; } = [];

    // 저장소의 상태를 글로 준다. 시험이 git 없이 지문을 바꿀 때 쓴다.
    internal Func<CancellationToken, Task<string>>? SourceState { get; init; }

    // 첫 시험이 시작하기까지의 제한이다. null이면 IdleLimit과 같다. 시험이 IdleLimit을 짧게 두어도 바쁜 컴퓨터에서 프로세스가 켜지는 시간은
    // 세지 않게 한다.
    internal TimeSpan? StartLimit { get; init; }

    // END 뒤에 출력이 닫히기를 기다리는 시간이다.
    internal TimeSpan EndLimit { get; init; } = TimeSpan.FromMinutes(1);
}

/// <summary>한 실행의 결과다. <c>ProcessFailures</c>는 어느 시험의 실패도 아닌 프로세스의 실패 수다.</summary>
public sealed record NativeTestSummary(int Listed, int Selected, int Passed, int Failed, int NotRun, int Resumed, int Processes, int ProcessFailures)
{
    /// <summary>고른 시험이 모두 통과했고 프로세스의 실패가 없었는가.</summary>
    public bool Succeeded => Failed == 0 && NotRun == 0 && ProcessFailures == 0 && Passed == Selected;
}
