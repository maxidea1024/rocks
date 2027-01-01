using System.Security.Cryptography;
using System.Text;

namespace Rocks.Tooling.Common;

public static class Hashing
{
    public static string Sha256File(string path)
    {
        using var input = File.OpenRead(path);
        return Convert.ToHexStringLower(SHA256.HashData(input));
    }

    public static string Sha256Text(string text) =>
        Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(text)));
}

public static class AtomicFile
{
    public static bool WriteIfChanged(string path, string content) =>
        WriteIfChanged(path, Encoding.UTF8.GetBytes(content));

    public static bool WriteIfChanged(string path, byte[] content)
    {
        path = Path.GetFullPath(path);
        if (File.Exists(path) && File.ReadAllBytes(path).AsSpan().SequenceEqual(content))
        {
            return false;
        }

        Replace(path, stream => stream.Write(content), durable: false);
        return true;
    }

    /// <summary>조각으로 모은 내용을 쓴다. 옛 파일은 통째로 읽지 않고 차례로 견준다.</summary>
    public static bool WriteIfChanged(string path, Utf8Content content)
    {
        path = Path.GetFullPath(path);
        if (content.EqualsFile(path))
        {
            return false;
        }

        Replace(path, content.WriteTo, durable: false);
        return true;
    }

    /// <summary>
    /// 내용을 임시 파일에 쓰고 디스크까지 내린 뒤 path와 바꾼다. 전원이 끊겨도 옛 파일이나 새 파일 가운데 하나가 온전히 남는다. 디스크를 기다리므로
    /// 잃으면 다시 만들기 비싼 파일(증분 기록 등)에만 쓴다.
    /// </summary>
    public static void WriteDurably(string path, Action<Stream> write) => Replace(Path.GetFullPath(path), write, durable: true);

    private static void Replace(string path, Action<Stream> write, bool durable)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.Read))
            {
                write(stream);
                stream.Flush(durable);
            }

            // 백신·인덱서가 방금 쓴 대상을 열고 있어도 바꾼다.
            FileReplace.Move(temporary, path);
        }
        finally
        {
            if (File.Exists(temporary))
            {
                File.Delete(temporary);
            }
        }
    }
}
