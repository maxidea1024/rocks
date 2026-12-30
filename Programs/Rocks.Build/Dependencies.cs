using System.Buffers;
using System.Collections.Concurrent;
using System.Text;
using System.Text.Unicode;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>도구가 쓰는 의존 파일의 문법이다. Make는 clang depfile(<see cref="Depfile"/>), Lines는 ISPC <c>-MMM</c>(<see cref="IspcTools.ParseDependencies"/>)다.</summary>
internal enum DependencyFileFormat { Make, Lines }

/// <summary>의존 기록의 항목 하나다: 컴파일러가 연 파일의 정규 절대 경로와 그 내용의 SHA-256(소문자 hex)이다.</summary>
internal sealed record DependencyEntry(string Path, string Hash);

/// <summary>
/// compile action의 의존 기록 파일이다(Docs/Design/UnityBuildPch.ko.md 4.1절 2단 key의 둘째 단). 지난 실행에서 컴파일러가 실제로 연
/// 파일(툴체인 소유 헤더 제외)과 각 내용 해시를 담는다. action의 출력으로 object와 함께 게시되고(실패·취소한 실행은 남기지 않는다),
/// 다음 실행은 선언 입력 key가 같을 때 이 기록의 모든 해시를 현재 파일과 대조한다. 형식은 머리말 한 줄과 항목마다
/// <c>&lt;해시&gt; &lt;경로&gt;</c> 한 줄(경로 ordinal 순, UTF-8, LF)이다. 경로는 이 호스트의 절대 경로다(증분 key와 같이 호스트 전용이다).
/// </summary>
internal static class DependencyRecord
{
    public const string Extension = ".deps";

    private const string Header = "rocks-dependency-record 1";

    private static ReadOnlySpan<byte> HeaderBytes => "rocks-dependency-record 1"u8;

    private static ReadOnlySpan<byte> Utf8ByteOrderMark => [0xEF, 0xBB, 0xBF];

    // SHA-256 소문자 hex의 글자 수다.
    private const int HashLength = 64;

    // 경로 하나를 풀 char 버퍼의 처음 크기다(더 긴 경로를 만나면 키운다 — UTF-8 byte 수가 글자 수의 상한이다).
    private const int PathBufferLength = 1024;

    // 기록의 경로·해시 철자는 action마다 거의 같다(같은 헤더를 여러 action이 연다). 같은 철자는 한 문자열을 나눠 써서 기록 읽기가 항목마다
    // 새 문자열을 만들지 않게 한다 — no-op 빌드가 모든 기록을 두 번 읽는다(Docs/Design/BuildReuse 9.2절). 철자 집합은
    // 저장소 파일과 그 내용 해시로 한정된다.
    private static readonly ConcurrentDictionary<string, string> Spellings = new(StringComparer.Ordinal);

    private static readonly ConcurrentDictionary<string, string>.AlternateLookup<ReadOnlySpan<char>> SpellingLookup =
        Spellings.GetAlternateLookup<ReadOnlySpan<char>>();

    public static byte[] Encode(IEnumerable<DependencyEntry> entries)
    {
        var text = new StringBuilder(Header).Append('\n');
        foreach (DependencyEntry entry in entries.OrderBy(entry => entry.Path, StringComparer.Ordinal))
        {
            if (entry.Path.IndexOfAny(['\r', '\n']) >= 0)
            {
                throw new InvalidDataException("A dependency path contains a line break: " + entry.Path);
            }

            text.Append(entry.Hash).Append(' ').Append(entry.Path).Append('\n');
        }

        return new UTF8Encoding(false).GetBytes(text.ToString());
    }

    /// <summary>기록을 읽는다. 파일이 없거나 형식이 깨졌으면(UTF-8이 아닌 것 포함) null이다(호출자는 다시 실행한다).</summary>
    public static IReadOnlyList<DependencyEntry>? Read(string path)
    {
        byte[] bytes;
        try
        {
            bytes = File.ReadAllBytes(path);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return null;
        }

        // byte에서 바로 읽는다 — 원문 전체를 문자열로 바꾸지 않고 경로만 버퍼에 풀어 공유 철자로 바꾼다(기록 전체가 수십 MB이고 no-op
        // 빌드가 두 번 읽는다, Docs/Design/BuildReuse 9.2절). 줄마다 LF로 끝나야 한다(마지막 줄 포함). 첫 줄은 머리말이다.
        ReadOnlySpan<byte> rest = bytes;
        if (rest.StartsWith(Utf8ByteOrderMark))
        {
            rest = rest[Utf8ByteOrderMark.Length..];
        }

        if (!Utf8.IsValid(rest))
        {
            return null;
        }

        int headerEnd = rest.IndexOf((byte)'\n');
        if (headerEnd < 0 || !rest[..headerEnd].SequenceEqual(HeaderBytes))
        {
            return null;
        }

        rest = rest[(headerEnd + 1)..];
        var entries = new List<DependencyEntry>(rest.Count((byte)'\n'));
        Span<char> hash = stackalloc char[HashLength];
        char[] buffer = ArrayPool<char>.Shared.Rent(PathBufferLength);
        try
        {
            while (!rest.IsEmpty)
            {
                int newline = rest.IndexOf((byte)'\n');
                if (newline < 0)
                {
                    return null;
                }

                ReadOnlySpan<byte> line = rest[..newline];
                if (line.Length <= HashLength + 1 || line[HashLength] != (byte)' ' || !IsHash(line[..HashLength]))
                {
                    return null;
                }

                for (int index = 0; index < HashLength; ++index)
                {
                    hash[index] = (char)line[index];
                }

                ReadOnlySpan<byte> spelling = line[(HashLength + 1)..];
                if (buffer.Length < spelling.Length)
                {
                    ArrayPool<char>.Shared.Return(buffer);
                    buffer = ArrayPool<char>.Shared.Rent(spelling.Length);
                }

                int length = Encoding.UTF8.GetChars(spelling, buffer);
                entries.Add(new(Shared(buffer.AsSpan(0, length)), Shared(hash)));
                rest = rest[(newline + 1)..];
            }
        }
        finally
        {
            ArrayPool<char>.Shared.Return(buffer);
        }

        return entries;
    }

    private static string Shared(ReadOnlySpan<char> spelling)
    {
        if (SpellingLookup.TryGetValue(spelling, out string? existing))
        {
            return existing;
        }

        string created = spelling.ToString();
        return Spellings.GetOrAdd(created, created);
    }

    private static bool IsHash(ReadOnlySpan<byte> text)
    {
        foreach (byte value in text)
        {
            if (value is not ((>= (byte)'0' and <= (byte)'9') or (>= (byte)'a' and <= (byte)'f')))
            {
                return false;
            }
        }

        return true;
    }
}
