using System.Collections.Concurrent;
using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace Rocks.Tooling.Common;

/// <summary>파일 정체다. <see cref="FileHashCache"/>의 key다.</summary>
/// <param name="Size">크기(byte)다.</param>
/// <param name="ModifiedTicks">수정 시각이다.</param>
/// <param name="FileId">파일 ID다. 모르면 빈 문자열이다.</param>
/// <param name="ChangedTicks">
/// 바뀐 시각(Windows의 ChangeTime, 그 밖의 ctime)이다. 수정 시각과 달리 프로그램이 되돌리지 않으므로, 수정 시각을 그대로 두고 내용만 바꾼 파일을 가린다. 모르면 0이다.
/// </param>
public readonly record struct FileStamp(long Size, long ModifiedTicks, string FileId, long ChangedTicks = 0);

/// <summary>
/// 파일 내용 해시를 파일 정체(<see cref="FileStamp"/>)로 기억한다(Docs/Design/ReflectionHeaderParser.ko.md HP7c — no-op 빌드에서 툴체인 실행 파일·입력 헤더·
/// 소스 스냅샷을 빌드마다 몇 번씩 다시 해시하던 비용). 정체가 같으면 내용도 같다고 본다.
/// <list type="bullet">
/// <item>인스턴스마다 따로 기억한다: <see cref="BuildInputs"/>(빌드 입력 — 크기·수정 시각·파일 ID·바뀐 시각), <see cref="SourceSnapshots"/>(빌드 증거의 소스 스냅샷 — 디렉터리
/// 열거가 주는 크기·수정 시각), <see cref="HeaderMarks"/>(헤더의 표지),
/// <see cref="SourceMarks"/>(소스의 첫 #include 앞의 정의). 정체 기준이 달라 섞지 않는다.</item>
/// <item>해시한 뒤 정체가 바뀌었으면(쓰는 중인 파일) 기억하지 않는다.</item>
/// <item>방금 쓴 파일도 기억하지 않는다. 파일 시각은 시계의 눈금마다 바뀌므로, 같은 눈금 안에 같은 크기로 다시 쓰면 정체가 그대로다.</item>
/// <item><see cref="Attach"/>가 정한 파일에 빌드 사이로 남긴다(Docs/Design/UnityBuildPch.ko.md 4.8절). 도는 중의 <see cref="Share"/>와 끝의 <see cref="Save"/>가
/// 쓰고, 같은 파일을 쓰는 다른 프로세스의 항목과 합친다. 붙이지 않으면 프로세스 안에서만 기억한다. 저장 파일이 깨졌으면 알리고 새로 만든다(잃는 것은
/// 다시 해시하는 시간뿐이다).</item>
/// </list>
/// 사용 예: <c>string hash = FileHashCache.BuildInputs.Get(path, stamp, ComputeSha256, Restamp);</c>
/// </summary>
public sealed class FileHashCache
{
    /// <summary>메타 단계가 실행마다 새 하위 폴더를 만들어 쓰는, 빌드 출력 아래의 폴더 이름이다. 그 파일은 <see cref="Temporaries"/>에 기억한다.</summary>
    public const string MetadataStage = ".metadata-stage";

    // 3: 첫 줄에 나머지의 SHA-256을 적고 저장한 때를 함께 적는다. 첫 줄이 없는 2도 읽는다.
    private const int Format = 3;

    private const int OldFormat = 2;

    // 옛 형식에서 옮기지 않는 폴더다. 네이티브 출력의 해시는 이제 넣지 않고, 메타 stage는 실행마다 이름이 새로워 다시 맞을 일이 없다.
    private static readonly string[] DroppedFolders = ["obj", "HeaderChecks", MetadataStage];

    // 새로 해시한 파일이 이보다 적으면 도는 중에는 저장하지 않는다. 수십 MB를 다시 쓰는 시간이 더 든다.
    private const int WorthSharing = 1000;

