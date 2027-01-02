using System.Collections.Concurrent;
using System.Collections.Frozen;
using System.IO.Compression;
using System.Text;
using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>메타 생성 결과의 파일 하나다. Published는 게시 경로(절대)이고 이름이 된다. File은 내용을 읽거나 쓸 자리다.</summary>
public sealed record MetadataResultFile(string Published, string File);

/// <summary>받은 결과다: 도구가 남긴 글과, 그때 존재를 확인한 경로(모두 있던 것).</summary>
public sealed record MetadataResult(string StdOut, string StdErr, IReadOnlyList<string> Probes);

/// <summary>
/// 리플렉션 모듈 하나의 생성 결과를 공유 저장소에 넣고 받는다(Docs/Design/BuildReuse 3.7절). key는 부르는 쪽이 작업 사본의 자리를 뺀 철자
/// (<see cref="Normalize"/>)로 만든다. 결과는 파일 모두를 묶은 blob 하나다. identity inventory가 담는 소스의 절대 경로는 바꿔 두고 받을 때 되돌린다.
/// 저장소의 실패는 받지 못한 것과 같고 빌드는 실패하지 않는다.
/// </summary>
public sealed class MetadataResultStore
{
    private const string KeyFormat = "rocks-metadata-result 1";

    private const string InventorySuffix = ".inventory.json";

    private const long MaximumExpandedBytes = 1L << 30;

    private readonly CompileStoreSettings settings;

    private readonly SharedCompileStore store;

    private readonly WorkspacePaths workspace;

    private readonly string inventoryRoot;

    private readonly string[] forbidden;

    private readonly ConcurrentDictionary<string, string> differences = new(StringComparer.Ordinal);

    private int restored;

    private int published;

    private int compared;

    private int errors;

    private MetadataResultStore(CompileStoreSettings settings, string root, string output)
    {
        this.settings = settings;
        store = new(settings);
        workspace = new(root, output);
        string prefix = workspace.Root.TrimEnd('\\', '/') + Path.DirectorySeparatorChar;
        inventoryRoot = Escape(prefix);
        // 결과가 담으면 안 되는 글이다: 작업 사본 루트의 세 철자와 출력 폴더의 이름. 담은 결과는 다른 작업 사본에서 틀린다.
        forbidden = [.. new[] { prefix, prefix.Replace('\\', '/'), inventoryRoot, Path.GetFileName(workspace.Output) }
            .Where(text => text.Length > 1).Distinct(StringComparer.Ordinal).Select(text => Encoding.Latin1.GetString(Encoding.UTF8.GetBytes(text)))];
    }

    /// <summary>창구를 연다. 저장소를 쓰지 않는 빌드면 null이다.</summary>
    public static MetadataResultStore? Open(CompileStoreSettings? settings, string root, string output) =>
        settings is null || settings.Mode == CompileStoreMode.Off ? null : new(settings, root, output);

    /// <summary>찾은 결과를 쓰는가. <see cref="CompileStoreMode.Verify"/>면 늘 생성하고 견주기만 한다.</summary>
    public bool Restores => settings.Mode != CompileStoreMode.Verify;

    /// <summary>받은 모듈 수다.</summary>
    public int Restored => restored;

    /// <summary>넣은 모듈 수다.</summary>
    public int Published => published;

    /// <summary>읽거나 쓰지 못한 횟수다.</summary>
    public int Errors => errors;

    /// <summary>저장소의 결과와 견준 모듈 수다(<see cref="CompileStoreMode.Verify"/>). 저장소에 같은 입력의 결과가 없던 모듈은 세지 않는다.</summary>
    public int Compared => compared;

    /// <summary>저장소의 결과와 달랐던 모듈과 그 이유다(<see cref="CompileStoreMode.Verify"/>). 비어 있어야 한다.</summary>
    public IReadOnlyDictionary<string, string> Differences => differences;

    /// <summary>글 안의 작업 사본 경로를 고정 철자로 바꾼다.</summary>
    public string Normalize(string text) => workspace.Normalize(text);

    /// <summary>key 항목들의 digest다.</summary>
    public static string KeyOf(IEnumerable<string> tokens) => Fingerprints.Strings([KeyFormat, .. tokens]);

    /// <summary>
    /// key의 결과를 <paramref name="locate"/>가 정하는 자리에 만든다(게시 경로를 받아 쓸 자리를 돌려준다. 모르는 경로면 null). 없거나 깨졌으면 null이고, 그때
    /// 만들다 만 파일이 남을 수 있다 — 부르는 쪽이 그 자리를 비운다.
    /// </summary>
    public MetadataResult? Restore(string key, string temporary, Func<string, string?> locate) => Attempt(() =>
    {
        foreach ((string path, StoreEntry entry) in store.Candidates(key, () => { }))
        {
            string[] probes = [.. entry.Includes.Rivals.Select(workspace.Localize)];
            if (entry.Outputs.Count != 1 || !probes.All(PathProbe.IsFile))
            {
                continue;
            }

            try
            {
                if (store.TryCopy(entry.Outputs[0], temporary) && Unpack(temporary, locate))
                {
                    store.Touch(path);
                    Interlocked.Increment(ref restored);
                    return new MetadataResult(workspace.Localize(entry.StdOut), workspace.Localize(entry.StdErr), probes);
                }
            }
            finally
            {
                SharedCompileStore.Remove(temporary);
            }

            SharedCompileStore.Remove(path);
        }

        return null;
    });

