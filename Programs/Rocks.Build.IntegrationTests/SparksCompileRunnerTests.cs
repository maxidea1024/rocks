using System.Text.Json;
using Rocks.Build;
using Rocks.Build.Cli;
using Rocks.Build.Rules;

namespace Rocks.Build.IntegrationTests;

// Sparks compile action 시험이다(Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.86절 EI6d2). 패키지 뿌리 찾기(빼는 곳·출력·SDK 아래 제외, 뿌리 아래로
// 내려가지 않음, 정렬, 프로젝트 뿌리 패키지·링크 오류), 도구 인자, 도구·SDK schema·게임 schema 없음 오류, 패키지가 없을 때 도구 없이 성공, sparks
// 명령이 native 빌드 없이 게임 schema 검사에 닿는 것을 본다. SparksCli 경로를 주면 실제 도구로 발급·Release 거부·빈 프로그램도 본다.
// JSON 모드·은퇴(36-EI6f4.ko.md 32.114·32.116절)는 인자·result 읽기·옵션 검사와, 실제 도구로 모든 줄이 JSON인지·은퇴 성공·거부를 본다.
internal static class SparksCompileRunnerTests
{
    // 발급 대기 ID가 있는 패키지(full profile — Door의 @save 필드와 클래스)와 그 엔진 schema다.
    private const string EngineSchema = """
        { "format": 1, "package": "Rocks", "module": "Engine", "types": [
        { "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true },
        { "name": "Component", "id": "5a7e0000000000000000000000000002", "kind": "object", "fields": [ { "name": "Owner", "id": "5a7e0000000000000000000000000201", "type": "Actor" } ] },
        { "name": "ScriptableComponent", "id": "5a7e0000000000000000000000000003", "kind": "object", "base": "Component", "scriptExtensible": true }
        ] }
        """;
    private const string PackageManifest = "{ name: \"Game\", sparks: 1, profile: \"full\" }\n";
    private const string DoorSource = "class Door : ScriptableComponent {\n    @save var Open = false;\n}\n";
    // Open을 지운 Door다(manifest의 Open 항목이 S1005가 된다).
    private const string DoorWithoutOpen = "class Door : ScriptableComponent {\n}\n";
    private const string OpenEntry = "field:Game/Door.Door.Open";
    private const string ProjectDescriptor = "{\n  \"fileVersion\": 1,\n  \"engineVersion\": \"0.1\"\n}\n";
    private const string DictionaryNotice = "Sparks: no literal dictionary; Tag, Action, CVar and Asset literals are checked when the module links";

    public static async Task RunAsync(string? tool)
    {
        string root = Path.Combine(Path.GetTempPath(), "Rocks sparks compile 한글 " + Guid.NewGuid().ToString("N"));
        try
        {
            PackageRoots(Path.Combine(root, "roots"));
            Arguments();
            await ErrorsAsync(Path.Combine(root, "errors"));
            await RunnerCancelSignalTests.RunAsync(Path.Combine(root, "cancel"));
            if (tool is not null)
            {
                await RealToolAsync(Path.Combine(root, "tool"), Path.GetFullPath(tool));
            }

            Console.WriteLine(tool is null ? "PASS Sparks compile runner (without SparksCli)" : "PASS Sparks compile runner (with SparksCli)");
        }
        finally
        {
            if (Directory.Exists(root))
            {
                Directory.Delete(root, recursive: true);
            }
        }
    }

