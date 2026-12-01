using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>
/// <c>record-blake3</c> 명령이다. bootstrap한 저장소 파일의 BLAKE3-256을 binary manifest의 현재 호스트 파일 항목에 <c>blake3</c>로
/// 기록한다(Docs/Design/ContentHash.ko.md 4.1.3절 — 엔진 도구 적재 검사의 신뢰 기준, 커밋한다). 본체는 <see cref="ThirdPartyBlake3Record.Record"/>다.
/// <list type="bullet">
/// <item>모든 대상 라이브러리의 저장소가 manifest의 파일 집합·크기·SHA-256과 맞고 고친 원문이 다시 읽혀야 쓴다. 하나라도 어긋나면 어떤
/// manifest도 바꾸지 않고 실패한다(bootstrap을 안내).</item>
/// <item>system 출처와 현재 호스트 항목이 없는 라이브러리는 건너뛴다. <c>--library</c>로 그런 라이브러리를 고르면 실패다.</item>
/// <item><c>--root</c>: 저장소 루트(기본 현재 디렉터리). <c>--library</c>: 한 라이브러리(폴더 이름). <c>--store</c>: 저장소 루트
/// (기본 <see cref="ThirdPartyStore.DefaultRoot"/>).</item>
/// </list>
/// 사용 예: <c>dotnet out/dotnet/bin/Rocks.Build.Cli/Debug/net10.0/Rocks.Build.Cli.dll record-blake3 --root .</c>
/// </summary>
internal static class ThirdPartyRecordBlake3Command
{
    /// <summary>명령 이름이다.</summary>
    public const string Name = "record-blake3";

    public static int Run(IReadOnlyDictionary<string, string> options)
    {
        string root = Path.GetFullPath(options.GetValueOrDefault("root", Directory.GetCurrentDirectory()));
        string storeRoot = options.TryGetValue("store", out string? store) ? Path.GetFullPath(store) : ThirdPartyStore.DefaultRoot();
        string host = ThirdPartyManifest.CurrentHostKey();
        int recorded = 0;
        IReadOnlyList<string> problems = ThirdPartyBlake3Record.Record(root, storeRoot, host, options.GetValueOrDefault("library"), line =>
        {
            ++recorded;
            Console.WriteLine($"record-blake3: {line}");
        });
        foreach (string problem in problems)
        {
            Console.Error.WriteLine($"record-blake3: {problem}");
        }

        if (problems.Count != 0)
        {
            Console.Error.WriteLine("record-blake3: no manifest was changed");
            return 1;
        }

        Console.WriteLine($"record-blake3 ({host}): {recorded} libraries");
        return 0;
    }
}
