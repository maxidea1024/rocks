using Rocks.MetaCompiler;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static partial class MetaTests
{
    // 생성물 묶음 서식(Docs/Design/MetaCompilerSpeed.ko.md 4절 MCS1).
    // 1. 묶음 결과가 예전 파일별 표준 입력 서식(--assume-filename)과 byte 단위로 같다 — 묶음 하나(jobs 1)와 여럿(jobs 4) 모두.
    // 2. 서식 실패(잘못된 style)는 RMC3100이고, 임시 디렉터리는 성공·실패 모두 남지 않는다.
    // 3. 임시 경로가 MaximumPathLength를 넘으면 clang-format을 띄우기 전에 RMC3100이다(긴 경로의 목록을 clang-format이 읽지 못하고 표준 입력으로
    //    넘어가던 실측 — GeneratedFormatter).
    private const int FormatterSampleCount = 40;

    private const int FormatterSeveralJobs = 4;

    private static void RegisterGeneratedFormatter(MetaContext context)
    {
        var (suite, options, environment, generator, compiler) = context;
        string Formatter() => NativeEnvironment.FindExecutable(
            environment.TryGetValue("ROCKS_CLANG_FORMAT", out string? configured) && configured is { Length: > 0 } ? configured : "clang-format", environment);
        string style = Path.Combine(Path.GetDirectoryName(generator)!, ".clang-format");

        // 생성물 모양의 서식 전 원문이다(긴 줄·중괄호·include 순서 — 서식 도구가 실제로 바꾸는 것). 짝수는 헤더, 홀수는 소스다.
        static GeneratedFormatter.Item Sample(int index) => new($"Generated/Module/Type{index}.generated.{(index % 2 == 0 ? "h" : "cpp")}",
            $"#include <Meta/TypeSchema.h>\n#include <Core/Result.h>\nnamespace rocks::generated{{ struct Type{index}Info{{ static constexpr int values[]={{{string.Join(",", Enumerable.Range(0, index + 3))}}}; int Field(int a,int b) const {{ if(a>b){{return a;}} return b+{index}; }} }}; }}\n",
            index % 2 != 0);

        suite.Add("Meta.GeneratedFormatterMatchesPerFileFormatting", async () =>
        {
            using TemporaryDirectory temporary = new();
            string formatter = Formatter();
            GeneratedFormatter.Item[] items = [.. Enumerable.Range(0, FormatterSampleCount).Select(Sample)];
            string[] expected = new string[items.Length];
            for (int index = 0; index < items.Length; ++index)
            {
                ProcessResult single = await ProcessRunner.RunAsync(new(formatter,
                    ["--style=file:" + style, "--assume-filename=" + (items[index].Source ? "Metadata.cpp" : "Metadata.h")], temporary.Root, environment,
                    items[index].Text, ProbeTimeout));
                Verify.Equal(0, single.ExitCode, single.StdErr);
                expected[index] = single.StdOut.Replace("\r\n", "\n", StringComparison.Ordinal);
            }

            foreach (int jobs in new[] { 1, FormatterSeveralJobs })
            {
                MetaRunRecorder recorder = MetaRunRecorder.Begin();
                string[] formatted = await GeneratedFormatter.FormatAsync(formatter, style, items, temporary.Root, jobs, temporary.Root, environment);
                for (int index = 0; index < items.Length; ++index)
                {
                    Verify.Equal(expected[index], formatted[index], $"jobs {jobs}: {items[index].Name} differs from per-file formatting");
                }

                Verify.That(!Directory.EnumerateDirectories(temporary.Root, GeneratedFormatter.StagingPrefix + "*").Any(), "the staging directory must be removed");
                string phases = temporary.FilePath($"phases-{jobs}.json");
                recorder.WritePhaseReport(phases);
                long processes = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(phases))!["counts"]!["format.processes"]!.GetValue<long>();
                long batches = Math.Min(jobs, (FormatterSampleCount + GeneratedFormatter.MinimumFilesPerBatch - 1) / GeneratedFormatter.MinimumFilesPerBatch);
                Verify.Equal(batches, processes, $"jobs {jobs}: one clang-format process per batch");
            }
        });
        suite.Add("Meta.GeneratedFormatterRejectsFormatterFailure", async () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("broken.clang-format", "NotAClangFormatOption: true\n");
            GeneratedFormatter.Item[] items = [.. Enumerable.Range(0, FormatterSampleCount).Select(Sample)];
            MetadataException? failure = null;
            try
            {
                await GeneratedFormatter.FormatAsync(Formatter(), temporary.FilePath("broken.clang-format"), items, temporary.Root, FormatterSeveralJobs,
                    temporary.Root, environment);
            }
            catch (MetadataException error)
            {
                failure = error;
            }

            Verify.That(failure is { Code: "RMC3100" }, "a formatter failure must be RMC3100: " + failure?.Message);
            Verify.That(!Directory.EnumerateDirectories(temporary.Root, GeneratedFormatter.StagingPrefix + "*").Any(), "the staging directory must be removed after a failure");
        });
        suite.Add("Meta.GeneratedFormatterRejectsLongStagingPath", async () =>
        {
            using TemporaryDirectory temporary = new();
            string parent = Path.Combine(temporary.Root, new string('p', GeneratedFormatter.MaximumPathLength));
            MetadataException? failure = null;
            try
            {
                await GeneratedFormatter.FormatAsync(Formatter(), style, [Sample(0)], parent, 1, temporary.Root, environment);
            }
            catch (MetadataException error)
            {
                failure = error;
            }

            Verify.That(failure is { Code: "RMC3100" } && failure.Message.Contains("too long", StringComparison.Ordinal),
                "a staging path over the limit must be rejected before clang-format runs: " + failure?.Message);
            Verify.That(!Directory.Exists(parent), "nothing is created under a rejected staging path");
        });
    }
}
