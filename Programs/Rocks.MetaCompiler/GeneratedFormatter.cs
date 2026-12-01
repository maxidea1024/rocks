using System.Globalization;
using System.Text;
using Rocks.Tooling.Common;

namespace Rocks.MetaCompiler;

/// <summary>
/// 생성물을 clang-format으로 서식한다(Docs/Design/MetaCompilerSpeed.ko.md 4절 MCS1). 파일마다 프로세스를 띄우지 않고, 서식 전 생성물을 임시
/// 디렉터리에 쓴 뒤 크기가 고르게 나눈 묶음마다 <c>clang-format -i --files=&lt;목록&gt;</c> 프로세스 하나를 동시에 띄운다.
/// <list type="bullet">
/// <item>파일은 <c>&lt;임시&gt;/&lt;순번&gt;/Metadata.h</c>(생성 소스는 <c>Metadata.cpp</c>)다. 예전 표준 입력 방식의 <c>--assume-filename</c>과 같은
/// 이름이라 서식 결과가 같고, 경로 길이가 생성물 깊이에 따라 늘지 않는다.</item>
/// <item>임시 디렉터리는 짧은 경로(빌드는 시스템 임시 디렉터리)에 둔다. clang-format(LLVM 21)은 목록·대상 경로가 260자 언저리를 넘으면 목록을 읽지
/// 못하고 표준 입력으로 넘어간다(실측 2026-12-01 — 작업 사본 출력 폴더 아래에서 실패). 경로가 <see cref="MaximumPathLength"/>를 넘으면 실행 전에
/// 오류다.</item>
/// <item>어느 묶음이든 실패(종료 코드 0이 아님, stderr에 <c>warning:</c>)하면 모든 결과를 버리고 RMC3100이다. 메시지의 임시 경로는 생성물 경로로
/// 바꾼다.</item>
/// <item>임시 디렉터리는 의존 기록에서 빼고(<see cref="MetaRunRecorder.Exclude"/>) 끝나면 지운다.</item>
/// </list>
/// </summary>
internal static class GeneratedFormatter
{
    /// <summary>임시 디렉터리 이름의 앞부분이다. 빌드의 의존 경로 규칙이 이 이름을 검증 임시 경로로 본다(Docs/Design/BuildReuse 2.4절).</summary>
    public const string StagingPrefix = "rocks-fmt-";

    /// <summary>clang-format에 넘기는 목록·대상 경로의 최대 길이다(Windows MAX_PATH 260보다 여유를 둔다 — 위 실측).</summary>
    public const int MaximumPathLength = 240;

    /// <summary>묶음 하나의 최소 파일 수다. 작은 모듈은 프로세스 하나로 끝낸다(기동 비용 약 40 ms — MetaCompilerSpeed 1.2절).</summary>
    public const int MinimumFilesPerBatch = 16;

    // 파일 하나에 허용하는 서식 시간이다(예전 파일별 프로세스의 제한과 같다). 묶음 제한은 파일 수만큼 늘린다.
    private static readonly TimeSpan TimeoutPerFile = TimeSpan.FromSeconds(30);

    /// <summary>서식할 생성물 하나다. Name은 오류 메시지에 쓰는 생성물 경로다.</summary>
    public readonly record struct Item(string Name, string Text, bool Source);

