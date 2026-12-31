using System.Collections.Frozen;
using System.Diagnostics;
using System.Globalization;

namespace Rocks.Build;

/// <summary>
/// 긴 빌드가 도는 동안 끝낸 액션의 증분 기록을 디스크에 남긴다(Docs/Design/UnityBuildPch.ko.md 4.5절). 빌드가 강제로 꺼져도 남긴 액션은 다음
/// 빌드가 다시 돌지 않는다. 남기기 직전에 입력이 빌드 시작 때와 같은지 확인하고, <b>확인을 시작하기 전에 끝난 액션만</b> 남긴다.
/// <list type="bullet">
/// <item>확인을 통과한 기록은 확정이다. 뒤에 입력이 바뀌어도 버리지 않는다.</item>
/// <item>입력이 달라졌으면 남기지 않고 <see cref="InputsChanged"/>가 참이 되며 더 확인하지 않는다. 그 구간에 끝난 액션은 어느 내용을 읽었는지
/// 알 수 없다. 입력이 다시 돌아와도 같으므로 빌드는 새 액션을 시작하지 않고 실패로 끝낸다.</item>
/// <item>입력을 읽지 못했으면(다른 프로그램이 잠깐 연 파일 등) 판정하지 않고 다음 차례에 다시 본다.</item>
/// </list>
/// 확인은 스레드 하나에서 돌고 액션을 멈추지 않으며, 차례마다 결과와 걸린 시간을 한 줄로 알린다. 오래 끝나지 않는 확인은 도는 동안에도 알린다.
/// 그 스레드의 우선순위는 낮추지 않는다. 낮추면 CPU가 꽉 찬 PC에서 컴파일러에 밀려 끝나지 않는다. 사용 예:
/// <code>
/// var checkpoints = new RecordCheckpoints(store, stop => InputsUnchanged(stop));
/// Task running = checkpoints.RunAsync(CheckpointSchedule.Default, stop.Token);
/// </code>
/// </summary>
/// <param name="store">이 빌드의 증분 기록이다.</param>
/// <param name="inputsUnchanged">입력이 빌드 시작 때와 같은지 확인한다. 토큰이 취소되면 <see cref="OperationCanceledException"/>으로 끝낸다.</param>
/// <param name="notice">차례마다 결과 한 줄을 받는다. 없으면 표준 출력에 쓴다.</param>
internal sealed class RecordCheckpoints(IncrementalStore store, Func<CancellationToken, bool> inputsUnchanged, Action<string>? notice = null)
{
    private FrozenDictionary<string, CachedAction> confirmed = FrozenDictionary<string, CachedAction>.Empty;

    private volatile bool inputsChanged;

    /// <summary>확인 중에 입력이 바뀐 것을 보았는가다. 도는 액션들이 함께 읽는다.</summary>
    public bool InputsChanged => inputsChanged;

    /// <summary>
    /// 이 액션의 지금 기록이 확인을 통과했는가다. 확인한 뒤에 다시 돈 액션은 새 기록이므로 거짓이다. <see cref="RunAsync"/>가 끝난 뒤에 묻는다.
    /// </summary>
    public bool IsConfirmed(string id) => confirmed.TryGetValue(id, out CachedAction? kept) && store.Holds(id, kept);

    /// <summary>
    /// <paramref name="schedule"/>의 때마다 한 번 확인하고 남긴다. <paramref name="stop"/>이 취소되거나 입력이 바뀐 것을 보면 끝난다(취소는 예외가
    /// 아니다). 돌려준 작업이 끝난 뒤에는 파일을 쓰지 않는다.
    /// </summary>
    public async Task RunAsync(CheckpointSchedule schedule, CancellationToken stop)
    {
        try
        {
            while (!InputsChanged)
            {
                await schedule.Next(stop);
                Task check = Task.Factory.StartNew(() => Take(stop), CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default);
                await ReportLateAsync(check, schedule, stop);
                await check;
                schedule.Taken?.Invoke();
            }
        }
        catch (OperationCanceledException) when (stop.IsCancellationRequested)
        {
        }
    }

    // 확인이 끝나거나 취소될 때까지 기다리며, 늦을 때마다 한 줄을 남긴다. 확인의 예외는 부른 쪽이 받는다.
    private async Task ReportLateAsync(Task check, CheckpointSchedule schedule, CancellationToken stop)
    {
        if (schedule.Late is null)
        {
            return;
        }

        long started = Stopwatch.GetTimestamp();
        using var ended = CancellationTokenSource.CreateLinkedTokenSource(stop);
        while (true)
        {
            Task late = schedule.Late(ended.Token);
            await Task.WhenAny(check, late);
            if (check.IsCompleted || !late.IsCompletedSuccessfully)
            {
                break;
            }

            Notify($"the input check has been running for {Seconds(started)}, so nothing was saved since the previous check. A build that is killed now runs those actions again.");
        }

        ended.Cancel();
    }

    /// <summary>한 번 확인하고, 통과하면 확인을 시작하기 전에 끝난 액션의 기록을 남긴다.</summary>
    internal void Take(CancellationToken stop)
    {
        FrozenDictionary<string, CachedAction> finished = store.Snapshot();
        if (confirmed.Count == finished.Count && finished.All(pair => confirmed.TryGetValue(pair.Key, out CachedAction? kept) && ReferenceEquals(kept, pair.Value)))
        {
            Notify("no action finished since the previous check.");
            return;
        }

        long started = Stopwatch.GetTimestamp();
        try
        {
            if (!Unchanged(stop))
            {
                inputsChanged = true;
                Console.Error.WriteLine("Build inputs changed while the build was running, so it fails and starts no new action. Actions finished before the previous check keep their records.");
                return;
            }

            stop.ThrowIfCancellationRequested();
            string took = Seconds(started);
            store.Save(finished);
            confirmed = finished;
            Notify($"saved {finished.Count} action record(s); the input check took {took}.");
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // 읽지 못한 입력은 바뀐 것인지 알 수 없고, 쓰지 못한 기록은 다음 차례나 빌드 끝에 다시 쓴다.
            Notify($"nothing saved after {Seconds(started)}, the next check tries again: {error.Message}");
        }
    }

    private void Notify(string result) => (notice ?? Console.WriteLine)("Build records: " + result);

    private static string Seconds(long started) => string.Create(CultureInfo.InvariantCulture, $"{Stopwatch.GetElapsedTime(started).TotalSeconds:F1} s");

    // 없어진 입력은 바뀐 것이다.
    private bool Unchanged(CancellationToken stop)
    {
        try
        {
            return inputsUnchanged(stop);
        }
        catch (Exception error) when (error is FileNotFoundException or DirectoryNotFoundException)
        {
            return false;
        }
    }
}
