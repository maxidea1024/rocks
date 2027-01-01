using System.Security.Cryptography;
using System.Text;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

/// <summary>조각으로 모은 큰 텍스트(Docs/Design/BuildReuse 9.9절)의 시험이다. 이어 붙인 문자열 하나와 바이트가 같아야 한다.</summary>
internal static class Utf8ContentTests
{
    // 안쪽 블록(64 KiB)과 파일을 견주는 버퍼(1 MiB)의 경계를 모두 넘는 크기다.
    private const int Rounds = 400;

    public static void Register(TestSuite suite)
    {
        suite.Add("Utf8Content.EqualsTheJoinedText", () =>
        {
            byte[] shared = Encoding.UTF8.GetBytes(string.Concat(Enumerable.Repeat("공유 줄 😀\n", 300)));
            var content = new Utf8Content();
            var joined = new StringBuilder();
            for (int index = 0; index < Rounds; ++index)
            {
                string own = new string((char)('가' + index), index * 7 % 500) + index;
                content.Append(own);
                content.AppendShared(shared);
                joined.Append(own).Append(Encoding.UTF8.GetString(shared));
            }

            string large = new('x', 200_000);
            content.Append(large);
            content.Append("");
            byte[] expected = Encoding.UTF8.GetBytes(joined.Append(large).ToString());
            Verify.Equal((long)expected.Length, content.Length, "Length");
            Verify.Equal(Convert.ToHexString(SHA256.HashData(expected)), Convert.ToHexString(content.Sha256()), "Hash");
            Verify.That(content.ToString() == joined.ToString(), "Text");
            using TemporaryDirectory temporary = new();
            string path = temporary.FilePath("content.txt");
            Verify.That(!content.EqualsFile(path), "A missing file must differ");
            Verify.That(AtomicFile.WriteIfChanged(path, content), "The first write");
            Verify.That(File.ReadAllBytes(path).AsSpan().SequenceEqual(expected), "The written bytes");
            File.SetLastWriteTimeUtc(path, DateTime.UnixEpoch);
            Verify.That(!AtomicFile.WriteIfChanged(path, content) && File.GetLastWriteTimeUtc(path) == DateTime.UnixEpoch, "The same content must not touch the file");

            // 길이가 같고 한 바이트만 다른 파일, 짧은 파일, 긴 파일은 다르다.
            foreach (int position in new[] { 0, expected.Length / 2, expected.Length - 1 })
            {
                byte[] changed = [.. expected];
                changed[position] ^= 1;
                File.WriteAllBytes(path, changed);
                Verify.That(!content.EqualsFile(path), $"A changed byte at {position}");
            }

            File.WriteAllBytes(path, expected[..^1]);
            Verify.That(!content.EqualsFile(path), "A shorter file");
            File.WriteAllBytes(path, [.. expected, 0]);
            Verify.That(!content.EqualsFile(path), "A longer file");
            Verify.That(AtomicFile.WriteIfChanged(path, content) && content.EqualsFile(path), "The rewritten file");
        });
        suite.Add("Utf8Content.EmptyContentIsAnEmptyFile", () =>
        {
            using TemporaryDirectory temporary = new();
            string path = temporary.FilePath("empty.txt");
            var content = new Utf8Content();
            Verify.That(AtomicFile.WriteIfChanged(path, content) && content.EqualsFile(path) && new FileInfo(path).Length == 0, "An empty file");
            File.WriteAllText(path, "a");
            Verify.That(!content.EqualsFile(path), "A file with content");
        });
    }
}
