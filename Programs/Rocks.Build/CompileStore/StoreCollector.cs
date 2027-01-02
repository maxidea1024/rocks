using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 저장소를 조금씩 비운다(Docs/Design/BuildReuse 3.6.3절). 빌드 끝마다 shard 하나를 세고 낡은 것을 지운다. 전체가 한도를 넘으면 시간 한도 안에서
/// shard를 더 본다. 다른 프로세스가 정리 중이면 아무것도 하지 않는다. 읽는 중인 파일을 지워도 그 읽기는 끝까지 간다.
/// </summary>
internal sealed class StoreCollector(StoreLayout layout, CompileStoreSettings settings)
{
    /// <summary>1차 key 하나가 가질 수 있는 후보 수다.</summary>
    public const int MaximumCandidates = 8;

    // 한도를 넘은 shard는 몫의 이만큼까지 줄인다. 다음 빌드에서 곧바로 다시 넘지 않게 한다.
    private const double Target = 0.9;

    private static readonly TimeSpan TemporaryLifetime = TimeSpan.FromHours(24);

    /// <summary>한 번의 정리가 쓸 수 있는 시간이다.</summary>
    public TimeSpan Budget { get; init; } = TimeSpan.FromSeconds(2);

    /// <summary>다음에 볼 shard와 shard마다 마지막으로 잰 크기다.</summary>
    internal sealed record Progress(int Next, long[] Sizes);

    /// <summary>정리한다. 지운 byte 수다. 정리 중인 프로세스가 있으면 null이다.</summary>
    /// <param name="added">이 빌드가 shard마다 넣은 byte 수다. 한 번에 shard 하나만 다시 재므로 나머지는 이것으로 어림한다.</param>
    public long? Run(IReadOnlyList<long>? added = null)
    {
        Directory.CreateDirectory(layout.Root);
        using FileStream? held = TryLock();
        if (held is null)
        {
            return null;
        }

        Progress progress = Read();
        for (int shard = 0; added is not null && shard < StoreLayout.Shards; ++shard)
        {
            progress.Sizes[shard] += progress.Sizes[shard] < 0 ? 0 : added[shard];
        }

        long freed = 0;
        long started = TimeProvider.System.GetTimestamp();
        int next = progress.Next;
        for (int seen = 0; seen < StoreLayout.Shards; ++seen)
        {
            freed += Shard(next, progress.Sizes);
            next = (next + 1) % StoreLayout.Shards;
            // 방금 넣은 것은 아직 세지 않은 shard에 있을 수 있다. 센 적 없는 shard가 있으면 크기를 모르므로 계속 센다.
            bool over = progress.Sizes.Any(size => size < 0) || progress.Sizes.Sum() > settings.MaximumBytes;
            if (!over || TimeProvider.System.GetElapsedTime(started) > Budget)
            {
                break;
            }
        }

        RemoveLeftovers();
        File.WriteAllText(layout.CollectStamp, JsonSerializer.Serialize(progress with { Next = next }));
        return freed;
    }

    /// <summary>
    /// 이 형식 판의 항목과 출력을 모두 지운다. 지운 byte 수와 지우지 못한 파일 수이고, 다른 프로세스가 정리 중이면 null이다. 항목을 먼저 지우므로 도는 빌드는
    /// 받지 못한 것으로 보고 컴파일한다. 저장소 폴더에 있는 다른 것은 건드리지 않는다.
    /// </summary>
    public (long Freed, int Left)? Clear()
    {
        Directory.CreateDirectory(layout.Root);
        using FileStream? held = TryLock();
        if (held is null)
        {
            return null;
        }

        long freed = 0;
        int left = 0;
        IEnumerable<FileInfo> entries = Enumerable.Range(0, StoreLayout.Shards).SelectMany(shard => Directories(layout.EntryShard(shard))).SelectMany(Files);
        IEnumerable<FileInfo> blobs = Enumerable.Range(0, StoreLayout.Shards).SelectMany(shard => Files(layout.BlobShard(shard)));
        foreach (FileInfo file in entries.Concat(blobs))
        {
            long length = file.Length;
            SharedCompileStore.Remove(file.FullName);
            if (PathProbe.IsFile(file.FullName))
            {
                ++left;
            }
            else
            {
                freed += length;
            }
        }

        // 크기를 다시 재게 한다.
        SharedCompileStore.Remove(layout.CollectStamp);
        return (freed, left);
    }

