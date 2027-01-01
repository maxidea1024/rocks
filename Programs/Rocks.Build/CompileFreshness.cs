using System.Collections.Concurrent;

namespace Rocks.Build;

/// <summary>
/// 컴파일·PCH 액션(과 그 선행 액션)이 최신인지를 실행 전에 한꺼번에 판정한다(Docs/Design/BuildTargets 3.5절 BS1c). include 사전 검사가 다시
/// 컴파일할 소스만 보게 하고, 최신으로 판정한 액션은 실행 때 다시 묻지 않는다. 선행 액션이 최신이 아니면 그 산출물을 아직 모르므로 최신이
/// 아니라고 본다 — 실행 때 <see cref="Executor"/>가 다시 판정하므로 결과는 같다. 사용 예:
/// <code>
/// CompileFreshness freshness = CompileFreshness.Of(plan.Actions, toolchainKey, store, inputs, parallelism, cancellationToken);
/// if (freshness.IsCurrent(action)) { /* 실행하지 않는다 */ }
/// </code>
/// </summary>
internal sealed class CompileFreshness
{
    private readonly ConcurrentDictionary<string, Lazy<bool>> current = new(StringComparer.Ordinal);

    public static CompileFreshness Of(IReadOnlyList<NativeAction> actions, string toolchainKey, IncrementalStore store, BuildInputs inputs,
        int parallelism, CancellationToken cancellationToken)
    {
        var freshness = new CompileFreshness();
        var byId = actions.ToDictionary(action => action.Id, StringComparer.Ordinal);
        bool Judge(NativeAction action) => freshness.current.GetOrAdd(action.Id, _ => new(() =>
            action.Dependencies.All(id => Judge(byId[id])) && Matches(action, toolchainKey, store, inputs))).Value;
        Parallel.ForEach(actions.Where(action => action.Kind is "Compile" or "Pch"),
            new ParallelOptions { MaxDegreeOfParallelism = parallelism, CancellationToken = cancellationToken }, action => Judge(action));
        return freshness;
    }

    /// <summary>최신으로 판정한 액션인가다. 판정하지 않은 종류(archive·link 등)는 거짓이다.</summary>
    public bool IsCurrent(NativeAction action) => current.TryGetValue(action.Id, out Lazy<bool>? value) && value.Value;

    private static bool Matches(NativeAction action, string toolchainKey, IncrementalStore store, BuildInputs inputs)
    {
        try
        {
            return store.Judge(action, action.Keys(toolchainKey, inputs), inputs).Current;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // 실행 때 같은 오류가 그 액션의 결과로 나온다.
            return false;
        }
    }
}
