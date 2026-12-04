using System.Collections.Concurrent;
using System.Text.Json;

namespace Rocks.Tooling.Common;

/// <summary>파일 정체(크기·수정 시각·파일 ID — 파일 ID를 모르면 빈 문자열)다. <see cref="FileHashCache"/>의 key다.</summary>
public readonly record struct FileStamp(long Size, long ModifiedTicks, string FileId);

/// <summary>
/// 파일 내용 해시를 파일 정체(<see cref="FileStamp"/>)로 기억한다(Docs/Design/ReflectionHeaderParser.ko.md HP7c — no-op 빌드에서 툴체인 실행 파일·입력 헤더·
/// 소스 스냅샷을 빌드마다 몇 번씩 다시 해시하던 비용). 정체가 같으면 내용도 같다고 본다 — 빌드 출력 판정(IncrementalStore)과 같은 기준이다.
/// <list type="bullet">
/// <item>인스턴스마다 따로 기억한다: <see cref="BuildInputs"/>(빌드 입력 — 크기·수정 시각·파일 ID), <see cref="SourceSnapshots"/>(빌드 증거의 소스 스냅샷 — 디렉터리
/// 열거가 주는 크기·수정 시각). 정체 기준이 달라 섞지 않는다.</item>
/// <item>해시한 뒤 정체가 바뀌었으면(쓰는 중인 파일) 기억하지 않는다.</item>
/// <item><see cref="Attach"/>가 정한 파일에 빌드 사이로 남긴다(<see cref="Save"/> — 같은 파일을 쓰는 다른 프로세스의 항목과 합친다). 붙이지 않으면 프로세스
/// 안에서만 기억한다. 저장 파일을 읽지 못하면 알리고 새로 만든다(항목마다 정체로 다시 확인하므로 잃는 것은 다시 해시하는 시간뿐이다).</item>
/// </list>
/// 사용 예: <c>string hash = FileHashCache.BuildInputs.Get(path, stamp, ComputeSha256, Restamp);</c>
/// </summary>
public sealed class FileHashCache
{
    private const int Format = 2;

    private readonly ConcurrentDictionary<string, Entry> entries = new(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);

    private readonly Lock gate = new();

    private string? storePath;

    /// <summary>빌드 입력(툴체인 파일·소스·헤더·생성물)의 해시다.</summary>
    public static FileHashCache BuildInputs { get; } = new();

    /// <summary>빌드 증거 소스 스냅샷의 해시다.</summary>
    public static FileHashCache SourceSnapshots { get; } = new();

    /// <summary>
    /// path(전체 경로)의 내용 해시다. stamp가 기억한 정체와 같으면 기억한 값이고, 아니면 compute로 계산한 뒤 restamp(다시 잰 정체 — 못 재면 null)가 stamp와
    /// 같을 때만 기억한다.
    /// </summary>
    public string Get(string path, FileStamp stamp, Func<string, string> compute, Func<string, FileStamp?> restamp)
    {
        if (entries.TryGetValue(path, out Entry? entry) && entry.Stamp == stamp)
        {
            return entry.Hash;
        }

        string hash = compute(path);
        if (restamp(path) == stamp)
        {
            entries[path] = new Entry(hash, null, stamp);
        }

        return hash;
    }

    /// <summary>path의 원본 해시와 줄 끝 정규화 해시다(빌드 정보 매니페스트). 정규화 해시를 기억하고 있을 때만 기억한 값을 쓴다.</summary>
    public (string Raw, string Normalized) GetDigests(string path, FileStamp stamp, Func<string, (string Raw, string Normalized)> compute,
        Func<string, FileStamp?> restamp)
    {
        if (entries.TryGetValue(path, out Entry? entry) && entry.Stamp == stamp && entry.Normalized is string normalized)
        {
            return (entry.Hash, normalized);
        }

        (string Raw, string Normalized) digests = compute(path);
        if (restamp(path) == stamp)
        {
            entries[path] = new Entry(digests.Raw, digests.Normalized, stamp);
        }

        return digests;
    }

    /// <summary>빌드 사이에 남길 저장 파일을 정하고(처음 한 번) 읽는다.</summary>
    public void Attach(string path)
    {
        lock (gate)
        {
            if (storePath is not null)
            {
                return;
            }

            storePath = Path.GetFullPath(path);
            foreach ((string file, Entry entry) in Read(storePath))
            {
                entries.TryAdd(file, entry);
            }
        }
    }

    /// <summary>기억한 해시를 저장 파일에 쓴다(붙이지 않았으면 아무것도 하지 않는다). 다른 프로세스가 그사이 쓴 항목과 합친다.</summary>
    public void Save()
    {
        lock (gate)
        {
            if (storePath is null)
            {
                return;
            }

            var merged = new SortedDictionary<string, Entry>(Read(storePath), StringComparer.Ordinal);
            foreach ((string file, Entry entry) in entries)
            {
                merged[file] = entry;
            }

            Directory.CreateDirectory(Path.GetDirectoryName(storePath)!);
            AtomicFile.WriteIfChanged(storePath, JsonSerializer.SerializeToUtf8Bytes(new Store(Format, merged)));
        }
    }

    private static Dictionary<string, Entry> Read(string path)
    {
        try
        {
            Store? store = File.Exists(path) ? JsonSerializer.Deserialize<Store>(File.ReadAllBytes(path)) : null;
            return store is { Format: Format, Entries: not null } ? new Dictionary<string, Entry>(store.Entries, StringComparer.Ordinal) : [];
        }
        catch (Exception error) when (error is JsonException or IOException or UnauthorizedAccessException)
        {
            // 캐시라 결과는 그대로다(항목마다 정체로 다시 확인한다). 다시 해시하는 시간만 든다는 것을 알린다.
            Console.Error.WriteLine($"note: file hash cache {path} is unreadable ({error.Message}); it is rebuilt.");
            return [];
        }
    }

    // Normalized는 줄 끝 정규화 해시다(GetDigests가 계산했을 때만 — 없으면 null).
    private sealed record Entry(string Hash, string? Normalized, FileStamp Stamp);

    private sealed record Store(int Format, IDictionary<string, Entry> Entries);
}
