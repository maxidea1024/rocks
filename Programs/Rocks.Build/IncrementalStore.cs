using System.Collections.Concurrent;
using System.Collections.Frozen;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.Build;

// 출력 하나의 기록이다: 내용 해시와, 그 해시를 잰 때의 (크기, 수정 시각, 파일 ID)다(Docs/Design/UnityBuildPch.ko.md 4.3절). FileId가 빈
// 문자열이면 파일 ID를 얻지 못했거나 정체를 믿을 수 없는 것이고, 그 출력은 검사 때 다시 해시한다. RecordedAt은 해시를 잰 때다(UTC ticks — 옛 기록은 0).
internal sealed record CachedOutput(string Hash, long Size, long ModifiedTicks, string FileId, long RecordedAt = 0);

// PreciseKey와 Includes는 새 include 판정의 값이다(Docs/Design/BuildReuse 10.5절). ModuleKey는 모듈이 늘어도 다시 쓰는 판정의 key다(11장). 옛 기록과 판정을 끈
// 빌드의 기록에는 없다.
internal sealed record CachedAction(string Key, Dictionary<string, CachedOutput> Outputs, string? PreciseKey = null, IncludeState? Includes = null,
    string? ModuleKey = null);

/// <summary>
/// 액션 하나의 증분 판정이다. Current면 실행하지 않는다. Avoidable은 헤더 이름 목록 때문에 다시 돌지만 새 include 판정으로는 다시 쓸 수 있을 때의 지난
/// 기록이다(실행한 뒤 견준다).
/// </summary>
internal readonly record struct ActionVerdict(bool Current, AvoidableRun? Avoidable = null);

/// <summary>다시 쓸 수 있던 액션의 지난 의존 기록과 include 상태다. ObjectHash는 모듈이 늘어도 다시 쓰는 판정이 본 것일 때의 지난 object다.</summary>
internal sealed record AvoidableRun(IReadOnlyList<DependencyEntry> Dependencies, IncludeState Includes, string? ObjectHash = null);

// native-cache.json의 형식이다. Format이 다르거나 읽지 못하면 전부 miss다(검증하지 않은 출력은 재사용하지 않는다).
// SavedAt은 저장한 때, BootedAt은 그때 PC를 켠 때다(UTC ticks — 옛 기록은 0). 전원이 끊긴 뒤 막 쓴 출력을 가리는 데 쓴다(4.7절).
internal sealed record CachedIndex(int Format, Dictionary<string, CachedAction> Actions, long SavedAt = 0, long BootedAt = 0);

/// <summary>
/// action의 증분 기록이다. hit는 두 단으로 판정한다(Docs/Design/UnityBuildPch.ko.md 4.1절).
/// <list type="number">
/// <item>선언 입력 key(<see cref="NativeAction.Key(string, BuildInputs)"/>)가 기록과 같고 모든 출력이 기록대로 있다. 출력은 (크기, 수정
/// 시각, 파일 ID)가 모두 기록과 같으면 기록된 해시를 믿고, 하나라도 다르면 내용을 다시 해시해 대조한다(4.3절 — 수십 MB의 PCH·실행
/// 파일을 무변경 빌드마다 다시 읽지 않는다. 시각만으로 hit를 판정하지 않는다).</item>
/// <item>의존 기록이 있는 action은 지난 실행에서 컴파일러가 연 파일의 내용 해시가 지금과 모두 같다. 하나라도 다르거나 없거나 기록이
/// 깨졌으면 miss다.</item>
/// </list>
/// include 결과가 그대로인지는 첫 단의 헤더 이름 목록이 보거나(Listing key), 새 판정이 본다(Precise key와 <see cref="IncludeCheck"/> —
/// Docs/Design/BuildReuse 10장).
/// </summary>
internal sealed class IncrementalStore
{
    // 2: 출력 기록에 (크기, 수정 시각, 파일 ID)를 더했고 compile action의 출력에 의존 기록이 들었다(key 구성도 2단으로 바뀌었다).
    private const int Format = 2;

    private readonly string path;
    private readonly ConcurrentDictionary<string, CachedAction> actions;

    // 이 빌드가 include 상태를 채운 옛 기록의 id다.
    // 값은 기록 전체를 옮겼는가다. 거짓이면 모듈의 상태만 더했다.
    private readonly ConcurrentDictionary<string, bool> migrations = new(StringComparer.Ordinal);