    private static void PackageRoots(string root)
    {
        string project = Path.Combine(root, "Game");
        string output = Path.Combine(project, "Build", "Output");
        string sdk = Path.Combine(project, "Sdk");
        Write(project, "Scripts/Ai/SparksPackage.json5", PackageManifest);
        Write(project, "Scripts/Ai/Nested/SparksPackage.json5", PackageManifest);
        Write(project, "Plugins/Weapons/Sparks/SparksPackage.json5", PackageManifest);
        Write(project, "Content/Ui/SparksPackage.json5", PackageManifest);
        Write(project, ".hidden/Pkg/SparksPackage.json5", PackageManifest);
        Write(project, "Scripts/.git/SparksPackage.json5", PackageManifest);
        Write(project, "out/Copy/SparksPackage.json5", PackageManifest);
        Write(project, "Saved/Copy/SparksPackage.json5", PackageManifest);
        // Intermediate/는 편집기가 실행 중에 쓰는 곳이라 게임 입력이 아니다(32.91절 f3r-D2).
        Write(project, "Intermediate/Copy/SparksPackage.json5", PackageManifest);
        // 최상위만 빠진다: 하위 폴더 이름이 Intermediate인 패키지는 찾는다.
        Write(project, "Content/Intermediate/SparksPackage.json5", PackageManifest);
        Write(project, "Build/Output/Copy/SparksPackage.json5", PackageManifest);
        Write(project, "Sdk/Templates/SparksPackage.json5", PackageManifest);
        IReadOnlyList<string> roots = SparksCompileRunner.PackageRoots(project, output, sdk);
        string[] expected = [Path.Combine(project, "Content", "Intermediate"), Path.Combine(project, "Content", "Ui"), Path.Combine(project, "Plugins", "Weapons", "Sparks"), Path.Combine(project, "Scripts", "Ai")];
        Require(roots.SequenceEqual(expected.Order(StringComparer.Ordinal)),
            "package roots are " + string.Join(", ", roots) + "; expected " + string.Join(", ", expected));
        Require(SparksCompileRunner.PackageRoots(Path.Combine(project, "Plugins"), output, sdk).Count == 1, "a project folder below the packages finds one root");

        // 프로젝트 뿌리가 패키지면 오류다.
        string rooted = Path.Combine(root, "Rooted");
        Write(rooted, "SparksPackage.json5", PackageManifest);
        Throws<ArgumentException>(() => SparksCompileRunner.PackageRoots(rooted, Path.Combine(rooted, "out"), sdk),
            "the project root is a Sparks package; put the Sparks packages in folders below the project, such as Scripts/.");

        // 링크는 따라가지 않고 거부한다.
        string linked = Path.Combine(root, "Linked");
        string target = Path.Combine(root, "LinkTarget");
        Write(target, "SparksPackage.json5", PackageManifest);
        Directory.CreateDirectory(linked);
        MakeLink(Path.Combine(linked, "Scripts"), target);
        Throws<IOException>(() => SparksCompileRunner.PackageRoots(linked, Path.Combine(linked, "out"), sdk), "Sparks package discovery cannot follow links: ");

        // 링크인 manifest 파일도 거부한다(파일 symlink는 Windows에서 권한이 필요하므로 만들 수 있을 때만 본다).
        string fileLinked = Path.Combine(root, "FileLinked");
        string manifestTarget = Write(root, "ManifestTarget/SparksPackage.json5", PackageManifest);
        Directory.CreateDirectory(Path.Combine(fileLinked, "Scripts"));
        if (TryMakeFileLink(Path.Combine(fileLinked, "Scripts", "SparksPackage.json5"), manifestTarget))
        {
            Throws<IOException>(() => SparksCompileRunner.PackageRoots(fileLinked, Path.Combine(fileLinked, "out"), sdk),
                "Sparks package discovery cannot follow links: ");
        }
        // 링크 자체만 지운다(재귀 삭제는 junction을 따라가지 못한다).
        Directory.Delete(Path.Combine(linked, "Scripts"));
        Console.WriteLine("PASS Sparks package roots");
    }

