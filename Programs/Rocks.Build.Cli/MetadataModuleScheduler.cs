namespace Rocks.Build.Cli;

/// <summary>
/// 메타 모듈을 의존 순서대로 함께 돌린다(Docs/Design/ReflectionHeaderParser.ko.md HP7, MetaCompilerSpeed MCS4).
/// <list type="bullet">
/// <item>items는 의존 모듈이 앞에 오는 순서(후위 순서)다. 모듈은 앞선 모듈(predecessors — import와 생성 include 루트의 소유 모듈)이 모두 성공한 뒤 시작한다.</item>
/// <item>동시에 도는 모듈은 parallelism개까지다. 한 모듈이 실패(0이 아닌 종료 코드나 예외)하면 아직 시작하지 않은 모듈은 시작하지 않는다.</item>
/// <item>결과는 items 순서에서 가장 앞선 실패 코드다(끝난 순서가 아니다 — 같은 입력이면 같은 진단). 모두 성공하면 null이다. 예외는 모든 모듈이 끝난 뒤 다시 던진다.</item>
/// </list>
/// 사용 예: <c>int? failure = await MetadataModuleScheduler.RunAsync(prepared, item =&gt; item.Run.Name, predecessors, 8, RunModuleAsync, token);</c>
/// </summary>
public static class MetadataModuleScheduler
{
    /// <summary>앞선 모듈이 실패해 시작하지 않은 모듈의 표지다(결과에서 빠진다).</summary>
    private const int NotStarted = int.MinValue;

    /// <summary>items를 의존 순서대로 parallelism개까지 함께 돌린다.</summary>
    /// <exception cref="ArgumentOutOfRangeException">parallelism이 1보다 작다.</exception>
    public static async Task<int?> RunAsync<T>(IReadOnlyList<T> items, Func<T, string> name, IReadOnlyDictionary<string, IReadOnlyList<string>> predecessors,
        int parallelism, Func<T, Task<int?>> run, CancellationToken cancellationToken)
    {
        ArgumentOutOfRangeException.ThrowIfLessThan(parallelism, 1);
        var tasks = new Dictionary<string, Task<int?>>(StringComparer.Ordinal);
        var ordered = new List<Task<int?>>(items.Count);
        using var slots = new SemaphoreSlim(parallelism);
        int stopped = 0;
        foreach (T item in items)
        {
            string itemName = name(item);
            Task<int?>[] before = [.. (predecessors.TryGetValue(itemName, out IReadOnlyList<string>? names) ? names : [])
                .Where(tasks.ContainsKey).Select(predecessor => tasks[predecessor])];
            Task<int?> task = RunOneAsync(item, before);
            tasks[itemName] = task;
            ordered.Add(task);
        }

        async Task<int?> RunOneAsync(T item, Task<int?>[] before)
        {
            int?[] results;
            try
            {
                results = await Task.WhenAll(before);
            }
            catch (Exception)
            {
                return NotStarted;
            }

            if (results.Any(result => result is not null) || Volatile.Read(ref stopped) != 0)
            {
                return NotStarted;
            }

            await slots.WaitAsync(cancellationToken);
            try
            {
                if (Volatile.Read(ref stopped) != 0)
                {
                    return NotStarted;
                }

                int? result = await run(item);
                if (result is not null)
                {
                    Volatile.Write(ref stopped, 1);
                }

                return result;
            }
            catch (Exception)
            {
                Volatile.Write(ref stopped, 1);
                throw;
            }
            finally
            {
                slots.Release();
            }
        }

        try
        {
            await Task.WhenAll(ordered);
        }
        catch (Exception)
        {
            // 첫 예외(items 순서)를 그대로 던진다.
            foreach (Task<int?> task in ordered)
            {
                if (task.IsFaulted)
                {
                    System.Runtime.ExceptionServices.ExceptionDispatchInfo.Capture(task.Exception!.InnerException!).Throw();
                }
            }

            throw;
        }

        return ordered.Select(task => task.Result).FirstOrDefault(result => result is not null && result != NotStarted);
    }
}