    // 파일에 있는 기록이다. 같으면 다시 쓰지 않는다(저장한 때만 다른 파일을 빌드마다 쓰지 않는다).
    private IReadOnlyDictionary<string, CachedAction> saved;

    public IncrementalStore(string output)
    {
        path = Path.Combine(output, "native-cache.json");
        Dictionary<string, CachedAction>? loaded = null;
        try
        {
            if (PathProbe.IsFile(path))
            {
                CachedIndex? index = JsonSerializer.Deserialize<CachedIndex>(File.ReadAllText(path));
                if (index is { Format: Format, Actions: not null } && index.Actions.Values.All(action => action?.Key is not null &&
                        action.Outputs is not null && action.Outputs.Values.All(output => output?.Hash is not null && output.FileId is not null)))
                {
                    loaded = Doubted(index.Actions, PowerLossCheck.Since(index.SavedAt, index.BootedAt));
                }
            }
        }
        catch (JsonException) { /* 손상되었거나 이전 형식인 index는 miss이며, 검증하지 않은 출력은 재사용하지 않는다. */ }

        actions = new(loaded ?? new Dictionary<string, CachedAction>(), StringComparer.Ordinal);
        saved = loaded ?? new Dictionary<string, CachedAction>();
    }

    // 전원이 끊겨 내용이 사라졌을 수 있는 출력의 파일 ID를 비운다. 그런 출력은 검사가 내용을 다시 해시해 대조한다.
    internal static Dictionary<string, CachedAction> Doubted(Dictionary<string, CachedAction> records, PowerLossCheck check)
    {
        bool Doubtful(CachedOutput output) => check.Doubts(output.RecordedAt);
        return records.ToDictionary(pair => pair.Key, pair => pair.Value.Outputs.Values.Any(Doubtful)
            ? pair.Value with { Outputs = pair.Value.Outputs.ToDictionary(output => output.Key, output => Doubtful(output.Value) ? output.Value with { FileId = "" } : output.Value) }
            : pair.Value, StringComparer.Ordinal);
    }

    /// <summary>inputs가 null이면(action 하나만 보는 시험) 메모 없이 파일을 직접 읽는다.</summary>
    public bool IsCurrent(NativeAction action, string key, BuildInputs? inputs = null) => Judge(action, new ActionKeys(key), inputs).Current;

