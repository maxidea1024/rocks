using System.Collections.Concurrent;
using System.Globalization;

namespace Rocks.Build;

/// <summary>빌드 하나가 공유 저장소를 쓴 결과다(Docs/Design/BuildReuse 3.5절).</summary>
public sealed class CompileStoreReport
{
    private int absent;

    private int dependencies;

    private int includes;

    private int damaged;

    private int published;

    private int refused;

    private int errors;

    private int verified;

    private int verifiedByModules;

    private long bytes;

    private long finding;

    private long publishing;

    private readonly ConcurrentDictionary<string, string> differences = new(StringComparer.Ordinal);

    private readonly ConcurrentDictionary<string, byte> restored = new(StringComparer.Ordinal);

    /// <summary>받아서 컴파일하지 않은 액션 수다.</summary>
    public int Restored => restored.Count;

    /// <summary>받아서 컴파일하지 않은 액션의 이름이다.</summary>
    public IReadOnlyList<string> RestoredActions => [.. restored.Keys.Order(StringComparer.Ordinal)];

    /// <summary>넣은 액션 수다.</summary>
    public int Published => published;

    /// <summary>object에 작업 사본의 경로가 들어 있어 넣지 않은 액션 수다.</summary>
    public int Refused => refused;

    /// <summary>파일을 읽거나 쓰지 못한 횟수다. 빌드는 실패하지 않는다.</summary>
    public int Errors => errors;

    /// <summary><see cref="CompileStoreMode.Verify"/>에서 견주어 같았던 액션 수다.</summary>
    public int Verified => verified;

    /// <summary><see cref="Verified"/> 가운데 모듈이 늘어도 다시 쓰는 판정(Docs/Design/BuildReuse 11장)으로만 찾은 것의 수다. 그 판정을 켜도 되는지는 이 수로 본다.</summary>
    public int VerifiedByModules => verifiedByModules;

    /// <summary><see cref="CompileStoreMode.Verify"/>에서 저장소의 출력과 달랐던 액션과 그 이유다. 비어 있어야 한다.</summary>
    public IReadOnlyDictionary<string, string> Differences => differences;

    internal int Absent => absent;

    internal int DependencyMisses => dependencies;

    internal int IncludeMisses => includes;

    internal int Damaged => damaged;

    internal void Restore(string id, long size)
    {
        restored[id] = 0;
        Interlocked.Add(ref bytes, size);
    }

    internal void Miss(CompileStoreMiss miss) => Interlocked.Increment(ref miss == CompileStoreMiss.Absent ? ref absent
        : ref miss == CompileStoreMiss.Dependency ? ref dependencies : ref includes);

    internal void Damage() => Interlocked.Increment(ref damaged);

    internal void Publish() => Interlocked.Increment(ref published);

    internal void Refuse() => Interlocked.Increment(ref refused);

    internal void Error() => Interlocked.Increment(ref errors);

    internal void Same(bool byModules)
    {
        Interlocked.Increment(ref verified);
        if (byModules)
        {
            Interlocked.Increment(ref verifiedByModules);
        }
    }

    internal void Differ(string id, string reason) => differences[id] = reason;

    /// <summary>저장소가 쓴 시간을 더한다. 나란히 한 일을 모두 더한 값이라 벽시계 시간보다 길다.</summary>
    /// <param name="published">빌드 끝에 넣은 시간이면 참, 도는 중에 찾고 받고 견준 시간이면 거짓이다.</param>
    internal void Spend(TimeSpan time, bool published) => Interlocked.Add(ref published ? ref publishing : ref finding, (long)time.TotalMilliseconds);

    /// <summary>한 줄 요약이다. 받은 것이 없어도 까닭을 센 수가 남는다.</summary>
    public string Summary(CompileStoreMode mode) => string.Create(CultureInfo.InvariantCulture,
        $"Compile store ({mode.ToString().ToLowerInvariant()}): restored={Restored} ({bytes / 1048576.0:0.0} MiB, {finding / 1000.0:0.0} s over all slots); " +
        $"missed={absent + dependencies + includes} (no entry {absent}, changed file {dependencies}, changed include {includes}); published={published} ({publishing / 1000.0:0.0} s over all threads)") +
        (refused == 0 ? "" : $"; not shared because they name this worktree={refused}") + (damaged == 0 ? "" : $"; damaged entries removed={damaged}") + (errors == 0 ? "" : $"; file errors={errors}") +
        (mode == CompileStoreMode.Verify ? $"; verified={verified} (module reuse only {verifiedByModules}); different={differences.Count}" : "");
}

/// <summary>받지 못한 까닭이다.</summary>
internal enum CompileStoreMiss
{
    /// <summary>같은 key의 항목이 없거나 그 출력이 지워졌다.</summary>
    Absent,

    /// <summary>항목은 있지만 연 파일의 내용이 다르다.</summary>
    Dependency,

    /// <summary>연 파일은 같지만 다른 파일이 대신 열릴 수 있다.</summary>
    Include
}
