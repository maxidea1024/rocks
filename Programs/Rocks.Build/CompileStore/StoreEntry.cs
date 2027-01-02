using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace Rocks.Build;

/// <summary>출력 하나다. Index는 <see cref="NativeAction.Outputs"/>에서의 순번이고 Hash는 blob의 이름이다.</summary>
internal sealed record StoredOutput(int Index, string Hash, long Size);

/// <summary>
/// 저장소의 항목 하나다: 컴파일 한 번의 의존 파일, include 상태, 출력, 컴파일러의 글(Docs/Design/BuildReuse 3.2절). 경로는 모두
/// <see cref="WorkspacePaths"/>가 바꾼 철자라 작업 사본의 자리를 담지 않는다.
/// </summary>
/// <param name="Key">1차 key다. 항목이 놓인 폴더의 이름과 같아야 한다.</param>
/// <param name="WithPch">참이면 <paramref name="Dependencies"/>에서 PCH가 연 파일을 뺐다. 받는 쪽이 자기 PCH의 것을 더한다(내용이 같음은 1차 key가 보장한다).</param>
internal sealed record StoreEntry(string Key, bool WithPch, IReadOnlyList<DependencyEntry> Dependencies, IncludeState Includes,
    IReadOnlyList<StoredOutput> Outputs, string StdOut, string StdErr)
{
    /// <summary>파일 하나의 크기 상한이다. 넘으면 넣지도 읽지도 않는다.</summary>
    public const int MaximumBytes = 1 << 20;

    private const int MaximumExpandedBytes = 32 << 20;

    private const string Magic = "rocks-compile-entry 1 ";

    private const int HashLength = 64;

    private static readonly int HeaderLength = Magic.Length + HashLength + 1;

    /// <summary>
    /// 후보의 이름이다. 같은 1차 key에서 연 파일이나 include 상태가 다른 결과들을 가른다. 출력은 넣지 않는다 — 입력이 같으면 먼저 넣은 것을 쓴다.
    /// </summary>
    [JsonIgnore]
    public string Candidate => Fingerprints.Strings([WithPch ? "pch" : "plain", .. Dependencies.SelectMany(entry => new[] { entry.Path, entry.Hash }),
        JsonSerializer.Serialize(Includes)]);

    /// <summary>파일의 내용이다: 본문의 SHA-256을 담은 첫 줄과 압축한 JSON.</summary>
    public byte[] Encode()
    {
        using var body = new MemoryStream();
        using (var packed = new DeflateStream(body, CompressionLevel.Fastest, leaveOpen: true))
        {
            JsonSerializer.Serialize(packed, this);
        }

        byte[] payload = body.ToArray();
        return [.. Encoding.ASCII.GetBytes(Magic + Convert.ToHexStringLower(SHA256.HashData(payload)) + "\n"), .. payload];
    }

    /// <summary>파일을 읽는다. 형식, 본문 해시, 1차 key 가운데 하나라도 틀리면 null이다.</summary>
    public static StoreEntry? Decode(ReadOnlySpan<byte> bytes, string key)
    {
        if (bytes.Length <= HeaderLength || bytes.Length > MaximumBytes || !bytes.StartsWith(Encoding.ASCII.GetBytes(Magic)))
        {
            return null;
        }

        ReadOnlySpan<byte> payload = bytes[HeaderLength..];
        if (Encoding.ASCII.GetString(bytes[Magic.Length..HeaderLength]) != Convert.ToHexStringLower(SHA256.HashData(payload)) + "\n")
        {
            return null;
        }

        try
        {
            using var packed = new DeflateStream(new MemoryStream(payload.ToArray()), CompressionMode.Decompress);
            using var expanded = new MemoryStream();
            byte[] buffer = new byte[81920];
            for (int read = packed.Read(buffer); read != 0; read = packed.Read(buffer))
            {
                if (expanded.Length + read > MaximumExpandedBytes)
                {
                    return null;
                }

                expanded.Write(buffer, 0, read);
            }

            StoreEntry? entry = JsonSerializer.Deserialize<StoreEntry>(expanded.GetBuffer().AsSpan(0, (int)expanded.Length));
            return entry is { Dependencies: not null, Includes: { Rivals: not null, Asked: not null }, Outputs: not null, StdOut: not null, StdErr: not null } &&
                entry.Key == key && entry.Outputs.All(output => output is not null && StoreLayout.IsHash(output.Hash)) ? entry : null;
        }
        catch (Exception error) when (error is JsonException or InvalidDataException)
        {
            return null;
        }
    }
}