    /// <summary>액션을 다시 돌려야 하는지 판정한다. inputs가 null이면 메모 없이 파일을 직접 읽는다.</summary>
    public ActionVerdict Judge(NativeAction action, ActionKeys keys, BuildInputs? inputs = null)
    {
        if (!actions.TryGetValue(action.Id, out var cached) || cached.Outputs.Count != action.Outputs.Count)
        {
            return default;
        }

        IncludeCheck? check = keys.Precise is null ? null : inputs?.Includes;
        bool listed = cached.Key == keys.Listing;
        bool precise = check is not null && cached.Includes is not null && cached.PreciseKey == keys.Precise;
        bool modules = check?.Modules is not null && cached.Includes?.Modules is not null && keys.Modules is not null && cached.ModuleKey == keys.Modules;
        if (!listed && !precise && !modules)
        {
            return default;
        }

        var verified = new Dictionary<string, CachedOutput>(StringComparer.Ordinal);
        bool refreshed = false;
        foreach (string output in action.Outputs)
        {
            if (!cached.Outputs.TryGetValue(output, out CachedOutput? record) || !PathProbe.IsFile(output))
            {
                return default;
            }

            bool identified = FileIdentity.TryGet(output, out FileIdentity identity);
            if (identified && record.FileId.Length != 0 && identity == new FileIdentity(record.Size, record.ModifiedTicks, record.FileId))
            {
                verified.Add(output, record);
                continue;
            }

            if (Fingerprints.ComputeFileHash(output) != record.Hash)
            {
                return default;
            }

            // 내용은 같고 메타데이터만 바뀌었다(복사·복원 등). 다음 검사가 다시 읽지 않게 기록을 고친다.
            verified.Add(output, identified ? new(record.Hash, identity.Size, identity.ModifiedTicks, identity.FileId, DateTime.UtcNow.Ticks) : record with { FileId = "" });
            refreshed = true;
        }

        IReadOnlyList<DependencyEntry>? dependencies = null;
        if (action.DependencyRecord is string dependencyRecord)
        {
            dependencies = DependencyRecord.Read(dependencyRecord);
            if (dependencies is null)
            {
                return default;
            }

            foreach (DependencyEntry dependency in dependencies)
            {
                // 정의 헤더가 달라졌으면 다른 두 key도 다르다. 모듈 판정은 그 내용을 key와 매크로의 값으로 본다.
                if (!DependencyCurrent(dependency, inputs) && !(modules && !listed && !precise && ModuleCheck.IsDefinitions(action, dependency.Path)))
                {
                    return default;
                }
            }
        }

        // 여기부터는 출력과 연 파일이 모두 기록대로다. include 결과만 남았다.
        string? difference = null;
        if (precise)
        {
            difference = check!.Difference(action, dependencies!, cached.Includes!);
            check.Report.Compare(action.Id);
        }

        bool reusable = modules && !precise && check!.Difference(action, dependencies!, cached.Includes!) is null &&
            check.ModuleDifference(action, dependencies!, cached.Includes!) is null;

        if (check is { Mode: NativeIncludeCheck.Shadow } && listed && difference is not null)
        {
            check.Report.Strict(action.Id, difference);
        }

        // 켠 빌드도 새 값이 없는 옛 기록은 이름 목록으로 본다.
        bool current = check is { Mode: NativeIncludeCheck.On } && cached.Includes is not null ? precise && difference is null : listed;
        if (!current && reusable)
        {
            if (check!.Modules!.Mode == NativeModuleReuse.Shadow)
            {
                return new(false, new(dependencies!, cached.Includes!, cached.Outputs[action.Outputs[0]].Hash));
            }

            check.Modules.Report.Reuse(action.Id);
            current = true;
        }

        if (!current)
        {
            return new(false, precise && difference is null ? new(dependencies!, cached.Includes!) : null);
        }

        // 옛 기록의 이전이다: 이름 목록까지 같으므로 지금 상태가 컴파일할 때의 상태다. 도는 중에 입력이 바뀐 빌드의 것은 버린다(ForgetMigrated).
        // 읽지 못해 알 수 없으면 옮기지 않는다. 다음 빌드가 다시 해 본다.
        IncludeState? taken = check is null ? null : cached.Includes is null ? check.Capture(action, dependencies!)
            : precise && cached.Includes.Modules is null ? check.WithModules(action, dependencies!, cached.Includes) : null;
        bool migrated = taken is not null && taken.Names != IncludeState.Unknown;
        if (refreshed || migrated)
        {
            // Key는 컴파일한 때의 값으로 둔다. 지금 값으로 고치면 새 판정이 틀렸을 때 shadow나 off로 되돌려도 낡은 출력이 남는다(10.5절).
            actions[action.Id] = cached with
            {
                Outputs = verified,
                PreciseKey = migrated ? keys.Precise : cached.PreciseKey,
                ModuleKey = migrated && taken!.Modules is not null ? keys.Modules : cached.ModuleKey,
                Includes = migrated ? taken : cached.Includes
            };
            if (migrated)
            {
                migrations[action.Id] = cached.Includes is null;
                if (cached.Includes is null)
                {
                    check!.Report.Adopt(action.Id);
                }
            }
        }

        foreach ((string output, CachedOutput record) in verified)
        {
            inputs?.RecordProduced(output, record.Hash);
        }

        return new(true);
    }

    // 의존 파일이 있고 내용이 기록과 같은가다. 빌드 시작 때 있던 파일이 빌드 중에 지워졌으면(입력 메모는 있다고 기억한다) 읽기가
    // FileNotFound·DirectoryNotFound로 끝난다 — 그때도 "현재 아님"(다시 실행)이다. 안정 검사가 그 변화를 따로 보고한다.
    private static bool DependencyCurrent(DependencyEntry dependency, BuildInputs? inputs)
    {
        try
        {
            return inputs is null
                ? PathProbe.IsFile(dependency.Path) && Fingerprints.FileHash(dependency.Path) == dependency.Hash
                : inputs.Exists(dependency.Path) && inputs.Content(dependency.Path) == dependency.Hash;
        }
        catch (Exception error) when (error is FileNotFoundException or DirectoryNotFoundException)
        {
            return false;
        }
    }

    public void Publish(NativeAction action, string key, BuildInputs? inputs = null) => Publish(action, new ActionKeys(key), inputs);