    private static void Arguments()
    {
        string output = Path.Combine("G", "out", "windows-game-development");
        string[] schemas = [Path.Combine("S", "Schema"), Path.Combine(output, "Metadata")];
        string[] roots = [Path.Combine("G", "Scripts")];
        IReadOnlyList<string> issuing = SparksCompileRunner.Arguments(output, schemas, true, roots);
        string[] expected =
        [
            "build", "--schema", schemas[0], "--schema", schemas[1], "--out", Path.Combine(output, "Sparks", "Modules"),
            "--program", Path.Combine(output, "Sparks", "Program.sparkprogram.json"), "--issue-ids", roots[0]
        ];
        Require(issuing.SequenceEqual(expected), "SparksCli arguments are " + string.Join(" ", issuing));
        Require(!SparksCompileRunner.Arguments(output, schemas, false, roots).Contains("--issue-ids"), "--issue-ids only when issuing");
        Require(SparksCompileRunner.Arguments(output, [], false, []).SequenceEqual(["build", "--out", expected[6], "--program", expected[8]]),
            "an empty program passes no schema and no path");
        // 타깃 종류의 뺄 코드다(SparksLanguage 14.7절). 빈 프로그램도 같은 값을 적는다.
        Require(SparksCompileRunner.Arguments(output, schemas, true, roots, strip: SparksCompileRunner.StripSide(TargetType.Client)).SequenceEqual(
            [.. expected[..9], "--strip", "server", .. expected[9..]]), "a Client target leaves out server code");
        Require(SparksCompileRunner.Arguments(output, [], false, [], strip: SparksCompileRunner.StripSide(TargetType.Server)).SequenceEqual(
            ["build", "--out", expected[6], "--program", expected[8], "--strip", "client"]), "a Server target leaves out client code");
        // 디버거가 볼 지역 변수를 남기는 구성이다(SparksDebugger 3절).
        Require(SparksCompileRunner.Arguments(output, schemas, true, roots, keepLocals: true).SequenceEqual(
            [.. expected[..9], "--keep-locals", .. expected[9..]]), "a debuggable build keeps local variables");
        // source eval을 담는 실행 파일의 선언 묶음이다(SparksRelease 8.1절).
        Require(SparksCompileRunner.Arguments(output, schemas, true, roots, declarations: true).SequenceEqual(
            [.. expected[..9], "--declarations", .. expected[9..]]), "a build that allows source eval writes the declarations");
        (ScriptEvalPolicy Policy, NativeConfiguration Configuration, bool Expected)[] table =
        [
            (ScriptEvalPolicy.Off, NativeConfiguration.Debug, false), (ScriptEvalPolicy.Off, NativeConfiguration.Development, false),
            (ScriptEvalPolicy.Off, NativeConfiguration.Release, false), (ScriptEvalPolicy.DevOnly, NativeConfiguration.Debug, true),
            (ScriptEvalPolicy.DevOnly, NativeConfiguration.Development, true), (ScriptEvalPolicy.DevOnly, NativeConfiguration.Release, false),
            (ScriptEvalPolicy.On, NativeConfiguration.Debug, true), (ScriptEvalPolicy.On, NativeConfiguration.Development, true),
            (ScriptEvalPolicy.On, NativeConfiguration.Release, true)
        ];
        foreach ((ScriptEvalPolicy policy, NativeConfiguration configuration, bool allowed) in table)
        {
            Require(new ScriptPolicies(policy).AllowsEval(configuration) == allowed, $"{policy} in {configuration}");
        }

        // 편집기 저장은 앞 목록을 따른다. 목록이 없거나 깨졌으면 정책의 기본이다.
        string saved = Directory.CreateTempSubdirectory("rocks-sparks-list-").FullName;
        try
        {
            Require(SparksCompileRunner.KeepsDeclarations(saved, NativeConfiguration.Development) &&
                !SparksCompileRunner.KeepsDeclarations(saved, NativeConfiguration.Release), "without a list the default policy decides");
            string list = SparksCompileRunner.ProgramFile(saved);
            Directory.CreateDirectory(Path.GetDirectoryName(list)!);
            File.WriteAllText(list, "{\"format\": 1, \"declarations\": {}, \"modules\": []}");
            Require(SparksCompileRunner.KeepsDeclarations(saved, NativeConfiguration.Release), "a list with declarations keeps them");
            File.WriteAllText(list, "{\"format\": 1, \"modules\": []}");
            Require(!SparksCompileRunner.KeepsDeclarations(saved, NativeConfiguration.Development), "a list without declarations stays without them");
            File.WriteAllText(list, "{");
            Require(SparksCompileRunner.KeepsDeclarations(saved, NativeConfiguration.Development), "an unreadable list falls back to the default policy");
        }
        finally
        {
            Directory.Delete(saved, recursive: true);
        }

        foreach (TargetType kind in (TargetType[])[TargetType.Game, TargetType.Editor, TargetType.Program])
        {
            Require(SparksCompileRunner.StripSide(kind) is null, $"{kind} leaves out nothing");
        }

        foreach (NativeConfiguration configuration in Enum.GetValues<NativeConfiguration>())
        {
            Require(SparksCompileRunner.IssuesIds(configuration) == (configuration != NativeConfiguration.Release), $"{configuration} issue rule");
            Require(SparksCompileRunner.KeepsLocals(configuration) == (configuration != NativeConfiguration.Release), $"{configuration} keep-locals rule");
        }

        Require(SparksCompileRunner.SdkSchemaFolder("S", NativeConfiguration.Debug, SdkVariant.Game) == Path.Combine("S", "Configurations", "Debug", "Sparks", "Schema") &&
            SparksCompileRunner.SdkSchemaFolder("S", NativeConfiguration.Debug, SdkVariant.Editor) == Path.Combine("S", "Configurations", "Debug", "Editor", "Sparks", "Schema") &&
            SparksCompileRunner.SdkSchemaFolder("S", NativeConfiguration.Debug, SdkVariant.Server) == Path.Combine("S", "Configurations", "Debug", "Server", "Sparks", "Schema"),
            "SDK schema folders follow the variant layout");
        Require(SparksCompileRunner.StepLine("0 errors in 2 modules\r\nwrote 1 of 2 modules\r\nprogram changed\r\n", 12, 3) ==
            "Sparks: wrote 1 of 2 modules, program changed, 12 ms (package discovery 3 ms)", "step line");
        Throws<InvalidOperationException>(() => SparksCompileRunner.StepLine("0 errors in 2 modules\nwrote 1 of 2 modules\n", 0, 0),
            "The Sparks compiler did not report the written modules and the program.");

        // JSON 모드 인자와 result 읽기다(32.114절 b-D3·b-D4, 32.116절 M2 — ids는 늘 --json).
        Require(SparksCompileRunner.Arguments(output, schemas, true, roots, json: true).SequenceEqual(["build", "--json", .. expected[1..]]),
            "JSON build arguments");
        string[] entries = [OpenEntry, "type:Game/Door.Door"];
        Require(SparksCompileRunner.RetireArguments(schemas, entries, roots).SequenceEqual(
            ["ids", "--json", "--retire", entries[0], "--retire", entries[1], "--schema", schemas[0], "--schema", schemas[1], roots[0]]),
            "retire arguments are " + string.Join(" ", SparksCompileRunner.RetireArguments(schemas, entries, roots)));
        const string Progress = "{\"kind\":\"progress\",\"stage\":\"write\",\"done\":1,\"total\":1}";
        const string BuildResult = "{\"kind\":\"result\",\"command\":\"build\",\"diagnostics\":0,\"modules\":2,\"written\":1,\"program\":\"unchanged\",\"removed\":0}";
        Require(SparksCompileRunner.StepLineFromResult([Progress, BuildResult], 12, 3) ==
            "Sparks: wrote 1 of 2 modules, program unchanged, 12 ms (package discovery 3 ms)", "JSON step line");
        Throws<InvalidOperationException>(() => SparksCompileRunner.StepLineFromResult([Progress], 0, 0),
            "The Sparks compiler did not write the build result line.");
        Throws<InvalidOperationException>(() => SparksCompileRunner.StepLineFromResult(
            ["{\"kind\":\"result\",\"command\":\"build\",\"diagnostics\":0,\"modules\":2,\"written\":1}"], 0, 0),
            "The Sparks compiler did not report the written modules and the program.");
        const string IdsResult = "{\"kind\":\"result\",\"command\":\"ids\",\"diagnostics\":1,\"modules\":2,\"issued\":0,\"renamed\":0,\"retired\":2}";
        Require(SparksCompileRunner.RetiredCountOrNull([Progress, IdsResult]) == 2, "retired count");
        Require(SparksCompileRunner.RetiredCountOrNull([Progress]) is null, "no ids result line is no count");
        Require(SparksCompileRunner.RetiredCountOrNull([BuildResult]) is null, "a build result is not an ids result");
        Require(SparksCompileRunner.RetireSucceeded([IdsResult], 2) && !SparksCompileRunner.RetireSucceeded([IdsResult], 3) &&
            !SparksCompileRunner.RetireSucceeded([Progress], 0), "retiring succeeds only when every requested entry is retired");
        Require(SparksRunOutput.LogLine("error", "a \"b\" 한글\n") == "{\"kind\":\"log\",\"level\":\"error\",\"message\":\"a \\\"b\\\" 한글\\n\"}",
            "log line " + SparksRunOutput.LogLine("error", "a \"b\" 한글\n"));

        // JSON 모드 도구 stderr: note 줄은 info, 나머지는 error다(32.116절 N3). 글 모드는 표준 오류에 그대로다.
        var json = new SparksRunOutput(json: true);
        string noted = Capture(() =>
        {
            json.ToolErrorLine("sparks: note: C:/Game/Content: a link outside the Sparks packages is not followed");
            json.ToolErrorLine("sparks: something failed");
        });
        Require(noted == SparksRunOutput.LogLine("info", "sparks: note: C:/Game/Content: a link outside the Sparks packages is not followed") +
            Environment.NewLine + SparksRunOutput.LogLine("error", "sparks: something failed") + Environment.NewLine, "JSON tool error lines: " + noted);
        Require(Capture(() => new SparksRunOutput(json: false).ToolErrorLine("sparks: note: x")).Length == 0, "text tool error lines go to stderr");

        // 정상 취소 신호다(32.122절 M1): 어느 자리의 쌍이든 떼어 내고, 값 오류 셋을 거부한다. 끝난 입력을 본 감시는 토큰을 취소한다.
        Require(CancelSignal.Take(["--cancel-signal", "stdin", "sparks", "--project", "P"], out bool signalFirst).SequenceEqual(["sparks", "--project", "P"]) &&
            signalFirst, "a leading cancel signal is taken");
        Require(CancelSignal.Take(["sparks", "--cancel-signal", "stdin", "--project", "P"], out bool signalMiddle).SequenceEqual(["sparks", "--project", "P"]) &&
            signalMiddle, "a middle cancel signal is taken");
        Require(CancelSignal.Take(["sparks", "--project", "P", "--cancel-signal", "stdin"], out bool signalLast).SequenceEqual(["sparks", "--project", "P"]) &&
            signalLast, "a trailing cancel signal is taken");
        Require(CancelSignal.Take(["sparks", "--project", "P"], out bool noSignal).Length == 3 && !noSignal, "no cancel signal");
        Throws<ArgumentException>(() => CancelSignal.Take(["sparks", "--cancel-signal"], out _), "Option --cancel-signal needs a value.");
        Throws<ArgumentException>(() => CancelSignal.Take(["sparks", "--cancel-signal", "pipe"], out _), "Option --cancel-signal takes stdin, not 'pipe'.");
        Throws<ArgumentException>(() => CancelSignal.Take(["--cancel-signal", "stdin", "sparks", "--cancel-signal", "stdin"], out _),
            "Option --cancel-signal is given twice.");
        using (var watched = new CancellationTokenSource())
        {
            CancelSignal.WatchAsync(new MemoryStream(), watched).GetAwaiter().GetResult();
            Require(watched.IsCancellationRequested, "the end of the input cancels");
        }

        // sparks 명령 옵션 검사다(b-D1).
        Require(!SparksCommand.Format(new Dictionary<string, string>()) && SparksCommand.Format(new Dictionary<string, string> { ["format"] = "json" }) &&
            !SparksCommand.Format(new Dictionary<string, string> { ["format"] = "text" }), "format values");
        Require(SparksCommand.Variant("Sample", "Sample", "SampleEditor") == SdkVariant.Game &&
            SparksCommand.Variant("SampleEditor", "Sample", "SampleEditor") == SdkVariant.Editor, "sparks schema variants");
        // Server 출력은 클라이언트 코드를 뺀 것이라 편집기 저장이 다시 컴파일하지 않는다.
        Throws<ArgumentException>(() => SparksCommand.Variant("SampleServer", "Sample", "SampleEditor"), "not SampleServer");
        Throws<ArgumentException>(() => SparksCommand.Format(new Dictionary<string, string> { ["format"] = "xml" }),
            "Option --format takes text or json, not 'xml'.");
        Require(SparksCommand.RetireIds(new Dictionary<string, string>()).Count == 0, "no retire option is no entry");
        Require(SparksCommand.RetireIds(new Dictionary<string, string> { ["retire-ids"] = OpenEntry + ",enumCase:Game/Door.Mode.On" })
            .SequenceEqual([OpenEntry, "enumCase:Game/Door.Mode.On"]), "retire entries split on commas");
        foreach (string bad in new[] { "", "field:", ":Game/Door.Door", "bogus:Game/Door.Door", OpenEntry + ",", "Game/Door.Door" })
        {
            Throws<ArgumentException>(() => SparksCommand.RetireIds(new Dictionary<string, string> { ["retire-ids"] = bad }),
                "Option --retire-ids takes <kind>:<key> entries separated by commas, where the kind is type, field, subobject, enumCase; ");
        }

        Throws<ArgumentException>(() => SparksCommand.RetireIds(new Dictionary<string, string> { ["retire-ids"] = OpenEntry + "," + OpenEntry }),
            $"Option --retire-ids names {OpenEntry} twice.");
        Console.WriteLine("PASS Sparks compiler arguments");
    }

