using System.Security.Cryptography;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 여러 작업 사본이 함께 쓰는 저장소의 파일 작업이다(Docs/Design/BuildReuse 3.6절). 잠금 없이 여러 프로세스가 함께 읽고 쓴다: 파일은 임시 이름으로
/// 다 쓴 뒤 이동으로만 나타나고, 이름이 내용(blob)이나 입력(항목)의 해시라 같은 이름이면 같은 것이다. 읽을 때마다 해시를 확인하고, 맞지 않는 파일은
/// 지운다. 실패는 <see cref="IOException"/>·<see cref="UnauthorizedAccessException"/>로 나가며 부르는 쪽(<see cref="CompileStoreSession"/>)이
/// 저장소가 없는 것처럼 다룬다.
/// </summary>
internal sealed class SharedCompileStore
{
    private const int CopyBufferBytes = 128 * 1024;

    // 사용 시각은 이보다 오래됐을 때만 고친다(받을 때마다 쓰지 않는다).
    private static readonly TimeSpan TouchInterval = TimeSpan.FromHours(1);

    private readonly CompileStoreSettings settings;

    private readonly CompileStoreHooks hooks;

    public SharedCompileStore(CompileStoreSettings settings, CompileStoreHooks? hooks = null)
    {
        this.settings = settings;
        this.hooks = hooks ?? new();
        Layout = new(settings.Directory);
    }

    public StoreLayout Layout { get; }

    /// <summary>이 창구로 shard마다 새로 넣은 byte 수다. 정리가 전체 크기를 어림하는 데 쓴다.</summary>
    public long[] Added { get; } = new long[StoreLayout.Shards];

    /// <summary>드라이브의 빈 공간이 모자라 넣지 않은 것이 있는가다(<see cref="CompileStoreSettings.MinimumFreeBytes"/>).</summary>
    public bool Full { get; private set; }

    /// <summary>이 key의 후보를 이름 순으로 읽는다. 깨진 항목은 지우고 <paramref name="damaged"/>로 알린다.</summary>
    public IEnumerable<(string Path, StoreEntry Entry)> Candidates(string key, Action damaged)
    {
        string directory = Layout.Entries(key);
        hooks.Access?.Invoke(directory);
        if (!PathProbe.IsDirectory(directory))
        {
            yield break;
        }

        foreach (string path in Directory.GetFiles(directory, "*" + StoreLayout.EntryExtension).Order(StringComparer.Ordinal))
        {
            byte[]? bytes = ReadEntry(path);
            if (bytes is null)
            {
                continue;
            }

            if (StoreEntry.Decode(bytes, key) is StoreEntry entry)
            {
                yield return (path, entry);
                continue;
            }

            Remove(path);
            damaged();
        }
    }

    /// <summary>
    /// 출력 하나를 <paramref name="destination"/>에 복사하며 내용을 확인한다. blob이 없거나, 크기나 해시가 다르면 거짓이다(깨진 blob은 지운다).
    /// </summary>
    public bool TryCopy(StoredOutput output, string destination)
    {
        string path = Layout.Blob(output.Hash);
        hooks.Access?.Invoke(path);
        string actual;
        try
        {
            // 정리가 읽는 중에 지워도 끝까지 읽는다.
            using var source = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete, 1, FileOptions.SequentialScan);
            hooks.BlobOpened?.Invoke(path);
            actual = source.Length == output.Size ? Copy(source, destination) : "";
        }
        catch (Exception error) when (error is FileNotFoundException or DirectoryNotFoundException && !PathProbe.IsFile(path))
        {
            return false;
        }

        if (actual != output.Hash)
        {
            Remove(path);
            return false;
        }

