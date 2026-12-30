namespace Rocks.Build;

/// <summary>도는 중의 기록 저장(<see cref="RecordCheckpoints"/>)을 언제 할지다. 시험은 때를 직접 정한다.</summary>
/// <param name="Next">다음 때까지 기다린다. 토큰이 취소되면 <see cref="OperationCanceledException"/>으로 끝낸다.</param>
/// <param name="Taken">확인 한 번이 끝날 때마다 부른다(없으면 null).</param>
internal sealed record CheckpointSchedule(Func<CancellationToken, Task> Next, Action? Taken = null)
{
    /// <summary>
    /// 빌드가 쓰는 간격이다. 큰 타깃의 확인은 1분쯤 걸리므로(2026-12-30, EngineTests 61초) 그보다 넉넉히 길게 둔다. 이보다 짧은 빌드는 확인하지 않는다.
    /// </summary>
    public static readonly TimeSpan Interval = TimeSpan.FromMinutes(10);

    public static readonly CheckpointSchedule Default = new(stop => Task.Delay(Interval, stop));
}