    private static async Task ErrorsAsync(string root)
    {
        string project = Path.Combine(root, "Game");
        string sdk = Path.Combine(root, "Sdk");
        string output = GameProjectLayout.DefaultOutput(project, "Game", NativeConfiguration.Development);
        string schema = Path.Combine(sdk, "Configurations", "Development", "Sparks", "Schema");
        string missingTool = Path.Combine(sdk, "Tools", "SparksCli", "SparksCli.exe");
        Write(project, "Game.rocksproject", ProjectDescriptor);
        Directory.CreateDirectory(sdk);

        // 패키지가 없고 목록도 없으면 도구 없이 성공이다(Info 한 줄).
        string printed = await CaptureAsync(async () => Require(await SparksCompileRunner.RunAsync(new(project, output, sdk, missingTool, schema,
            EditorSave: false, IssueIds: true, KeepLocals: false), CancellationToken.None) == 0, "no packages and no program succeed without the tool"));
        Require(printed == $"Sparks: no packages in {project}{Environment.NewLine}", "no-package notice: " + printed);
        printed = await CaptureAsync(async () => Require(await SparksCompileRunner.RunAsync(new(project, output, sdk, missingTool, schema,
            EditorSave: false, IssueIds: true, KeepLocals: false, Json: true), CancellationToken.None) == 0, "JSON no packages"));
        Require(printed == SparksRunOutput.LogLine("info", $"Sparks: no packages in {project}") + Environment.NewLine, "JSON no-package notice: " + printed);

        // 은퇴는 발급하는 구성에서만, 패키지가 있을 때만이다(b-D4).
        await ThrowsAsync<InvalidOperationException>(() => SparksCompileRunner.RunAsync(new(project, output, sdk, missingTool, schema, false,
            IssueIds: false, KeepLocals: false, RetireIds: [OpenEntry]), CancellationToken.None), "Retiring stable IDs needs a configuration that issues IDs (not Release).");
        await ThrowsAsync<InvalidOperationException>(() => SparksCompileRunner.RunAsync(new(project, output, sdk, missingTool, schema, false,
            IssueIds: true, KeepLocals: false, RetireIds: [OpenEntry]), CancellationToken.None), "There are no Sparks packages to retire IDs in.");

        // 목록이 있으면 비우려고 도구가 있어야 한다.
        Write(output, "Sparks/Program.sparkprogram.json", "{ \"format\": 1, \"modules\": [] }\n");
        await ThrowsAsync<InvalidOperationException>(() => SparksCompileRunner.RunAsync(new(project, output, sdk, missingTool, schema, false, true, KeepLocals: false),
            CancellationToken.None), $"The installed SDK carries no Sparks compiler at {missingTool}; export the SDK again.");

        // 패키지가 있으면 도구와 SDK schema가 있어야 한다.
        Write(project, "Scripts/SparksPackage.json5", PackageManifest);
        await ThrowsAsync<InvalidOperationException>(() => SparksCompileRunner.RunAsync(new(project, output, sdk, missingTool, schema, false, true, KeepLocals: false),
            CancellationToken.None), "The installed SDK carries no Sparks compiler at ");
        string fakeTool = Write(sdk, "Tools/SparksCli/SparksCli.exe", "");
        await ThrowsAsync<InvalidOperationException>(() => SparksCompileRunner.RunAsync(new(project, output, sdk, fakeTool, schema, false, true, KeepLocals: false),
            CancellationToken.None), $"The installed SDK carries no Sparks schema folder at {schema}; export the SDK again.");

        // sparks 명령은 native 빌드 없이 게임 schema 폴더 검사에 닿는다(먼저 게임 타깃을 빌드해야 한다).
        string metadata = Path.Combine(output, "Metadata");
        string[] save = ["sparks", "--project", project, "--sdk", sdk, "--configuration", "Development"];
        await ThrowsAsync<InvalidOperationException>(() => BuildCommand.RunAsync(save, CancellationToken.None),
            $"{metadata} does not exist; build the game target first (the sparks command reads the default game output, not one given with --output).");

        // JSON 모드는 처리되지 않은 예외를 log error 한 줄과 종료 1로 쓴다(b-D3). 옵션 값 오류도 그렇다.
        printed = await CaptureAsync(async () => Require(await BuildCommand.RunAsync([.. save, "--format", "json"], CancellationToken.None) == 1,
            "a JSON sparks failure exits 1"));
        Require(printed == SparksRunOutput.LogLine("error", $"{metadata} does not exist; build the game target first (the sparks command reads the " +
            "default game output, not one given with --output).") + Environment.NewLine, "JSON failure line: " + printed);
        printed = await CaptureAsync(async () => Require(await BuildCommand.RunAsync([.. save, "--format", "json", "--retire-ids", "bogus"],
            CancellationToken.None) == 1, "a JSON retire option error exits 1"));
        Require(JsonLines(printed) is [{ } only] && only.GetProperty("level").GetString() == "error" &&
            only.GetProperty("message").GetString()!.StartsWith("Option --retire-ids takes", StringComparison.Ordinal), "JSON option error: " + printed);
        await ThrowsAsync<ArgumentException>(() => BuildCommand.RunAsync([.. save, "--format", "xml"], CancellationToken.None),
            "Option --format takes text or json, not 'xml'.");

        // 다른 호출이 출력 호출 잠금을 쥐고 있으면 기다리지 않고 실패한다(쥔 쪽이 놓으면 다음 저장이 돈다).
        Directory.CreateDirectory(metadata);
        await using (FileStream held = await OutputInvocationLock.AcquireAsync(output))
        {
            Require(OutputInvocationLock.TryAcquire(output) is null, "a held invocation lock cannot be taken again");
            await ThrowsAsync<IOException>(() => BuildCommand.RunAsync(save, CancellationToken.None),
                $"{output}: another build or clean is using the game output; save again after it finishes.");
        }

        await using (FileStream? taken = OutputInvocationLock.TryAcquire(output))
        {
            Require(taken is not null, "a released invocation lock can be taken");
        }

        Throws<DirectoryNotFoundException>(() => OutputInvocationLock.TryAcquire(Path.Combine(root, "Missing")), "Missing");
        await ThrowsAsync<ArgumentException>(() => BuildCommand.RunAsync(["sparks", "--project", project, "--output", output], CancellationToken.None),
            "Option --output is not supported by 'sparks'.");
        await ThrowsAsync<ArgumentException>(() => BuildCommand.RunAsync(["sparks", "--sdk", sdk], CancellationToken.None),
            "Command 'sparks' requires --project <path>.");
        Console.WriteLine("PASS Sparks compile errors");
    }

