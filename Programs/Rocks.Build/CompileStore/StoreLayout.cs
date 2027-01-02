namespace Rocks.Build;

/// <summary>
/// 저장소의 파일 자리다(Docs/Design/BuildReuse 3.2절). 항목은 <c>entries/&lt;key 앞 두 글자&gt;/&lt;key&gt;/&lt;후보&gt;.entry</c>, 출력 내용은
/// <c>blobs/&lt;해시 앞 두 글자&gt;/&lt;해시&gt;.blob</c>다. 앞 두 글자가 정리의 단위(shard)다.
/// </summary>
internal sealed class StoreLayout
{
    /// <summary>형식 판이다. 항목·key의 뜻을 바꾸면 올린다. 옛 판의 폴더는 정리가 지운다.</summary>
    public const string Version = "v1";

    public const int Shards = 256;

    public const string EntryExtension = ".entry";

    public const string BlobExtension = ".blob";

    public StoreLayout(string directory)
    {
        Container = directory;
        Root = Path.Combine(directory, Version);
    }

    public string Container { get; }

    public string Root { get; }

    public string Temporary => Path.Combine(Root, "tmp");

    public string CollectLock => Path.Combine(Root, "collect.lock");

    public string CollectStamp => Path.Combine(Root, "collect.stamp");

    public string Entries(string key) => Path.Combine(Root, "entries", key[..2], key);

    public string Entry(string key, string candidate) => Path.Combine(Entries(key), candidate + EntryExtension);

    public string Blob(string hash) => Path.Combine(Root, "blobs", hash[..2], hash + BlobExtension);

    public string EntryShard(int shard) => Path.Combine(Root, "entries", Name(shard));

    public string BlobShard(int shard) => Path.Combine(Root, "blobs", Name(shard));

    public string NewTemporary() => Path.Combine(Temporary, Guid.NewGuid().ToString("N") + ".tmp");

    /// <summary>SHA-256의 소문자 hex인가. 파일 이름으로 쓰기 전에 본다.</summary>
    public static bool IsHash(string? text) => text is { Length: 64 } && text.All(value => value is (>= '0' and <= '9') or (>= 'a' and <= 'f'));

    /// <summary>형식 판의 폴더 이름인가. 저장소 폴더에 있는 다른 것은 건드리지 않는다.</summary>
    public static bool IsVersion(string name) => name.Length > 1 && name[0] == 'v' && name.AsSpan(1).IndexOfAnyExceptInRange('0', '9') < 0;

    /// <summary>key나 해시가 놓이는 shard의 번호다.</summary>
    public static int ShardOf(string hash) => Convert.ToInt32(hash[..2], 16);

    private static string Name(int shard) => shard.ToString("x2", System.Globalization.CultureInfo.InvariantCulture);
}
