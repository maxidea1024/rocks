using System.Diagnostics;
using System.Globalization;

namespace Rocks.Tooling.Common;

/// <summary>
/// 빌드 앞부분의 구간별 시간과 끝의 요약 줄이다(Docs/Design/UnityBuildPch.ko.md 13.2절). 증거(<see cref="BuildEvidence"/>)를 시작하기 전의 구간도 모아 두었다가
/// 넘긴다. 사용 예: <c>var phases = new BuildPhases(); … phases.Mark("prepare.rules"); … phases.RecordTo(evidence);</c>
/// </summary>
public sealed class BuildPhases
{
    // 요약에 싣는 구간의 하한이다.
    private static readonly TimeSpan Shown = TimeSpan.FromSeconds(1);

    private readonly long started = Stopwatch.GetTimestamp();

    private readonly List<(string Name, TimeSpan Duration)> pending = [];

    private long last;

    public BuildPhases() => last = started;

    /// <summary>시작한 뒤 지난 시간이다.</summary>
    public TimeSpan Elapsed => Stopwatch.GetElapsedTime(started);

    /// <summary>앞의 표시(또는 시작)부터 지금까지를 name 구간으로 적는다.</summary>
    public void Mark(string name)
    {
        long now = Stopwatch.GetTimestamp();
        pending.Add((name, Stopwatch.GetElapsedTime(last, now)));
        last = now;
    }

    /// <summary>지금부터 다시 잰다. 앞의 표시부터 지금까지는 어느 구간에도 적지 않는다(다른 곳이 이미 적은 시간일 때 쓴다).</summary>
    public void Skip() => last = Stopwatch.GetTimestamp();

    /// <summary>적어 둔 구간을 증거의 단계로 넘긴다.</summary>
    public void RecordTo(BuildEvidence evidence)
    {
        foreach ((string name, TimeSpan duration) in pending)
        {
            evidence.RecordStep(name, [name], 0, duration);
        }

        pending.Clear();
    }

    // 적어 둔 구간을 단계로 꺼낸다. 증거가 끝나는 중이라 RecordStep을 받지 않을 때 증거가 직접 쓴다.
    internal EvidenceStep[] Take()
    {
        EvidenceStep[] steps = [.. pending.Select(phase => new EvidenceStep(phase.Name, [phase.Name], 0, phase.Duration.Ticks * 100, "PASS", false))];
        pending.Clear();
        return steps;
    }

    /// <summary>
    /// 1초를 넘긴 구간을 큰 순서로 적은 한 줄이다. 안쪽 구간이 있는 단계는 뺀다(예: <c>native.*</c>가 있으면 <c>native</c> — 같은 시간을 두 번 적지 않는다).
    /// </summary>
    public static string Summary(TimeSpan total, IReadOnlyList<EvidenceStep> steps)
    {
        bool Detailed(string name) => steps.Any(step => step.Name.StartsWith(name + ".", StringComparison.Ordinal));
        string[] shown = [.. steps.Where(step => Duration(step) > Shown && !Detailed(step.Name)).OrderByDescending(step => step.DurationNs)
            .Select(step => $"{step.Name} {Seconds(Duration(step))}")];
        return $"Build time: {Seconds(total)}" + (shown.Length == 0 ? "" : $" ({string.Join(", ", shown)})");
    }

    private static TimeSpan Duration(EvidenceStep step) => TimeSpan.FromTicks(step.DurationNs / 100);

    private static string Seconds(TimeSpan time) => string.Create(CultureInfo.InvariantCulture, $"{time.TotalSeconds:0} s");
}