    /// <summary>
    /// 결과를 넣는다. 입력이 시작할 때와 같음을 확인한 뒤에만 부른다. <paramref name="files"/>의 내용이 <paramref name="hashes"/>(게시 경로 → SHA-256)와 다르면 넣지
    /// 않는다. 돌려준 글이 있으면 다른 작업 사본에서 쓸 수 없는 결과라 넣지 않은 이유(영어 한 줄)다.
    /// </summary>
    public string? Add(string module, string key, IReadOnlyList<MetadataResultFile> files, IReadOnlyDictionary<string, string> hashes, MetadataResult result, string temporary)
    {
        string? problem = null;
        Attempt<object>(() =>
        {
            if (!workspace.RoundTrips(result.StdOut) || !workspace.RoundTrips(result.StdErr))
            {
                problem = "its messages cannot be moved to another worktree";
                return null;
            }

            var contents = new List<(string Name, byte[] Bytes)>();
            foreach (MetadataResultFile file in files.OrderBy(file => file.Published, StringComparer.Ordinal))
            {
                byte[] bytes = File.ReadAllBytes(file.File);
                if (Convert.ToHexStringLower(System.Security.Cryptography.SHA256.HashData(bytes)) != hashes[file.Published])
                {
                    return null;
                }

                byte[] moved = Move(file.Published, bytes, inventoryRoot, WorkspacePaths.RootToken);
                if (!Move(file.Published, moved, WorkspacePaths.RootToken, inventoryRoot).AsSpan().SequenceEqual(bytes) || Contains(moved) is not null)
                {
                    problem = $"{Path.GetFileName(file.Published)} names this worktree";
                    return null;
                }

                contents.Add((workspace.Normalize(file.Published), moved));
            }

            string hash = Pack(temporary, contents);
            try
            {
                if (settings.Mode == CompileStoreMode.Verify && store.Candidates(key, () => { }).FirstOrDefault().Entry is StoreEntry stored)
                {
                    Interlocked.Increment(ref compared);
                    if (stored.Outputs.Count != 1 || stored.Outputs[0].Hash != hash)
                    {
                        differences[module] = "the stored result differs from this build's";
                        return null;
                    }
                }

                if (settings.Mode != CompileStoreMode.Read && store.AddBlob(0, temporary, hash) is StoredOutput blob &&
                    store.AddEntry(new(key, false, [], new IncludeState(0, [.. result.Probes.Select(workspace.Normalize).Order(StringComparer.Ordinal)],
                        FrozenDictionary<string, IReadOnlyList<string>>.Empty), [blob], workspace.Normalize(result.StdOut), workspace.Normalize(result.StdErr))))
                {
                    Interlocked.Increment(ref published);
                }
            }
            finally
            {
                SharedCompileStore.Remove(temporary);
            }

            return null;
        });
        return problem;
    }

    private static string Escape(string text) => JsonEncodedText.Encode(text).ToString();

    // inventory만 소스의 절대 경로를 담는다(Rocks.MetaCompiler가 JSON으로 쓴 글). 다른 파일은 그대로 둔다.
    private static byte[] Move(string path, byte[] bytes, string from, string to) => !path.EndsWith(InventorySuffix, StringComparison.Ordinal) ? bytes
        : Encoding.UTF8.GetBytes(Encoding.UTF8.GetString(bytes).Replace("\"" + from, "\"" + to, StringComparison.Ordinal));

    private string? Contains(byte[] bytes)
    {
        string text = Encoding.Latin1.GetString(bytes);
        return Array.Find(forbidden, value => text.Contains(value, StringComparison.OrdinalIgnoreCase));
    }

    private static string Pack(string path, List<(string Name, byte[] Bytes)> contents)
    {
        using (var file = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None))
        using (var packed = new DeflateStream(file, CompressionLevel.Fastest))
        using (var writer = new BinaryWriter(packed, Encoding.UTF8))
        {
            writer.Write(contents.Count);
            foreach ((string name, byte[] bytes) in contents)
            {
                writer.Write(name);
                writer.Write(bytes.Length);
                writer.Write(bytes);
            }
        }

        return Fingerprints.ComputeFileHash(path);
    }

    // 묶음의 해시는 이미 맞다. 형식이 다르면 다른 판이 만든 것이다.
    private bool Unpack(string path, Func<string, string?> locate)
    {
        try
        {
            using var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
            using var packed = new DeflateStream(file, CompressionMode.Decompress);
            using var reader = new BinaryReader(packed, Encoding.UTF8);
            int count = reader.ReadInt32();
            long total = 0;
            for (int index = 0; index < count; ++index)
            {
                string published = workspace.Localize(reader.ReadString());
                int length = reader.ReadInt32();
                total += length;
                if (length < 0 || total > MaximumExpandedBytes || locate(published) is not string target)
                {
                    return false;
                }

                byte[] bytes = reader.ReadBytes(length);
                if (bytes.Length != length)
                {
                    return false;
                }

                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                File.WriteAllBytes(target, Move(published, bytes, WorkspacePaths.RootToken, inventoryRoot));
            }

            return true;
        }
        catch (Exception error) when (error is InvalidDataException or EndOfStreamException or FormatException)
        {
            return false;
        }
    }

    private T? Attempt<T>(Func<T?> work) where T : class
    {
        try
        {
            return work();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            Interlocked.Increment(ref errors);
            return null;
        }
    }
}