    private static async Task RealToolAsync(string root, string tool)
    {
        Require(File.Exists(tool), $"SparksCli was not found at {tool}");
        string project = Path.Combine(root, "Game");
        string sdk = Path.Combine(root, "Sdk");
        string output = GameProjectLayout.DefaultOutput(project, "Game", NativeConfiguration.Development);
        string schema = Path.Combine(sdk, "Configurations", "Development", "Sparks", "Schema");
        Write(schema, "Engine.sparkbind.json", EngineSchema);
        Write(project, "Scripts/SparksPackage.json5", PackageManifest);
        Write(project, "Scripts/Door.spark", DoorSource);
        Directory.CreateDirectory(Path.Combine(output, "Metadata"));
        string program = SparksCompileRunner.ProgramFile(output);
        string ids = Path.Combine(project, "Scripts", "Game.rocksids.json");

        // Release(발급 없음)는 대기가 있으면 실패하고 아무것도 쓰지 않는다.
        string printed = await CaptureAsync(async () => Require(await SparksCompileRunner.RunAsync(new(project, output, sdk, tool, schema,
            EditorSave: true, IssueIds: false, KeepLocals: false), CancellationToken.None) == 1, "pending IDs fail without --issue-ids"));
        Require(printed.Contains(DictionaryNotice, StringComparison.Ordinal) && printed.Contains("Sparks: compile failed (exit 1), ", StringComparison.Ordinal),
            "Release failure output: " + printed);
        Require(!File.Exists(program) && !File.Exists(ids), "a failed compile writes no program and no ID manifest");

        // 개발 구성은 발급하고 목록을 쓴다. 사전 폴더가 있으면 그것도 schema로 준다(Info 없음).
        Require(SparksCompileRunner.DictionaryFolder(project) == Path.Combine(project, "Intermediate", "Sparks"), "the dictionary folder follows STD171");
        Directory.CreateDirectory(SparksCompileRunner.DictionaryFolder(project));
        printed = await CaptureAsync(async () => Require(await SparksCompileRunner.RunAsync(new(project, output, sdk, tool, schema,
            EditorSave: true, IssueIds: true, KeepLocals: false), CancellationToken.None) == 0, "a development compile issues the pending IDs"));
        Require(printed.Contains("Game.rocksids.json: 2 new, 0 renamed", StringComparison.Ordinal) &&
            printed.Contains("Sparks: wrote 1 of 1 modules, program changed, ", StringComparison.Ordinal) &&
            !printed.Contains(DictionaryNotice, StringComparison.Ordinal), "development output: " + printed);
        Require(File.Exists(program) && File.Exists(ids), "the program and the ID manifest are written");
        string[] modules = Directory.GetFiles(SparksCompileRunner.ModulesFolder(output), "*.sparkc", SearchOption.AllDirectories);
        Require(modules.Length == 1 && Path.GetFileName(modules[0]).StartsWith("Door.", StringComparison.Ordinal), "one content-addressed module");
        await JsonAndRetireAsync(project, output, sdk, tool, schema, ids);

        // 패키지를 모두 지우면 빈 프로그램이 되고, 모듈은 한 세대 뒤에 지워진다.
        Directory.Delete(Path.Combine(project, "Scripts"), recursive: true);
        printed = await CaptureAsync(async () => Require(await SparksCompileRunner.RunAsync(new(project, output, sdk, tool, schema,
            EditorSave: true, IssueIds: true, KeepLocals: false), CancellationToken.None) == 0, "removing every package empties the program"));
        Require(printed.Contains("Sparks: wrote 0 of 0 modules, program changed, ", StringComparison.Ordinal), "empty program output: " + printed);
        await CaptureAsync(async () => Require(await SparksCompileRunner.RunAsync(new(project, output, sdk, tool, schema,
            EditorSave: true, IssueIds: true, KeepLocals: false), CancellationToken.None) == 0, "the second empty compile succeeds"));
        Require(Directory.GetFiles(SparksCompileRunner.ModulesFolder(output), "*.sparkc", SearchOption.AllDirectories).Length == 0,
            "the modules are removed one generation later");
        Console.WriteLine("PASS Sparks compile with SparksCli");
    }