        Touch(path);
        return true;
    }

    /// <summary>
    /// 출력 파일을 넣고 그 이름과 크기를 돌려준다. <paramref name="expected"/>는 그 출력의 알려진 해시다. 지금 내용이 다르면 null이다(넣지 않는다).
    /// </summary>
    public StoredOutput? AddBlob(int index, string file, string expected)
    {
        string path = Layout.Blob(expected);
        hooks.Access?.Invoke(path);
        long size = new FileInfo(file).Length;
        if (PathProbe.IsFile(path) && new FileInfo(path).Length == size)
        {
            Touch(path);
            return new(index, expected, size);
        }

        if (!settings.HasRoom())
        {
            Full = true;
            return null;
        }

        string temporary = NewTemporary();
        try
        {
            using (var source = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete, 1, FileOptions.SequentialScan))
            {
                if (Copy(source, temporary) != expected)
                {
                    return null;
                }
            }

            Appear(temporary, path);
            Interlocked.Add(ref Added[StoreLayout.ShardOf(expected)], size);
        }
        finally
        {
            File.Delete(temporary);
        }

        return new(index, expected, size);
    }

    /// <summary>항목을 넣는다. blob을 모두 넣은 뒤에 부른다. 너무 크면 넣지 않고 거짓이다.</summary>
    public bool AddEntry(StoreEntry entry)
    {
        string path = Layout.Entry(entry.Key, entry.Candidate);
        hooks.EntryReady?.Invoke(path);
        hooks.Access?.Invoke(path);
        byte[] bytes = entry.Encode();
        if (bytes.Length > StoreEntry.MaximumBytes)
        {
            return false;
        }

        // 같은 입력의 항목이 이미 있으면 그것을 쓴다. 가리키는 blob이 지워진 항목은 방금 넣은 것으로 바꾼다.
        if (ReadEntry(path) is byte[] existing && StoreEntry.Decode(existing, entry.Key) is StoreEntry kept &&
            kept.Outputs.All(output => PathProbe.IsFile(Layout.Blob(output.Hash))))
        {
            Touch(path);
            return true;
        }

        string temporary = NewTemporary();
        try
        {
            File.WriteAllBytes(temporary, bytes);
            Stamp(temporary);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.Move(temporary, path, overwrite: true);
            Interlocked.Add(ref Added[StoreLayout.ShardOf(entry.Key)], bytes.Length);
        }
        finally
        {
            File.Delete(temporary);
        }

        return true;
    }

    /// <summary>파일을 지운다. 다른 프로세스가 먼저 지웠거나 쥐고 있으면 그대로 둔다.</summary>
    public static void Remove(string path)
    {
        try
        {
            File.Delete(path);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
        }
    }

    /// <summary>방금 쓴 것으로 표시한다. 시각을 고치지 못해도 내용에는 영향이 없다.</summary>
    public void Touch(string path)
    {
        try
        {
            if (settings.Clock.GetUtcNow().UtcDateTime - File.GetLastWriteTimeUtc(path) > TouchInterval)
            {
                Stamp(path);
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
        }
    }

    private void Stamp(string path) => File.SetLastWriteTimeUtc(path, settings.Clock.GetUtcNow().UtcDateTime);

    private string NewTemporary()
    {
        Directory.CreateDirectory(Layout.Temporary);
        return Layout.NewTemporary();
    }

    // 다 쓴 임시 파일을 제 이름으로 옮긴다. 그 사이에 같은 이름이 생겼으면 같은 내용이다.
    private void Appear(string temporary, string path)
    {
        Stamp(temporary);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        // 크기가 다른 같은 이름은 깨진 것이라 바꾼다(AddBlob이 먼저 보았다).
        File.Move(temporary, path, overwrite: true);
    }

    private static byte[]? ReadEntry(string path)
    {
        try
        {
            using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
            if (stream.Length > StoreEntry.MaximumBytes)
            {
                return [];
            }

            byte[] bytes = new byte[stream.Length];
            stream.ReadExactly(bytes);
            return bytes;
        }
        catch (Exception error) when (error is FileNotFoundException or DirectoryNotFoundException or EndOfStreamException)
        {
            return null;
        }
    }

    // 복사하며 잰 SHA-256이다.
    private static string Copy(FileStream source, string destination)
    {
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        using var target = new FileStream(destination, FileMode.CreateNew, FileAccess.Write, FileShare.None, 1);
        byte[] buffer = System.Buffers.ArrayPool<byte>.Shared.Rent(CopyBufferBytes);
        try
        {
            for (int read = source.Read(buffer); read != 0; read = source.Read(buffer))
            {
                hash.AppendData(buffer, 0, read);
                target.Write(buffer, 0, read);
            }
        }
        finally
        {
            System.Buffers.ArrayPool<byte>.Shared.Return(buffer);
        }

        return Convert.ToHexStringLower(hash.GetHashAndReset());
    }
}
