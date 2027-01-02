using System.Globalization;
using System.Text;

namespace Rocks.Tooling.Common;

/// <summary>네이티브 시험 실행기가 진행 파일에 쓴 한 줄의 종류다.</summary>
internal enum NativeTestEvent
{
    Start,
    Pass,
    Fail,
    End
}

/// <summary>진행 파일의 한 줄이다. <c>End</c>의 이름은 비어 있고 <c>Failures</c>는 실패한 시험 수다.</summary>
internal readonly record struct NativeTestProgressLine(NativeTestEvent Event, string Name, long Nanoseconds, long Failures);

/// <summary>
/// 다른 프로세스가 쓰는 중인 진행 파일(네이티브 실행기의 <c>--progress</c>, Docs/Design/BuildTargets 3.16절)을 이어 읽는다.
/// 줄 끝까지 쓰인 줄만 돌려준다. 쓰다 만 줄은 다음에 다시 본다.
/// </summary>
internal sealed class NativeTestProgressReader(string path) : IDisposable
{
    private readonly byte[] buffer = new byte[64 * 1024];
    private readonly List<byte> partial = [];
    private FileStream? stream;

    /// <summary>지난번 뒤에 끝난 줄을 차례로 읽는다. 파일이 아직 없으면 비어 있다. 모르는 줄은 그 앞의 줄을 모두 넘긴 뒤 <see cref="InvalidDataException"/>이다.</summary>
    public IEnumerable<NativeTestProgressLine> Read()
    {
        if (stream is null)
        {
            if (!File.Exists(path))
            {
                yield break;
            }

            stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        }

        for (int count; (count = stream.Read(buffer)) != 0;)
        {
            for (int index = 0; index < count; ++index)
            {
                if (buffer[index] != (byte)'\n')
                {
                    partial.Add(buffer[index]);
                    continue;
                }

                string line = Encoding.UTF8.GetString([.. partial]).TrimEnd('\r');
                partial.Clear();
                yield return Parse(line);
            }
        }
    }

    public void Dispose() => stream?.Dispose();

    private static NativeTestProgressLine Parse(string line)
    {
        string[] parts = line.Split(' ');
        return parts switch
        {
            ["START", var name] when name.Length != 0 => new(NativeTestEvent.Start, name, 0, 0),
            ["PASS", var name, var time] when Number(time, out long elapsed) => new(NativeTestEvent.Pass, name, elapsed, 0),
            ["FAIL", var name, var time, var failures] when Number(time, out long elapsed) && Number(failures, out long count) =>
                new(NativeTestEvent.Fail, name, elapsed, count),
            ["END", var cases, var failures] when Number(cases, out long count) && Number(failures, out _) => new(NativeTestEvent.End, "", 0, count),
            _ => throw new InvalidDataException($"Unknown line in the test progress file: {line}")
        };
    }

    private static bool Number(string text, out long value) => long.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out value);
}