    // JSON 모드와 은퇴다(32.114·32.116절): 모든 줄이 JSON이고, S1005 진단에 은퇴 action이 있으며, 은퇴 뒤 compile이 깨끗하다. 이미 은퇴한 항목은
    // ids가 거부하지만 compile은 돌아 새 결과를 낸다(종료 1).
    private static async Task JsonAndRetireAsync(string project, string output, string sdk, string tool, string schema, string ids)
    {
        Write(project, "Scripts/Door.spark", DoorWithoutOpen);
        string printed = await CaptureAsync(async () => Require(await SparksCompileRunner.RunAsync(new(project, output, sdk, tool, schema,
            EditorSave: true, IssueIds: true, KeepLocals: false, Json: true), CancellationToken.None) == 1, "a lost ID fails the compile"));
        List<JsonElement> lines = JsonLines(printed);
        Require(lines.Any(line => Kind(line) == "diagnostic" && line.GetProperty("code").GetString() == "S1005" &&
            line.GetProperty("actions")[0].GetProperty("entry").GetString() == OpenEntry), "S1005 with a retire action: " + printed);
        Require(Kind(lines[^2]) == "result" && lines[^2].GetProperty("command").GetString() == "build", "the build result precedes the runner line");
        Require(Kind(lines[^1]) == "log" && lines[^1].GetProperty("level").GetString() == "error" &&
            lines[^1].GetProperty("message").GetString()!.StartsWith("Sparks: compile failed (exit 1), ", StringComparison.Ordinal), "failure line: " + printed);

        // 은퇴는 compile 앞에 돈다. ids의 진단·result는 흘려보내지 않아 S1005가 두 번 나오지 않는다.
        printed = await CaptureAsync(async () => Require(await SparksCompileRunner.RunAsync(new(project, output, sdk, tool, schema,
            EditorSave: true, IssueIds: true, KeepLocals: false, Json: true, RetireIds: [OpenEntry]), CancellationToken.None) == 0, "retiring the lost ID compiles"));
        lines = JsonLines(printed);
        Require(!lines.Any(line => Kind(line) == "diagnostic"), "no diagnostics after retiring: " + printed);
        Require(lines.Count(line => Kind(line) == "result") == 1, "only the build result is passed: " + printed);
        Require(lines.Any(line => Kind(line) == "log" && line.GetProperty("message").GetString() == "Sparks: retired 1 stable IDs"), "retired line: " + printed);
        Require(lines[^1].GetProperty("message").GetString()!.StartsWith("Sparks: wrote 1 of 1 modules, program changed, ", StringComparison.Ordinal),
            "step line after retiring: " + printed);
        Require(File.ReadAllText(ids).Contains("\"retired\": true", StringComparison.Ordinal), "the manifest marks the entry retired");

        // 다시 은퇴하면 ids가 거부한다(stderr → log error). compile은 돌고 종료는 1이다. 글 모드도 같은 판정이다.
        printed = await CaptureAsync(async () => Require(await SparksCompileRunner.RunAsync(new(project, output, sdk, tool, schema,
            EditorSave: true, IssueIds: true, KeepLocals: false, Json: true, RetireIds: [OpenEntry]), CancellationToken.None) == 1, "retiring twice fails"));
        lines = JsonLines(printed);
        Require(lines.Any(line => Kind(line) == "log" && line.GetProperty("level").GetString() == "error" &&
            line.GetProperty("message").GetString()!.EndsWith("cannot retire field Game/Door.Door.Open: it is already retired", StringComparison.Ordinal)),
            "refusal line: " + printed);
        Require(lines.Any(line => Kind(line) == "log" && line.GetProperty("message").GetString() == "Sparks: retiring the stable IDs failed (exit 1)"),
            "retire failure line: " + printed);
        Require(lines[^1].GetProperty("message").GetString()!.StartsWith("Sparks: wrote 0 of 1 modules, program unchanged, ", StringComparison.Ordinal),
            "the compile still runs: " + printed);
        printed = await CaptureAsync(async () => Require(await SparksCompileRunner.RunAsync(new(project, output, sdk, tool, schema,
            EditorSave: true, IssueIds: true, KeepLocals: false, RetireIds: [OpenEntry]), CancellationToken.None) == 1, "retiring twice fails in text mode"));
        Require(printed.Contains("Sparks: retiring the stable IDs failed (exit 1)", StringComparison.Ordinal) &&
            printed.Contains("Sparks: wrote 0 of 1 modules, program unchanged, ", StringComparison.Ordinal), "text retire failure: " + printed);
        Console.WriteLine("PASS Sparks JSON output and retiring");
    }