    // 수정한 지 이보다 짧은 파일은 기억하지 않는다. 파일 시각의 눈금(Windows 15.6 ms, ext4 10 ms)보다 넉넉하다.
    private static readonly TimeSpan FreshFile = TimeSpan.FromMilliseconds(100);

    // Windows의 빌드 입력은 수정 시각을 1601년부터 센다(FILETIME). 다른 정체는 DateTime의 tick이라 이 값보다 작을 수 없다.
    private static readonly long FileTimeEpoch = DateTime.FromFileTimeUtc(0).Ticks;

    private static readonly TimeSpan ShareWait = TimeSpan.FromSeconds(5);

    private static readonly TimeSpan SaveWait = TimeSpan.FromSeconds(30);

    private readonly ConcurrentDictionary<string, Entry> entries = new(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);

    // 이 프로세스가 더했고 아직 저장하지 않은 항목이다.
    private readonly ConcurrentDictionary<string, Entry> unsaved = new(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);

    private readonly Lock gate = new();

    private string? storePath;

    // 마지막으로 읽거나 쓴 저장 파일의 (크기, 수정 시각)이다. 같으면 다시 읽지 않는다.
    private (long Size, DateTime Modified)? known;

    /// <summary>빌드 입력(툴체인 파일·소스·헤더·생성물)의 해시다.</summary>
    public static FileHashCache BuildInputs { get; } = new();

    /// <summary>빌드 증거 소스 스냅샷의 해시다.</summary>
    public static FileHashCache SourceSnapshots { get; } = new();

    /// <summary>
    /// 헤더에 있는 리플렉션 표지의 종류다(<c>ReflectionHeaderScan</c> — Docs/Design/BuildReuse 9.15절). 해시 대신 판정 결과를 담고, 정체에는 판정한 도구도 넣는다.
    /// </summary>
    public static FileHashCache HeaderMarks { get; } = new();

    /// <summary>C++ 소스가 첫 <c>#include</c> 앞에서 매크로를 정의하는지다(Docs/Design/BuildReuse 9.17절). 담는 방식은 <see cref="HeaderMarks"/>와 같다.</summary>
    public static FileHashCache SourceMarks { get; } = new();

    /// <summary>이 프로세스만 다시 읽는 파일(실행마다 새 폴더에 쓰는 메타 stage)의 해시다. 저장하지 않는다.</summary>
    public static FileHashCache Temporaries { get; } = new();

