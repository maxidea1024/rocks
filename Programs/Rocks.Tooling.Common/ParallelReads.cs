using System.Runtime.ExceptionServices;

namespace Rocks.Tooling.Common;

/// <summary>
/// 작은 파일과 폴더를 많이 여는 일을 나란히 한다. 비용은 CPU가 아니라 여는 동안의 기다림이다(백신 같은 디스크 필터가 있으면 하나에 수 ms).
/// 그래서 동시에 여는 수는 CPU 수와 상관없이 정해 둔다.
/// </summary>
public static class ParallelReads
{
    private const int Degree = 8;

    /// <summary>
    /// 0부터 count-1까지 body를 나란히 부르고 모두 끝나면 돌아온다. 오류는 묶지(AggregateException) 않고 하나를 원래 종류로 던진다.
    /// 사용 예: <c>ParallelReads.For(paths.Length, index => contents[index] = File.ReadAllBytes(paths[index]));</c>
    /// </summary>
    /// <param name="count">부를 횟수.</param>
    /// <param name="body">index를 받는 일. 여러 스레드에서 불리므로 자기 index의 칸에만 쓴다.</param>
    public static void For(int count, Action<int> body)
    {
        try
        {
            Parallel.For(0, count, new ParallelOptions { MaxDegreeOfParallelism = Degree }, body);
        }
        catch (AggregateException error)
        {
            ExceptionDispatchInfo.Capture(error.Flatten().InnerExceptions[0]).Throw();
        }
    }

    /// <summary>starts와 그 아래 폴더를 한 단계씩 나란히 훑는다. 들르는 순서는 정해져 있지 않다.</summary>
    /// <param name="starts">시작할 폴더.</param>
    /// <param name="visit">폴더 하나를 읽고 더 들어갈 폴더를 돌려주는 일. 여러 스레드에서 불린다.</param>
    public static void Walk(IEnumerable<string> starts, Func<string, IReadOnlyList<string>> visit)
    {
        string[] level = [.. starts];
        while (level.Length != 0)
        {
            string[] current = level;
            var children = new IReadOnlyList<string>[current.Length];
            For(current.Length, index => children[index] = visit(current[index]));
            level = [.. children.SelectMany(child => child)];
        }
    }
}
