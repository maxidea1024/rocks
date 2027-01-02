using System.Collections.Concurrent;
using System.Globalization;

namespace Rocks.Build;

/// <summary>모듈이 늘어도 다시 쓰는 판정(Docs/Design/BuildReuse 11장)의 빌드 하나의 결과다.</summary>
public sealed class ModuleReuseReport
{
    private readonly ConcurrentDictionary<string, bool> reused = new(StringComparer.Ordinal);

    private readonly ConcurrentDictionary<string, long> confirmed = new(StringComparer.Ordinal);

    private readonly ConcurrentDictionary<string, string> differences = new(StringComparer.Ordinal);

    /// <summary>이 판정으로 컴파일하지 않은 액션의 수다.</summary>
    public int Reused => reused.Count;

    /// <summary>다시 쓸 수 있다고 본 액션 가운데, 다시 컴파일해 보니 object가 같던 것의 수다.</summary>
    public int Avoidable => confirmed.Count;

    /// <summary>다시 쓸 수 있다고 보았지만 다시 컴파일하니 object가 다르거나 실패한 액션과 그 이유다. 비어 있어야 한다.</summary>
    public IReadOnlyDictionary<string, string> Differences => differences;

    internal void Reuse(string id) => reused[id] = true;

    internal void Confirm(string id, long milliseconds) => confirmed[id] = milliseconds;

    internal void Differ(string id, string what) => differences[id] = what;

    internal string Summary(NativeModuleReuse mode) => string.Create(CultureInfo.InvariantCulture,
        $"Module reuse ({mode.ToString().ToLowerInvariant()}): reused={Reused}; avoidable={Avoidable} ({confirmed.Values.Sum() / 1000.0:F1} s of compiling); wrong={differences.Count}");
}
