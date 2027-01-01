using System.Security.Cryptography;
using System.Text;

namespace Rocks.Tooling.Common;

/// <summary>
/// 큰 UTF-8 텍스트를 조각으로 모은 것이다. 여러 번 나오는 긴 부분은 바이트를 한 번만 만들어 조각으로 함께 쓴다. 전체를 문자열이나 배열 하나로
/// 만들지 않고 해시를 내고, 파일과 견주고, 쓴다. 도구 빌드 정보 매니페스트와 compile_commands.json처럼 수백 MB가 되는 파일에 쓴다
/// (Docs/Design/BuildReuse 9.9절).
/// 사용 예:
/// <code>
/// var content = new Utf8Content();
/// content.Append("arguments:\n");
/// content.AppendShared(common);                 // 여러 명령이 함께 쓰는 바이트(만든 뒤 바꾸지 않는다)
/// AtomicFile.WriteIfChanged(path, content);
/// </code>
/// 한 스레드에서 만든다. 다 만든 뒤에는 여러 스레드가 읽어도 된다.
/// </summary>
public sealed class Utf8Content
{
    private const int BlockBytes = 64 * 1024;

    private const int CompareBytes = 1024 * 1024;

    private readonly List<ReadOnlyMemory<byte>> segments = [];
    private byte[] block = [];
    private int start;
    private int used;

    /// <summary>지금까지 더한 바이트 수다.</summary>
    public long Length { get; private set; }

    /// <summary>text를 UTF-8로 더한다. surrogate 쌍을 두 호출에 나누지 않는다.</summary>
    public void Append(string text)
    {
        int needed = Encoding.UTF8.GetMaxByteCount(text.Length);
        if (block.Length - used < needed)
        {
            Close();
            block = new byte[Math.Max(BlockBytes, needed)];
            start = 0;
            used = 0;
        }

        int written = Encoding.UTF8.GetBytes(text, block.AsSpan(used));
        used += written;
        Length += written;
    }

    /// <summary>bytes(UTF-8)를 복사하지 않고 더한다. 부른 뒤 그 내용을 바꾸지 않는다.</summary>
    public void AppendShared(ReadOnlyMemory<byte> bytes)
    {
        Close();
        segments.Add(bytes);
        Length += bytes.Length;
    }

    /// <summary>전체의 SHA-256이다.</summary>
    public byte[] Sha256()
    {
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        foreach (ReadOnlyMemory<byte> segment in Segments())
        {
            hash.AppendData(segment.Span);
        }

        return hash.GetHashAndReset();
    }

    /// <summary>전체를 stream에 쓴다.</summary>
    public void WriteTo(Stream stream)
    {
        foreach (ReadOnlyMemory<byte> segment in Segments())
        {
            stream.Write(segment.Span);
        }
    }

    /// <summary>path의 내용이 이것과 바이트까지 같은가다. 없는 파일은 거짓이다.</summary>
    /// <exception cref="IOException">파일을 읽을 수 없다(<see cref="UnauthorizedAccessException"/>도 그대로 나간다).</exception>
    public bool EqualsFile(string path)
    {
        if (!File.Exists(path))
        {
            return false;
        }

        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, bufferSize: 0, FileOptions.SequentialScan);
        if (stream.Length != Length)
        {
            return false;
        }

        byte[] buffer = new byte[(int)Math.Min(CompareBytes, Math.Max(Length, 1))];
        ReadOnlySpan<byte> read = [];
        foreach (ReadOnlyMemory<byte> segment in Segments())
        {
            ReadOnlySpan<byte> expected = segment.Span;
            while (!expected.IsEmpty)
            {
                if (read.IsEmpty)
                {
                    int count = stream.Read(buffer);
                    if (count == 0)
                    {
                        return false;
                    }

                    read = buffer.AsSpan(0, count);
                }

                int length = Math.Min(expected.Length, read.Length);
                if (!expected[..length].SequenceEqual(read[..length]))
                {
                    return false;
                }

                expected = expected[length..];
                read = read[length..];
            }
        }

        return true;
    }

    /// <summary>전체를 문자열로 만든다. 작은 내용과 시험에만 쓴다.</summary>
    public override string ToString()
    {
        using var stream = new MemoryStream();
        WriteTo(stream);
        return Encoding.UTF8.GetString(stream.GetBuffer(), 0, (int)stream.Length);
    }

    private IEnumerable<ReadOnlyMemory<byte>> Segments()
    {
        foreach (ReadOnlyMemory<byte> segment in segments)
        {
            yield return segment;
        }

        if (used > start)
        {
            yield return block.AsMemory(start, used - start);
        }
    }

    // 지금 블록에 쓴 부분을 조각으로 닫는다. 블록의 남은 자리는 다음 조각이 쓴다.
    private void Close()
    {
        if (used > start)
        {
            segments.Add(block.AsMemory(start, used - start));
            start = used;
        }
    }
}