    /// <summary>
    /// 공유 저장소에서 받은 출력의 이름 목록 key 자리에 적는 값이다. 어느 key와도 같지 않으므로, 정밀 include 검증을 끄거나 견주기로 되돌린 빌드는 받은
    /// 것을 모두 다시 컴파일한다(Docs/Design/BuildReuse 3.5절).
    /// </summary>
    public const string RestoredKey = "restored";

    /// <summary>방금 게시한 출력을 적는다. <paramref name="includes"/>는 컴파일할 때의 include 상태다(새 판정을 쓰지 않으면 null).</summary>
    public void Publish(NativeAction action, ActionKeys keys, BuildInputs? inputs = null, IncludeState? includes = null)
    {
        var outputs = new Dictionary<string, CachedOutput>(StringComparer.Ordinal);
        foreach (string output in action.Outputs)
        {
            // 해시를 먼저 재고 그 뒤의 메타데이터를 적는다. 사이에 파일이 바뀌면 다음 검사에서 메타데이터가 같아도 해시는 낡은 값이지만,
            // 출력은 이 빌드의 잠금 아래에서 이 action만 쓴다.
            // 방금 쓴 파일이라 기억한 해시가 없고, 이 기록이 해시를 지니므로 FileHashCache에도 남기지 않는다.
            string hash = Fingerprints.ComputeFileHash(output);
            outputs.Add(output, FileIdentity.TryGet(output, out FileIdentity identity)
                ? new(hash, identity.Size, identity.ModifiedTicks, identity.FileId, DateTime.UtcNow.Ticks) : new(hash, 0, 0, ""));
            inputs?.RecordProduced(output, hash);
        }

        migrations.TryRemove(action.Id, out _);
        actions[action.Id] = new CachedAction(keys.Listing, outputs, includes is null ? null : keys.Precise, includes, includes?.Modules is null ? null : keys.Modules);
    }

    public void Forget(string id) => actions.TryRemove(id, out _);

    /// <summary>
    /// 이 빌드가 옛 기록에 채운 include 상태를 지운다. 이름 목록을 확인한 때와 상태를 읽은 때 사이에 파일이 바뀌었을 수 있는 빌드에서 부른다. 기록의
    /// 나머지는 그대로라 다음 빌드가 다시 옮긴다.
    /// </summary>
    public void ForgetMigrated()
    {
        foreach (string id in migrations.Keys)
        {
            if (migrations.TryRemove(id, out bool whole) && actions.TryGetValue(id, out CachedAction? record))
            {
                actions[id] = whole ? record with { PreciseKey = null, Includes = null, ModuleKey = null }
                    : record with { Includes = record.Includes! with { Modules = null }, ModuleKey = null };
            }
        }
    }

    /// <summary>이 계획에 없고 출력이 하나도 남지 않은 액션의 기록을 지운다(다시 쓸 수 없는 기록이 쌓이지 않게 한다).</summary>
    public void DropOrphans(IReadOnlySet<string> planned)
    {
        foreach ((string id, CachedAction record) in actions)
        {
            if (!planned.Contains(id) && !record.Outputs.Keys.Any(PathProbe.IsFile))
            {
                actions.TryRemove(id, out _);
            }
        }
    }

    /// <summary>지금까지의 기록을 떠 둔 것이다. 액션이 도는 중에 불러도 된다.</summary>
    public FrozenDictionary<string, CachedAction> Snapshot() => actions.ToFrozenDictionary(StringComparer.Ordinal);

    /// <summary>이 액션의 지금 기록이 떠 둔 그 기록인가다(그 뒤에 다시 돌았으면 거짓이다).</summary>
    public bool Holds(string id, CachedAction record) => actions.TryGetValue(id, out CachedAction? current) && ReferenceEquals(current, record);

    public void Save() => Save(Snapshot());

    /// <summary>
    /// 떠 둔 기록만 파일에 쓴다(<see cref="RecordCheckpoints"/> — 그 뒤에 끝난 액션은 아직 확인되지 않았다). 파일에 있는 기록과 같으면 쓰지 않는다.
    /// </summary>
    public void Save(IReadOnlyDictionary<string, CachedAction> records)
    {
        if (PathProbe.IsFile(path) && saved.Count == records.Count &&
            records.All(pair => saved.TryGetValue(pair.Key, out CachedAction? kept) && ReferenceEquals(kept, pair.Value)))
        {
            return;
        }

        var index = new CachedIndex(Format, records.OrderBy(pair => pair.Key, StringComparer.Ordinal).ToDictionary(pair => pair.Key, pair => pair.Value), DateTime.UtcNow.Ticks,
            PowerLossCheck.BootTime);
        AtomicFile.WriteDurably(path, stream => JsonSerializer.Serialize(stream, index, new JsonSerializerOptions { WriteIndented = true }));
        saved = records;
    }
}