    // 출력의 줄마다 JSON 객체여야 한다(편집기는 JSON 모드 표준 출력의 모든 줄을 읽는다).
    private static List<JsonElement> JsonLines(string printed)
    {
        var lines = new List<JsonElement>();
        foreach (string line in printed.Split(Environment.NewLine, StringSplitOptions.RemoveEmptyEntries))
        {
            using JsonDocument document = JsonDocument.Parse(line);
            Require(document.RootElement.ValueKind == JsonValueKind.Object && document.RootElement.TryGetProperty("kind", out _),
                "a JSON line is an object with kind: " + line);
            lines.Add(document.RootElement.Clone());
        }

        return lines;
    }

    private static string? Kind(JsonElement line) => line.GetProperty("kind").GetString();

    private static string Capture(Action body)
    {
        TextWriter previous = Console.Out;
        using var writer = new StringWriter();
        Console.SetOut(writer);
        try
        {
            body();
        }
        finally
        {
            Console.SetOut(previous);
        }

        return writer.ToString();
    }

    private static async Task<string> CaptureAsync(Func<Task> body)
    {
        TextWriter previous = Console.Out;
        using var writer = new StringWriter();
        Console.SetOut(writer);
        try
        {
            await body();
        }
        finally
        {
            Console.SetOut(previous);
        }

        return writer.ToString();
    }