    private long Shard(int shard, long[] sizes)
    {
        DateTime now = settings.Clock.GetUtcNow().UtcDateTime;
        long freed = 0;
        var kept = new List<FileInfo>();
        foreach (string directory in Directories(layout.EntryShard(shard)))
        {
            FileInfo[] candidates = [.. Files(directory).OrderByDescending(file => file.LastWriteTimeUtc).ThenBy(file => file.Name, StringComparer.Ordinal)];
            for (int index = 0; index < candidates.Length; ++index)
            {
                Keep(candidates[index], index < MaximumCandidates);
            }
        }

        foreach (FileInfo blob in Files(layout.BlobShard(shard)))
        {
            Keep(blob, true);
        }

        long size = kept.Sum(file => file.Length);
        long share = settings.MaximumBytes / StoreLayout.Shards;
        if (size > share)
        {
            foreach (FileInfo file in kept.OrderBy(file => file.LastWriteTimeUtc).ThenBy(file => file.Name, StringComparer.Ordinal))
            {
                if (size <= share * Target)
                {
                    break;
                }

                size -= Delete(file);
            }
        }

        foreach (string directory in Directories(layout.EntryShard(shard)))
        {
            RemoveEmpty(directory);
        }

        sizes[shard] = size;
        return freed;

        void Keep(FileInfo file, bool wanted)
        {
            if (wanted && now - file.LastWriteTimeUtc <= settings.Retention)
            {
                kept.Add(file);
            }
            else
            {
                Delete(file);
            }
        }

        long Delete(FileInfo file)
        {
            long length = file.Length;
            SharedCompileStore.Remove(file.FullName);
            if (PathProbe.IsFile(file.FullName))
            {
                return 0;
            }

            freed += length;
            return length;
        }
    }

    // 죽은 프로세스가 남긴 임시 파일과 옛 형식 판의 폴더다.
    private void RemoveLeftovers()
    {
        // 임시 파일은 시스템 시계의 시각을 가질 수 있다(쓰는 중이라 아직 사용 시각을 적지 않았다).
        foreach (FileInfo file in Files(layout.Temporary).Where(file => DateTime.UtcNow - file.LastWriteTimeUtc > TemporaryLifetime &&
            settings.Clock.GetUtcNow().UtcDateTime - file.LastWriteTimeUtc > TemporaryLifetime))
        {
            SharedCompileStore.Remove(file.FullName);
        }

        // 옛 판을 쓰는 작업 사본이 아직 있을 수 있다. 마지막 정리가 오래된 것만 지운다.
        foreach (string other in Directories(layout.Container).Where(path => StoreLayout.IsVersion(Path.GetFileName(path)) && !NativeToolchains.PathComparer.Equals(path, layout.Root)))
        {
            string stamp = Path.Combine(other, Path.GetFileName(layout.CollectStamp));
            if (PathProbe.IsFile(stamp) && settings.Clock.GetUtcNow().UtcDateTime - File.GetLastWriteTimeUtc(stamp) > settings.Retention)
            {
                Directory.Delete(other, true);
            }
        }
    }

    private Progress Read()
    {
        try
        {
            if (PathProbe.IsFile(layout.CollectStamp) && JsonSerializer.Deserialize<Progress>(File.ReadAllText(layout.CollectStamp)) is
                { Next: >= 0 and < StoreLayout.Shards, Sizes.Length: StoreLayout.Shards } read)
            {
                return read;
            }
        }
        catch (JsonException)
        {
        }

        long[] unknown = new long[StoreLayout.Shards];
        Array.Fill(unknown, -1);
        return new(0, unknown);
    }

    // 기다리지 않는다. 잠금 파일은 지우지 않는다(지우면 두 프로세스가 서로 다른 파일을 잠글 수 있다).
    private FileStream? TryLock()
    {
        try
        {
            return new FileStream(layout.CollectLock, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    private static string[] Directories(string path) => PathProbe.IsDirectory(path) ? Directory.GetDirectories(path) : [];

    private static FileInfo[] Files(string path)
    {
        try
        {
            return PathProbe.IsDirectory(path) ? new DirectoryInfo(path).GetFiles() : [];
        }
        catch (DirectoryNotFoundException)
        {
            return [];
        }
    }

    private static void RemoveEmpty(string directory)
    {
        try
        {
            // 비어 있지 않으면 실패한다. 방금 다른 프로세스가 항목을 넣은 폴더는 남는다.
            Directory.Delete(directory);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
        }
    }
}