internal static class AtomicFiles
{
    // 같은 디렉터리에서 replace한다. 실패한 compiler의 임시 출력은 이 경로에 도달하지 않는다.
    public static void Write(string path, string content) => Write(path, Text(content), (_, action) => action());

    // 다른 프로그램이 흔히 읽는 파일에 쓴다: 공유 위반이면 정해진 횟수로 짧게 다시 시도한다(SharingRetry). wait는 시험이 바꾼다.
    public static void WriteShared(string path, string content, Action<TimeSpan>? wait = null) => WriteShared(path, Text(content), wait);

    public static void WriteShared(string path, Utf8Content content, Action<TimeSpan>? wait = null) =>
        Write(path, content, (file, action) => SharingRetry.Run(file, action, wait ?? Thread.Sleep));

    private static Utf8Content Text(string content)
    {
        var text = new Utf8Content();
        text.Append(content);
        return text;
    }

    // access는 path를 열거나 바꾸는 일을 감싼다. 임시 파일은 한 번만 쓴다.
    private static void Write(string path, Utf8Content content, Action<string, Action> access)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        bool same = false;
        access(path, () => same = content.EqualsFile(path));
        if (same)
        {
            return;
        }

        string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.Read))
            {
                content.WriteTo(stream);
            }

            access(path, () => FileReplace.Move(temporary, path));
        }
        finally
        {
            if (PathProbe.IsFile(temporary))
            {
                File.Delete(temporary);
            }
        }
    }
}

internal static class Fingerprints
{
    // 파일 정체가 같으면 기억한 해시를 쓴다(FileHashCache.BuildInputs — 출력 판정과 같은 기준). 파일 ID를 얻지 못하면 기억하지 않는다. 메타 stage의 파일은
    // 다음 빌드에 다시 나오지 않는 경로라 이 프로세스에서만 기억한다.
    public static string FileHash(string path)
    {
        string full = DirectoryPath.Full(path);
        FileHashCache cache = full.Contains(Path.DirectorySeparatorChar + FileHashCache.MetadataStage + Path.DirectorySeparatorChar, StringComparison.Ordinal)
            ? FileHashCache.Temporaries : FileHashCache.BuildInputs;
        return Stamp(full) is FileStamp stamp ? cache.Get(full, stamp, ComputeFileHash, Stamp) : ComputeFileHash(full);
    }

    // 빌드 입력의 파일 정체(크기·수정 시각·파일 ID)다. 파일 ID를 얻지 못하면 null이다.
    internal static FileStamp? Stamp(string path) =>
        FileIdentity.TryGet(path, out FileIdentity identity) && identity.FileId.Length != 0 ? new FileStamp(identity.Size, identity.ModifiedTicks, identity.FileId) : null;

    // 파일 시각은 시스템 시계보다 성기게 간다(Windows 약 16ms).
    private static readonly TimeSpan ClockStep = TimeSpan.FromMilliseconds(50);

    /// <summary>
    /// 파일이나 폴더가 <paramref name="moment"/>(UTC) 뒤에 쓰였는가다(수정 시각). 지금보다 뒤인 시각은 옮겨 온 파일의 것이라 세지 않는다. 없으면 참이다.
    /// </summary>
    internal static bool WrittenSince(string path, DateTime moment)
    {
        DateTime written = File.GetLastWriteTimeUtc(path);
        return (written >= moment - ClockStep && written <= DateTime.UtcNow + ClockStep) || (!PathProbe.IsFile(path) && !PathProbe.IsDirectory(path));
    }

    /// <summary>
    /// <paramref name="moment"/>(UTC) 전에 쓰인 파일을, 돌아온 뒤의 시각으로 물은 <see cref="WrittenSince"/>가 거짓으로 답하게 될 때까지 기다린다.
    /// 기다리지 않으면 저장하자마자 시작한 빌드에서 그 파일을 읽은 액션이 "도는 동안 바뀌었다"며 실패한다. 이미 지났으면(실제 타깃의 빌드는
    /// 계획에만 몇 초가 든다) 바로 돌아온다.
    /// </summary>
    internal static async Task WaitPastClockStepAsync(DateTime moment, CancellationToken cancellationToken)
    {
        // 기다리는 동안 시계가 뒤로 가면 남은 시간이 처음보다 길어진다. 그때는 더 기다리지 않는다.
        for (TimeSpan left = moment + ClockStep - DateTime.UtcNow; left >= TimeSpan.Zero && left <= ClockStep; left = moment + ClockStep - DateTime.UtcNow)
        {
            await Task.Delay(left + TimeSpan.FromMilliseconds(1), cancellationToken);
        }
    }