    /// <summary>
    /// items를 서식해 같은 순서로 돌려준다(줄 끝은 LF). stagingParent 아래에 임시 디렉터리를 만든다. jobs는 동시에 띄울 최대 프로세스 수다.
    /// </summary>
    /// <exception cref="MetadataException">clang-format이 실패했거나 경고를 냈거나 결과 파일이 비었다(RMC3100).</exception>
    public static async Task<string[]> FormatAsync(string formatter, string styleFile, IReadOnlyList<Item> items, string stagingParent, int jobs,
        string root, IReadOnlyDictionary<string, string?> environment)
    {
        if (items.Count == 0)
        {
            return [];
        }

        MetaRunRecorder? recorder = MetaRunRecorder.Current;
        string staging = Path.Combine(stagingParent, StagingPrefix + Guid.NewGuid().ToString("N")[..16]);
        // 가장 긴 경로는 대상 파일(<임시>\<순번>\Metadata.cpp)과 목록(<임시>\batch-<n>.txt)이다.
        int longest = Path.Combine(staging, "000000", "Metadata.cpp").Length;
        if (longest > MaximumPathLength)
        {
            throw new MetadataException($"clang-format staging path is too long ({longest} characters > {MaximumPathLength}): {staging}", "RMC3100",
                "Point TEMP (or TMPDIR) at a shorter directory; clang-format cannot read longer list or file paths on Windows.");
        }

        recorder?.Exclude(staging);
        UTF8Encoding utf8 = new(false, true);
        try
        {
            string[] paths = new string[items.Count];
            for (int index = 0; index < items.Count; ++index)
            {
                string directory = Path.Combine(staging, index.ToString("D6", CultureInfo.InvariantCulture));
                Directory.CreateDirectory(directory);
                paths[index] = Path.Combine(directory, items[index].Source ? "Metadata.cpp" : "Metadata.h");
                File.WriteAllBytes(paths[index], utf8.GetBytes(items[index].Text));
            }

            List<int>[] batches = Partition(items, jobs);
            string[] lists = [.. batches.Select((_, number) => Path.Combine(staging, "batch-" + number.ToString(CultureInfo.InvariantCulture) + ".txt"))];
            long start = System.Diagnostics.Stopwatch.GetTimestamp();
            ProcessResult[] results = await Task.WhenAll(batches.Select(async (batch, number) =>
            {
                File.WriteAllText(lists[number], string.Concat(batch.Select(index => paths[index] + "\n")), utf8);
                return await ProcessRunner.RunAsync(new(formatter, ["--style=file:" + styleFile, "-i", "--files=" + lists[number]], root, environment,
                    Timeout: TimeoutPerFile * batch.Count));
            }));
            recorder?.AddCount("format.processes", batches.Length);
            recorder?.AddTime("format.processes", System.Diagnostics.Stopwatch.GetTimestamp() - start);
            for (int number = 0; number < batches.Length; ++number)
            {
                ProcessResult result = results[number];
                if (result.ExitCode != 0 || result.StdErr.Contains("warning:", StringComparison.OrdinalIgnoreCase))
                {
                    string message = result.StdErr;
                    foreach (int index in batches[number])
                    {
                        message = message.Replace(paths[index], items[index].Name, StringComparison.OrdinalIgnoreCase);
                    }

                    // 목록 파일을 읽지 못하면 clang-format은 표준 입력으로 넘어가 "-i" 오류만 낸다. 원인을 좁히도록 목록 상태를 함께 싣는다.
                    string first = paths[batches[number][0]];
                    message += $" [batch list {lists[number]} ({lists[number].Length} chars, exists {File.Exists(lists[number])}, " +
                        $"{batches[number].Count} files; first {first} ({first.Length} chars, exists {File.Exists(first)})]";
                    throw new MetadataException($"clang-format failed (exit code {result.ExitCode}): {message}", "RMC3100",
                        "Fix the formatter/style error without suppressing diagnostics.");
                }
            }

            string[] formatted = new string[items.Count];
            for (int index = 0; index < items.Count; ++index)
            {
                string text = File.ReadAllText(paths[index], utf8);
                if (text.Length == 0 && items[index].Text.Length != 0)
                {
                    throw new MetadataException("clang-format produced an empty file for " + items[index].Name, "RMC3100",
                        "Check the pinned clang-format executable; it must rewrite every listed file in place.");
                }

                formatted[index] = text.Replace("\r\n", "\n", StringComparison.Ordinal);
            }

            return formatted;
        }
        finally
        {
            if (Directory.Exists(staging))
            {
                Directory.Delete(staging, true);
            }
        }
    }

    // 묶음 수는 min(jobs, ceil(파일 수 / MinimumFilesPerBatch))이고, 큰 파일부터 가장 가벼운 묶음에 넣는다(같으면 앞 묶음 — 결정적). 묶음 안
    // 순서는 생성물 순서다.
    private static List<int>[] Partition(IReadOnlyList<Item> items, int jobs)
    {
        int count = Math.Clamp((items.Count + MinimumFilesPerBatch - 1) / MinimumFilesPerBatch, 1, Math.Max(1, jobs));
        List<int>[] batches = [.. Enumerable.Range(0, count).Select(_ => new List<int>())];
        long[] load = new long[count];
        foreach (int index in Enumerable.Range(0, items.Count).OrderByDescending(index => items[index].Text.Length).ThenBy(index => index))
        {
            int lightest = 0;
            for (int number = 1; number < count; ++number)
            {
                if (load[number] < load[lightest])
                {
                    lightest = number;
                }
            }

            batches[lightest].Add(index);
            load[lightest] += items[index].Text.Length;
        }

        foreach (List<int> batch in batches)
        {
            batch.Sort();
        }

        return batches;
    }
}