    /// <summary>
    /// path(전체 경로)의 내용 해시다. stamp가 기억한 정체와 같으면 기억한 값이고, 아니면 compute로 계산한 뒤 restamp(다시 잰 정체 — 못 재면 null)가 stamp와
    /// 같을 때만 기억한다. 방금 쓴 파일은 기억하지 않는다.
    /// </summary>
    public string Get(string path, FileStamp stamp, Func<string, string> compute, Func<string, FileStamp?> restamp)
    {
        if (entries.TryGetValue(path, out Entry? entry) && entry.Stamp == stamp)
        {
            return entry.Hash;
        }

        bool settled = IsSettled(stamp);
        string hash = compute(path);
        if (settled && restamp(path) == stamp)
        {
            Remember(path, new Entry(hash, null, stamp, DateTime.UtcNow.Ticks));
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

        bool settled = IsSettled(stamp);
        (string Raw, string Normalized) digests = compute(path);
        if (settled && restamp(path) == stamp)
        {
            Remember(path, new Entry(digests.Raw, digests.Normalized, stamp, DateTime.UtcNow.Ticks));
        }

        return digests;
    }

    /// <summary>빌드 사이에 남길 저장 파일을 정하고(처음 한 번) 읽는다.</summary>
    public void Attach(string path)
    {
        lock (gate)
        {
            if (storePath is null)
            {
                storePath = Path.GetFullPath(path);
                TryLoad(storePath);
            }
        }
    }

    /// <summary>다른 빌드가 그사이 저장했으면 그 항목을 받는다. 파일을 많이 읽는 단계 앞에서 부른다.</summary>
    public void Refresh()
    {
        lock (gate)
        {
            if (storePath is not null)
            {
                TryLoad(storePath);
            }
        }
    }

    /// <summary>도는 중의 저장이다. 새로 해시한 파일이 많을 때만 쓴다. 다른 빌드가 저장하는 중이라 못 쓰면 다음 저장이 함께 쓴다.</summary>
    public void Share()
    {
        if (unsaved.Count >= WorthSharing)
        {
            Write(ShareWait);
        }
    }

    /// <summary>기억한 해시를 저장 파일에 쓴다(붙이지 않았거나 새 항목이 없으면 아무것도 하지 않는다). 실패해도 던지지 않고 한 줄로 알린다.</summary>
    public void Save()
    {
        if (!unsaved.IsEmpty)
        {
            Write(SaveWait);
        }
    }

    /// <summary>저장 파일을 붙인 모든 기억을 저장한다. 명령이 끝날 때 부른다.</summary>
    public static void SaveAll()
    {
        BuildInputs.Save();
        SourceSnapshots.Save();
        HeaderMarks.Save();
        SourceMarks.Save();
    }

    // 지금부터 누가 고치면 수정 시각이 반드시 달라지는지다. 내용을 읽기 전에 묻는다.
    // 수정 시각은 되돌릴 수 있으므로 바뀐 시각도 본다.
    private static bool IsSettled(FileStamp stamp)
    {
        long written = Math.Max(stamp.ModifiedTicks, stamp.ChangedTicks);
        return DateTime.UtcNow.Ticks - (written < FileTimeEpoch ? written + FileTimeEpoch : written) >= FreshFile.Ticks;
    }

    private void Remember(string path, Entry entry)
    {
        // 저장이 이 사이에 끼어도 항목을 잃지 않게 기억한 것을 먼저 바꾼다.
        entries[path] = entry;
        unsaved[path] = entry;
    }

    private void Write(TimeSpan wait)
    {
        lock (gate)
        {
            if (storePath is null)
            {
                return;
            }

            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(storePath)!);
                using FileStream? store = AcquireLock(storePath + ".lock", wait);
                if (store is null)
                {
                    return;
                }

                KeyValuePair<string, Entry>[] added = [.. unsaved];
                Load(storePath);
                byte[] content = JsonSerializer.SerializeToUtf8Bytes(new Store(Format, new Dictionary<string, Entry>(entries), DateTime.UtcNow.Ticks, PowerLossCheck.BootTime));
                byte[] header = Encoding.ASCII.GetBytes(Header(content));
                AtomicFile.WriteDurably(storePath, stream =>
                {
                    stream.Write(header);
                    stream.Write(content);
                });
                known = Stamp(storePath);
                foreach (KeyValuePair<string, Entry> pair in added)
                {
                    // 그사이 새 값으로 바뀐 항목은 남는다.
                    unsaved.TryRemove(pair);
                }
            }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException)
            {
                Console.Error.WriteLine($"note: file hash cache {storePath} was not saved ({error.Message}); the next build hashes those files again.");
            }
        }
    }

    // 읽고 합쳐 쓰는 동안 다른 프로세스의 저장을 막는다. 잠금 파일은 지우지 않는다(지우면 서로 다른 파일을 잠글 수 있다).
    private static FileStream? AcquireLock(string path, TimeSpan wait)
    {
        long started = Stopwatch.GetTimestamp();
        while (true)
        {
            try
            {
                return new FileStream(path, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
            }
            catch (IOException) when (File.Exists(path))
            {
                if (Stopwatch.GetElapsedTime(started) >= wait)
                {
                    return null;
                }

                Thread.Sleep(50);
            }
        }
    }

    // 지금 읽지 못하면 알리고 넘어간다. 다음 Refresh나 저장이 다시 읽는다.
    private void TryLoad(string path)
    {
        try
        {
            Load(path);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            Console.Error.WriteLine($"note: file hash cache {path} could not be read now ({error.Message}); files may be hashed again.");
        }
    }

    // 저장 파일이 지난번에 본 것과 다르면 읽어 합친다. 이 프로세스가 더한 항목은 그대로 둔다. 파일을 열지 못하면 던진다: 빈 파일로 여기고 저장하면
    // 다른 빌드가 쌓은 항목이 모두 사라진다.
    private void Load(string path)
    {
        if (Stamp(path) is not { } stamp || stamp == known)
        {
            return;
        }

        foreach ((string file, Entry entry) in Read(path))
        {
            if (!unsaved.ContainsKey(file))
            {
                entries[file] = entry;
            }
        }

        known = stamp;
    }

    private static (long Size, DateTime Modified)? Stamp(string path)
    {
        var file = new FileInfo(path);
        return file.Exists ? (file.Length, file.LastWriteTimeUtc) : null;
    }

    private static string Header(ReadOnlySpan<byte> content) => $"rocks-file-hashes {Format} {Convert.ToHexStringLower(SHA256.HashData(content))}\n";

    // 읽는 동안에도 다른 프로세스가 파일을 바꿀 수 있게 연다(삭제 공유가 없으면 그 프로세스의 저장이 실패한다).
    private static byte[] ReadShared(string path)
    {
        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        byte[] content = new byte[stream.Length];
        stream.ReadExactly(content);
        return content;
    }

    private static Dictionary<string, Entry> Read(string path)
    {
        ReadOnlySpan<byte> content = ReadShared(path);
        try
        {
            int format = OldFormat;
            if (content.StartsWith("rocks-file-hashes "u8))
            {
                int end = content.IndexOf((byte)'\n') + 1;
                ReadOnlySpan<byte> header = content[..end];
                content = content[end..];
                if (!header.SequenceEqual(Encoding.ASCII.GetBytes(Header(content))))
                {
                    throw new InvalidDataException("the content does not match its checksum");
                }

                format = Format;
            }

            Store? store = JsonSerializer.Deserialize<Store>(content);
            if (store is null || store.Format != format || store.Entries is null)
            {
                return [];
            }

            // 전원이 끊겨 내용이 사라졌을 수 있는 파일의 항목은 버린다. 남기면 다시 해시할 때 기억한 옛 값을 돌려준다.
            PowerLossCheck check = PowerLossCheck.Since(store.SavedAt, store.BootedAt);
            return store.Entries.Where(pair => pair.Value?.Hash is not null && !check.Doubts(pair.Value.RecordedAt) && (format == Format || !Dropped(pair.Key)))
                .ToDictionary(pair => pair.Key, pair => pair.Value, StringComparer.Ordinal);
        }
        catch (Exception error) when (error is JsonException or InvalidDataException)
        {
            // 캐시라 결과는 그대로다(항목마다 정체로 다시 확인한다). 다시 해시하는 시간만 든다는 것을 알린다.
            Console.Error.WriteLine($"note: file hash cache {path} is damaged ({error.Message}); it is rebuilt.");
            return [];
        }
    }

    private static bool Dropped(string path) => path.Split('/', '\\').Intersect(DroppedFolders, StringComparer.Ordinal).Any();

    // Normalized는 줄 끝 정규화 해시다(GetDigests가 계산했을 때만 — 없으면 null). RecordedAt은 해시를 잰 때다(형식 2에는 없어 0이다).
    private sealed record Entry(string Hash, string? Normalized, FileStamp Stamp, long RecordedAt = 0);

    // SavedAt은 저장한 때, BootedAt은 그때 PC를 켠 때다(형식 2에는 없어 0이다).
    private sealed record Store(int Format, IDictionary<string, Entry> Entries, long SavedAt = 0, long BootedAt = 0);
}
