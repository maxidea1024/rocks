using System.Globalization;

namespace Rocks.Tooling.Common;

/// <summary>한 때에 잰 프로세스와 그 자식들의 자원 사용이다. IoBytes는 읽고 쓴 양과 그 밖의 입출력을 더한 값이다.</summary>
internal readonly record struct ProcessTreeUsage(TimeSpan CpuTime, long IoBytes);

/// <summary>
/// 기준 시간을 넘긴 프로세스를 끊을지 정한다(<see cref="ProcessTimeLimit"/>). 시계와 프로세스를 직접 보지 않으므로 시험이 값을 넣어 확인할 수 있다.
/// </summary>
internal sealed class ProcessWatch(ProcessTimeLimit limit)
{
    private ProcessTreeUsage? last;

    private TimeSpan lastChange;

    /// <summary>
    /// 돈 시간이 elapsed일 때의 사용량(재지 못했으면 null)을 보고, 끊어야 하면 그 까닭을, 아니면 null을 돌려준다. 기준 시간이 지난 뒤 때마다 부른다.
    /// </summary>
    public string? Check(TimeSpan elapsed, ProcessTreeUsage? usage)
    {
        if (elapsed >= limit.Maximum)
        {
            return $"it was still running after {Minutes(limit.Maximum)}";
        }

        if (usage is not { } current)
        {
            return $"it exceeded its time limit of {Minutes(limit.Base)}";
        }

        if (limit.Cpu is { } most && current.CpuTime >= most)
        {
            return $"it used {Minutes(most)} of CPU time";
        }

        // 자식이 끝나면 합이 줄어든다. 그것도 진행이다.
        if (last != current)
        {
            last = current;
            lastChange = elapsed;
        }
        else if (elapsed - lastChange >= limit.Idle)
        {
            return $"it used no CPU time and no I/O for {Minutes(limit.Idle)}";
        }

        return null;
    }

    private static string Minutes(TimeSpan time) => time < TimeSpan.FromMinutes(1)
        ? string.Create(CultureInfo.InvariantCulture, $"{time.TotalSeconds:0.###} s")
        : string.Create(CultureInfo.InvariantCulture, $"{time.TotalMinutes:0.#} minutes");
}