    private static string Write(string root, string relative, string text)
    {
        string path = Path.Combine(root, relative);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, text);
        return path;
    }

    private static void MakeLink(string link, string target)
    {
        if (OperatingSystem.IsWindows())
        {
            using var junction = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe", ["/d", "/c", "mklink", "/J", link, target])
            {
                UseShellExecute = false,
                RedirectStandardOutput = true
            })!;
            junction.StandardOutput.ReadToEnd();
            junction.WaitForExit();
            Require(junction.ExitCode == 0, "mklink /J failed");
        }
        else
        {
            Directory.CreateSymbolicLink(link, target);
        }
    }

    // 파일 symlink를 만든다. Windows에서 권한(개발자 모드)이 없으면 false다.
    private static bool TryMakeFileLink(string link, string target)
    {
        try
        {
            File.CreateSymbolicLink(link, target);
            return true;
        }
        catch (IOException) when (OperatingSystem.IsWindows())
        {
            Console.WriteLine("NOTE file symlinks need Developer Mode on this host; the manifest link case was not run");
            return false;
        }
        catch (UnauthorizedAccessException) when (OperatingSystem.IsWindows())
        {
            Console.WriteLine("NOTE file symlinks need Developer Mode on this host; the manifest link case was not run");
            return false;
        }
    }

    private static void Throws<TException>(Action body, string expected) where TException : Exception
    {
        try
        {
            body();
        }
        catch (TException error) when (error.Message.Contains(expected, StringComparison.Ordinal))
        {
            return;
        }

        throw new InvalidOperationException($"expected {typeof(TException).Name}: {expected}");
    }

    private static async Task ThrowsAsync<TException>(Func<Task> body, string expected) where TException : Exception
    {
        try
        {
            await body();
        }
        catch (TException error) when (error.Message.Contains(expected, StringComparison.Ordinal))
        {
            return;
        }

        throw new InvalidOperationException($"expected {typeof(TException).Name}: {expected}");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
