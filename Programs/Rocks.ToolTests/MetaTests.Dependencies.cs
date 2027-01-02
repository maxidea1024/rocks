using System.Text.Json.Nodes;
using Rocks.MetaCompiler;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static partial class MetaTests
{
    // MetaCompiler 의존 기록·단계 보고(Docs/Design/BuildReuse 2.4·2.8절, 시험 T6).
    // T6-1: clang-cl·clang++는 -fsyntax-only·-ast-dump=json·표준 입력에서도 depfile을 쓰고 표준 입력은 적지 않는다(ClangInvocation).
    // T6-2·T6-4·T6-5: 실제 모듈 생성 한 번의 의존 기록에서 clang 실행 수와 depfile 수가 같고, 연 헤더·존재 확인이 있고, 자기 출력·검증
    // 임시 디렉터리·표준 입력은 없다. 단계 보고에 단계 시간과 clang 실행 수가 있다.
    // T6-3: depfile을 쓰지 않는 "컴파일러"는 RMC3200으로 거부된다.
    private static void RegisterDependencyRecords(MetaContext context)
    {
        var (suite, options, environment, generator, compiler) = context;
        suite.Add("Meta.ClangInvocationReadsDepfileFromStandardInput", async () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("include/Included.h", "struct Included { int value; };\n");
            string resolved = NativeEnvironment.FindExecutable(compiler, environment);
            bool clangCl = Path.GetFileNameWithoutExtension(resolved).Contains("clang-cl", StringComparison.OrdinalIgnoreCase);
            string include = temporary.FilePath("include");
            List<string> arguments = clangCl
                ? ["--no-default-config", "/nologo", "/TP", "/clang:-fsyntax-only", "/clang:-Xclang", "/clang:-ast-dump=json", "/I" + include, "-"]
                : ["-x", "c++", "-fsyntax-only", "-Xclang", "-ast-dump=json", "-I", include, "-"];
            MetaRunRecorder recorder = MetaRunRecorder.Begin();
            ProcessResult result = await ClangInvocation.RunAsync(new(resolved, arguments, temporary.Root, environment,
                "#include \"Included.h\"\nIncluded value;\n", TimeLimit: ProbeTimeLimit), clangCl);
            Verify.Equal(0, result.ExitCode, result.StdErr);
            string record = temporary.FilePath("record.json");
            recorder.WriteDependencyRecord(record);
            JsonNode document = JsonNode.Parse(File.ReadAllText(record))!;
            string[] files = [.. document["files"]!.AsArray().Select(node => node!.GetValue<string>())];
            Verify.That(document["clangRuns"]!.GetValue<int>() == 1 && document["depfiles"]!.GetValue<int>() == 1, "one clang run must read one depfile");
            Verify.That(files.Any(file => file.EndsWith("Included.h", StringComparison.OrdinalIgnoreCase)), "the opened header must be recorded: " + string.Join(", ", files));
            Verify.That(!files.Any(file => Path.GetFileName(file) is "-" or "<stdin>"), "standard input must not be recorded");
        });
        // 명령줄이 호스트 한도를 넘으면 응답 파일로 넘기고, 연 파일도 그대로 적는다.
        suite.Add("Meta.ClangInvocationPassesLongCommandsThroughResponseFile", async () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("마지막 폴더/Included.h", "struct Included { int value; };\n");
            string resolved = NativeEnvironment.FindExecutable(compiler, environment);
            bool clangCl = Path.GetFileNameWithoutExtension(resolved).Contains("clang-cl", StringComparison.OrdinalIgnoreCase);
            List<string> arguments = clangCl
                ? ["--no-default-config", "/nologo", "/TP", "/clang:-fsyntax-only", "/DNAME=\"a b\\\\c\""]
                : ["-x", "c++", "-fsyntax-only", "-DNAME=\"a b\\\\c\""];
            for (int index = 0; index < 400; ++index)
            {
                arguments.Add((clangCl ? "/I" : "-I") + temporary.FilePath($"{index:D3}-" + new string('d', 400)));
            }

            arguments.AddRange([(clangCl ? "/I" : "-I") + temporary.FilePath("마지막 폴더"), "-"]);
            Verify.That(ResponseFile.ExceedsHostLimit(resolved, arguments), "the command must exceed the limit");
            MetaRunRecorder recorder = MetaRunRecorder.Begin();
            ProcessResult result = await ClangInvocation.RunAsync(new(resolved, arguments, temporary.Root, environment,
                "#include \"Included.h\"\nstatic_assert(sizeof(NAME) == 6 && NAME[3] == '\\\\');\nIncluded value;\n", TimeLimit: ProbeTimeLimit), clangCl);
            Verify.Equal(0, result.ExitCode, result.StdErr);
            string record = temporary.FilePath("record.json");
            recorder.WriteDependencyRecord(record);
            Verify.That(JsonNode.Parse(File.ReadAllText(record))!["files"]!.AsArray().Any(node =>
                node!.GetValue<string>().EndsWith("Included.h", StringComparison.OrdinalIgnoreCase)), "the opened header must be recorded");
        });
        suite.Add("Meta.ClangInvocationRejectsMissingDepfile", async () =>
        {
            using TemporaryDirectory temporary = new();
            // 아무것도 쓰지 않고 성공하는 "컴파일러"다.
            ProcessSpec silent = OperatingSystem.IsWindows()
                ? new(Path.Combine(Environment.SystemDirectory, "cmd.exe"), ["/c", "exit", "0"], temporary.Root)
                : new("/bin/sh", ["-c", "exit 0"], temporary.Root);
            MetaRunRecorder.Begin();
            try
            {
                await ClangInvocation.RunAsync(silent, OperatingSystem.IsWindows());
                Verify.That(false, "a clang run without a dependency file was accepted");
            }
            catch (MetadataException error)
            {
                Verify.Equal(ClangInvocation.MissingDependenciesCode, error.Code, error.Message);
            }
        });
        // 치명 오류로 멈춘 실패 실행은 depfile을 쓰지 않는다(탐침이 출력 루트를 뺀 순서로 컴파일할 때 — 실측). 탐침 판정을 깨지 않고 결과를 그대로
        // 돌려주되, 그 실행의 의존 기록은 쓸 수 없다고 남긴다(빌드가 그 모듈을 기록하지 않는다).
        suite.Add("Meta.ClangInvocationMarksFailedRunWithoutDepfileUnrecordable", async () =>
        {
            using TemporaryDirectory temporary = new();
            ProcessSpec failing = OperatingSystem.IsWindows()
                ? new(Path.Combine(Environment.SystemDirectory, "cmd.exe"), ["/c", "exit", "1"], temporary.Root)
                : new("/bin/sh", ["-c", "exit 1"], temporary.Root);
            MetaRunRecorder recorder = MetaRunRecorder.Begin();
            ProcessResult result = await ClangInvocation.RunAsync(failing, OperatingSystem.IsWindows());
            Verify.Equal(1, result.ExitCode, "the failing run's exit code must be returned unchanged");
            string record = temporary.FilePath("record.json");
            recorder.WriteDependencyRecord(record);
            JsonNode document = JsonNode.Parse(File.ReadAllText(record))!;
            Verify.That(document["unrecordable"]?.GetValue<string>() is string reason && reason.Contains("no dependency file", StringComparison.Ordinal),
                "a failing run without a dependency file must make the record unusable");
            Verify.That(document["clangRuns"]!.GetValue<int>() == 1 && document["depfiles"]!.GetValue<int>() == 0, "the run must count without a depfile");
        });
        suite.Add("Meta.DependencyRecordCoversEveryClangRun", async () =>
        {
            using Probe probe = new(options, environment, generator, compiler);
            probe.WriteHeader("Extra.h", "#pragma once\nnamespace probe { struct Extra { int value = 0; }; }\n");
            string record = probe.HeaderPath("dependencies.json");
            string phases = probe.HeaderPath("phases.json");
            string source = Preamble.Replace("namespace probe {\n", "#include \"Extra.h\"\nnamespace probe {\n", StringComparison.Ordinal) +
                "ROCKS_CLASS()\nstruct Value : public rocks::Object {\nROCKS_PROPERTY() rocks::int32 count = 0;\n};\n}\n";
            await probe.GenerateAsync(source, extra: ["--dependency-record", record, "--phase-report", phases]);
            JsonNode document = JsonNode.Parse(File.ReadAllText(record))!;
            int runs = document["clangRuns"]!.GetValue<int>();
            Verify.That(runs >= 3 && runs == document["depfiles"]!.GetValue<int>(), $"clang runs ({runs}) and depfiles must match and cover AST, variant and probes");
            Verify.That(document["unrecordable"] is null, "a build-style run must be recordable");
            string[] files = [.. document["files"]!.AsArray().Select(node => node!.GetValue<string>())];
            Verify.That(files.Any(file => file.EndsWith("Extra.h", StringComparison.OrdinalIgnoreCase)), "a header included by the input must be recorded");
            string outputRoot = MetaCompilerArguments.OutputRoot(probe.HeaderPath(""));
            Verify.That(!files.Any(file => DirectoryPath.IsAtOrUnder(file, outputRoot)), "the run's own outputs must not be recorded");
            Verify.That(!files.Any(file => file.Contains(".rocks-meta-validation-", StringComparison.OrdinalIgnoreCase)), "validation staging must not be recorded");
            Verify.That(!files.Any(file => Path.GetFileName(file) is "-" or "<stdin>"), "standard input must not be recorded");
            Verify.That(document["probes"]!.AsArray().Count != 0, "the include binding and header resolution probes must be recorded");
            // 모듈 public 헤더 열거는 불완전한 NATIVE 대상이 있을 때만 돈다(CompilerDriver.ModulePublicHeaders — 이 원본에는 없다). 있으면 결과까지
            // 적혀야 한다.
            Verify.That(document["enumerations"]!.AsArray().All(node => node!["results"] is JsonArray), "every enumeration must carry its results");
            JsonNode report = JsonNode.Parse(File.ReadAllText(phases))!;
            JsonObject phaseTimes = report["phases"]!.AsObject();
            foreach (string phase in new[] { "environment", "ast", "game-ast", "probes", "validate", "write" })
            {
                Verify.That(phaseTimes.ContainsKey(phase), "phase report misses " + phase);
            }

            Verify.Equal(runs, report["clangRuns"]!.GetValue<int>(), "phase report clang runs");
            // MCS0 세부 계측(Docs/Design/MetaCompilerSpeed.ko.md 3절): 형식 판 2, 두 해석의 순회별 시간, JSON 크기·노드 수, 경로 정규화. 생성 코드
            // 서식은 없다(ReflectionHeaderParser HPD16).
            Verify.Equal(2, report["format"]!.GetValue<int>(), "phase report format");
            JsonObject timings = report["timings"]!.AsObject();
            foreach (string measure in new[] { "parse", "game-parse" })
            {
                foreach (string pass in new[] { "json", "indexLocations", "indexRecords", "indexClosure", "bindPrefixMarkers", "validateAnnotationPlacement", "visit" })
                {
                    Verify.That(timings.ContainsKey(measure + "." + pass), "phase report misses timing " + measure + "." + pass);
                }
            }

            foreach (string timing in new[] { "parse.editorOnlyPlacement", "game.clang", "game.compareVariants", "canonicalPath" })
            {
                Verify.That(timings.ContainsKey(timing), "phase report misses timing " + timing);
            }

            JsonObject counts = report["counts"]!.AsObject();
            long located = counts["parse.locatedNodes"]!.GetValue<long>();
            long own = counts["parse.moduleNodes"]!.GetValue<long>();
            Verify.That(counts["parse.characters"]!.GetValue<long>() > 0 && own > 0 && own < located,
                $"the module's own nodes must be a nonempty part of the located nodes ({own} of {located})");
            Verify.That(!timings.ContainsKey("format.processes"), "generated code is not formatted (HPD16)");
            Verify.That(counts["canonicalPath.resolves"]!.GetValue<long>() > 0, "canonical path resolutions are counted");
        });
    }
}