    /// <summary>기억한 값을 쓰지 않고 파일을 읽는다.</summary>
    internal static string ComputeFileHash(string path)
    {
        using var stream = File.OpenRead(path);
        return Convert.ToHexStringLower(SHA256.HashData(stream));
    }

    public static string Strings(IEnumerable<string> inputs)
    {
        using var digest = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        foreach (string input in inputs)
        {
            byte[] bytes = Encoding.UTF8.GetBytes(input);
            digest.AppendData(BitConverter.GetBytes(bytes.Length));
            digest.AppendData(bytes);
        }

        return Convert.ToHexStringLower(digest.GetHashAndReset());
    }

    // .c도 포함한다: 외부 C 라이브러리는 다른 .c를 include해 한 번역 단위로 빌드할 수 있다
    // (예: LZ4의 lz4hc.c가 lz4.c를 포함). include된 .c가 바뀌면 그 번역 단위를 다시 컴파일해야 한다.
    // .isph는 ISPC include 파일이다(Docs/Design/BuildTargets 3.12절 BD48 — 원본 디렉터리에 새로 생긴 같은 이름 .isph를 놓치지 않는다).
    internal static readonly HashSet<string> HeaderExtensions = new(StringComparer.OrdinalIgnoreCase)
        { ".h", ".hh", ".hpp", ".hxx", ".inl", ".inc", ".ipp", ".tpp", ".c", ".isph" };

    /// <summary>
    /// root 아래 파일을 결정적 순서로 연다. headersOnly 열거(include 디렉터리 inventory — 액션 key·InputSnapshot·도구 빌드 ID가
    /// 같은 열거를 쓴다)는 header 확장자 파일만 내고, 다음 하위 디렉터리를 더 뺀다: 점으로 시작하는 디렉터리(.claude·.vs·.idea·
    /// .native-tmp), .git(파일 또는 디렉터리 — worktree의 .git은 파일이다)을 가진 하위 디렉터리(중첩 작업 사본 — 경로마다 한 번
    /// 빌드 출력에 알린다), .native-build.lock·.rocks-invocation.lock을 가진 디렉터리(깊이와 무관한 모든 Rocks 출력). 열거 루트
    /// 자신은 빼지 않는다(out 아래를 직접 선언한
    /// Generated 같은 루트 포함). headersOnly가 아니면(DeclaredInputs·Toolchain) .git만 뺀다.
    /// </summary>
    /// <param name="tree">폴더 목록의 기억이다(<see cref="ReadAhead"/>). 없으면 폴더마다 지금 읽는다.</param>
    public static IEnumerable<string> TreeFiles(string root, bool headersOnly, string? exclude = null, string? buildRoot = null, SourceTreeSnapshot? tree = null)
    {
        tree ??= new();
        var pending = new Stack<(string Directory, bool Link)>();
        var visited = new HashSet<string>(NativeToolchains.PathComparer);
        pending.Push((DirectoryPath.Full(root), true));
        while (pending.Count != 0)
        {
            (string directory, bool link) = pending.Pop();
            string identity = (link ? new DirectoryInfo(directory).ResolveLinkTarget(true)?.FullName : null) ?? directory;
            // root include가 out의 병렬 action 임시 폴더까지 탐색하면 생성/삭제와 경합한다.
            // Generated/SDK include처럼 out 내부를 직접 선언한 root는 독립 입력으로 검사한다.
            if (!visited.Add(identity) ||
                (exclude != null && !IsUnder(root, exclude) && IsUnder(directory, exclude)) ||
                (headersOnly && buildRoot != null && !IsUnder(root, Path.Combine(buildRoot, "out")) &&
                    IsUnder(directory, Path.Combine(buildRoot, "out"))))
            {
                continue;
            }

            SourceDirectory listing = tree.Directory(directory) ?? throw new DirectoryNotFoundException($"Could not find a part of the path '{directory}'.");
            foreach (string file in listing.Files.Select(name => Path.Join(directory, name)).Order(StringComparer.Ordinal))
            {
                if (!headersOnly || HeaderExtensions.Contains(Path.GetExtension(file)))
                {
                    yield return DirectoryPath.Full(file);
                }
            }

            foreach ((string child, string name, bool childLink) in listing.Directories.Select(entry => (Path.Join(directory, entry.Name), entry.Name, entry.Link))
                .OrderByDescending(entry => entry.Item1, StringComparer.Ordinal))
            {
                if (!ExcludedChild(child, name, headersOnly, tree))
                {
                    pending.Push((child, childLink));
                }
            }
        }
    }

    /// <summary>
    /// roots 아래의 폴더 목록을 여러 개씩 함께 읽어 둔다. 폴더를 여는 것은 CPU가 아니라 기다림이라(백신이 바쁜 PC에서 하나에 수 ms), <see cref="TreeFiles"/>가
    /// 하나씩 열면 큰 타깃의 입력 확인이 1분 넘게 걸린다. 결과는 TreeFiles에 넘긴다. 읽지 못한 폴더는 두고, TreeFiles가 그 오류를 낸다.
    /// </summary>
    internal static SourceTreeSnapshot ReadAhead(IEnumerable<string> roots, bool headersOnly, string? exclude, string? buildRoot, CancellationToken cancellationToken = default)
    {
        var tree = new SourceTreeSnapshot();
        string[] starts = [.. roots.Select(DirectoryPath.Full).Distinct(NativeToolchains.PathComparer)];
        HashSet<string> started = starts.ToHashSet(NativeToolchains.PathComparer);
        HashSet<string> skipped = new[] { exclude, headersOnly && buildRoot is not null ? Path.Combine(buildRoot, "out") : null }.OfType<string>().Select(DirectoryPath.Full)
            .ToHashSet(NativeToolchains.PathComparer);
        tree.ReadAhead(starts, (directory, listing, child) =>
        {
            cancellationToken.ThrowIfCancellationRequested();
            return child != ".git" && !(headersOnly && (child.StartsWith('.') || (!started.Contains(directory) && IsOtherOutput(listing)))) &&
                !skipped.Contains(Path.Join(directory, child));
        });
        return tree;
    }

    // Rocks 출력 표지는 네이티브 엔진 잠금(.native-build.lock)과 CLI 호출 잠금(.rocks-invocation.lock) 둘이다.
    private static bool IsOtherOutput(SourceDirectory listing) => listing.HasFile(".native-build.lock") || listing.HasFile(".rocks-invocation.lock");

    private static bool ExcludedChild(string child, string name, bool headersOnly, SourceTreeSnapshot tree)
    {
        if (name == ".git")
        {
            return true;
        }

        if (!headersOnly)
        {
            return false;
        }
        // 실측: .claude/worktrees 아래 헤더가 FoundationTests 액션 key에 들어가 다른 작업 사본의 편집이 이 빌드를 깨뜨렸다.
        if (name.StartsWith('.'))
        {
            return true;
        }

        // 목록을 읽은 뒤 사라진 폴더는 빼지 않는다. 들어갈 때 오류가 난다.
        if (tree.Directory(child) is not SourceDirectory inside)
        {
            return false;
        }

        if (IsOtherOutput(inside))
        {
            return true;
        }

        if (!inside.HasFile(".git") && !inside.HasDirectory(".git"))
        {
            return false;
        }

        ReportNestedWorkingCopy(child);
        return true;
    }

    private static readonly HashSet<string> ReportedWorkingCopies = new(NativeToolchains.PathComparer);

    // include inventory에서 중첩 작업 사본을 뺄 때 경로마다 프로세스에서 한 번 빌드 출력에 알린다(그 안의 헤더 편집이 이 빌드를
    // 다시 실행하지 않는 이유를 사용자가 알 수 있게).
    private static void ReportNestedWorkingCopy(string directory)
    {
        lock (ReportedWorkingCopies)
        {
            if (!ReportedWorkingCopies.Add(DirectoryPath.Full(directory)))
            {
                return;
            }
        }

        Console.WriteLine($"Build inputs: skipped nested working copy {directory} (has .git) in the include directory inventory.");
    }

    // path가 root 자신이거나 그 아래인지다. 드라이브 루트(W:\)도 root가 될 수 있다(DirectoryPath).
    public static bool IsUnder(string path, string root) => DirectoryPath.IsAtOrUnder(path, root);

    // memo가 있으면 디렉터리 열거와 원본 byte digest를 그 메모에서 가져온다(BuildInfo Prepare가 읽은 값 — 첫 InputSnapshot).
    // skip이 참인 파일은 열거 결과에서 뺀다(<out>/BuildInfo — Prepare만 잠금 아래에서 쓰는 생성 파일).
    public static string Paths(IEnumerable<string> paths, bool headersOnly = false, string? exclude = null, string? buildRoot = null,
        FileDigests? memo = null, Func<string, bool>? skip = null, CancellationToken cancellationToken = default)
    {
        var files = new SortedSet<string>(NativeToolchains.PathComparer);
        var tokens = new List<string>();
        string[] distinct = [.. paths.Distinct(NativeToolchains.PathComparer)];
        SourceTreeSnapshot? tree = null;
        foreach (string path in distinct)
        {
            cancellationToken.ThrowIfCancellationRequested();
            tokens.Add(path);
            if (PathProbe.IsFile(path))
            {
                files.Add(path);
            }
            else if (PathProbe.IsDirectory(path))
            {
                // 첫 폴더를 만나면 남은 폴더까지 함께 읽는다.
                tree ??= memo is null ? ReadAhead(distinct.Where(PathProbe.IsDirectory), headersOnly, exclude, buildRoot, cancellationToken) : null;
                foreach (string file in memo?.Tree(path, headersOnly, exclude, buildRoot) ?? TreeFiles(path, headersOnly, exclude, buildRoot, tree))
                {
                    if (skip is null || !skip(file))
                    {
                        files.Add(file);
                    }
                }
            }
            else
            {
                throw new FileNotFoundException($"Declared build input does not exist: {path}", path);
            }
        }

        string[] ordered = [.. files];
        var hashes = new string[ordered.Length];
        memo?.Load(ordered);
        if (memo is null)
        {
            ParallelReads.For(ordered.Length, index =>
            {
                cancellationToken.ThrowIfCancellationRequested();
                hashes[index] = FileHash(ordered[index]);
            });
        }

        for (int index = 0; index < ordered.Length; ++index)
        {
            tokens.Add(ordered[index]);
            tokens.Add(memo?.Raw(ordered[index]) ?? hashes[index]);
        }

        return Strings(tokens);
    }

    public static string Toolchain(NativeToolchain toolchain)
    {
        var files = new List<string> { toolchain.CompilerPath, toolchain.ArchiverPath };
        if (toolchain.LinkerPath != null)
        {
            files.Add(toolchain.LinkerPath);
        }

        files.AddRange(toolchain.FingerprintPaths);
        files.AddRange(toolchain.RuntimeFiles);
        // 환경은 대상의 Keyed 변수만 정규 철자·ordinal 순으로 넣는다. PATH·TEMP 같은 Runtime 변수와 허용 목록 밖 변수(실행마다
        // 바뀌는 DOTNET_CLI_TELEMETRY_SESSIONID 등)는 key가 아니다 — 도구는 절대 경로와 내용 해시로 이미 key에 있다.
        return Strings(new[] { "rocks-native-v2", toolchain.Identity, toolchain.Platform.ToString(), Paths(files) }
            .Concat(KeyedEnvironment(toolchain).Select(pair => pair.Key + "=" + pair.Value)));
    }

    // 대상 플랫폼의 Keyed 변수(NativeEnvironment) 중 toolchain 환경에 있는 것을 (정규 철자, 값)의 ordinal 순으로 돌려준다.
    internal static IEnumerable<KeyValuePair<string, string?>> KeyedEnvironment(NativeToolchain toolchain)
    {
        IReadOnlyList<string> keyed = toolchain.Platform switch
        {
            NativePlatform.Windows => NativeEnvironment.WindowsKeyedVariables,
            NativePlatform.MacOS or NativePlatform.IOS => NativeEnvironment.MacKeyedVariables,
            _ => NativeEnvironment.AndroidKeyedVariables
        };
        StringComparison comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
        foreach (string name in keyed.Order(StringComparer.Ordinal))
        {
            KeyValuePair<string, string?> match = toolchain.Environment.FirstOrDefault(pair => string.Equals(pair.Key, name, comparison));
            if (match.Key is not null)
            {
                yield return new(name, match.Value);
            }
        }
    }
}
