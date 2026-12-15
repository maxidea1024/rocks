using Rocks.Build;
using Rocks.Build.Cli;

namespace Rocks.Build.IntegrationTests;

// Sparks compile action 시험이다(Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.86절 EI6d2). 패키지 뿌리 찾기(빼는 곳·출력·SDK 아래 제외, 뿌리 아래로
// 내려가지 않음, 정렬, 프로젝트 뿌리 패키지·링크 오류), 도구 인자, 도구·SDK schema·게임 schema 없음 오류, 패키지가 없을 때 도구 없이 성공, sparks
// 명령이 native 빌드 없이 게임 schema 검사에 닿는 것을 본다. SparksCli 경로를 주면 실제 도구로 발급·Release 거부·빈 프로그램도 본다.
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
        foreach (NativeConfiguration configuration in Enum.GetValues<NativeConfiguration>())
        {
            Require(SparksCompileRunner.IssuesIds(configuration) == (configuration != NativeConfiguration.Release), $"{configuration} issue rule");
        }

        Require(SparksCompileRunner.SdkSchemaFolder("S", NativeConfiguration.Debug, false) == Path.Combine("S", "Configurations", "Debug", "Sparks", "Schema") &&
            SparksCompileRunner.SdkSchemaFolder("S", NativeConfiguration.Debug, true) == Path.Combine("S", "Configurations", "Debug", "Editor", "Sparks", "Schema"),
            "SDK schema folders follow the variant layout");
        Require(SparksCompileRunner.StepLine("0 errors in 2 modules\r\nwrote 1 of 2 modules\r\nprogram changed\r\n", 12, 3) ==
            "Sparks: wrote 1 of 2 modules, program changed, 12 ms (package discovery 3 ms)", "step line");
        Throws<InvalidOperationException>(() => SparksCompileRunner.StepLine("0 errors in 2 modules\nwrote 1 of 2 modules\n", 0, 0),
            "The Sparks compiler did not report the written modules and the program.");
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
            EditorSave: false, IssueIds: true), CancellationToken.None) == 0, "no packages and no program succeed without the tool"));
        Require(printed == $"Sparks: no packages in {project}{Environment.NewLine}", "no-package notice: " + printed);

        // 목록이 있으면 비우려고 도구가 있어야 한다.
        Write(output, "Sparks/Program.sparkprogram.json", "{ \"format\": 1, \"modules\": [] }\n");
        await ThrowsAsync<InvalidOperationException>(() => SparksCompileRunner.RunAsync(new(project, output, sdk, missingTool, schema, false, true),
            CancellationToken.None), $"The installed SDK carries no Sparks compiler at {missingTool}; export the SDK again.");

        // 패키지가 있으면 도구와 SDK schema가 있어야 한다.
        Write(project, "Scripts/SparksPackage.json5", PackageManifest);
        await ThrowsAsync<InvalidOperationException>(() => SparksCompileRunner.RunAsync(new(project, output, sdk, missingTool, schema, false, true),
            CancellationToken.None), "The installed SDK carries no Sparks compiler at ");
        string fakeTool = Write(sdk, "Tools/SparksCli/SparksCli.exe", "");
        await ThrowsAsync<InvalidOperationException>(() => SparksCompileRunner.RunAsync(new(project, output, sdk, fakeTool, schema, false, true),
            CancellationToken.None), $"The installed SDK carries no Sparks schema folder at {schema}; export the SDK again.");

        // sparks 명령은 native 빌드 없이 게임 schema 폴더 검사에 닿는다(먼저 게임 타깃을 빌드해야 한다).
        string metadata = Path.Combine(output, "Metadata");
        string[] save = ["sparks", "--project", project, "--sdk", sdk, "--configuration", "Development"];
        await ThrowsAsync<InvalidOperationException>(() => BuildCommand.RunAsync(save, CancellationToken.None),
            $"{metadata} does not exist; build the game target first (the sparks command reads the default game output, not one given with --output).");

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
            EditorSave: true, IssueIds: false), CancellationToken.None) == 1, "pending IDs fail without --issue-ids"));
        Require(printed.Contains(DictionaryNotice, StringComparison.Ordinal) && printed.Contains("Sparks: compile failed (exit 1), ", StringComparison.Ordinal),
            "Release failure output: " + printed);
        Require(!File.Exists(program) && !File.Exists(ids), "a failed compile writes no program and no ID manifest");

        // 개발 구성은 발급하고 목록을 쓴다. 사전 폴더가 있으면 그것도 schema로 준다(Info 없음).
        Require(SparksCompileRunner.DictionaryFolder(project) == Path.Combine(project, "Intermediate", "Sparks"), "the dictionary folder follows STD171");
        Directory.CreateDirectory(SparksCompileRunner.DictionaryFolder(project));
        printed = await CaptureAsync(async () => Require(await SparksCompileRunner.RunAsync(new(project, output, sdk, tool, schema,
            EditorSave: true, IssueIds: true), CancellationToken.None) == 0, "a development compile issues the pending IDs"));
        Require(printed.Contains("Game.rocksids.json: 2 new, 0 renamed", StringComparison.Ordinal) &&
            printed.Contains("Sparks: wrote 1 of 1 modules, program changed, ", StringComparison.Ordinal) &&
            !printed.Contains(DictionaryNotice, StringComparison.Ordinal), "development output: " + printed);
        Require(File.Exists(program) && File.Exists(ids), "the program and the ID manifest are written");
        string[] modules = Directory.GetFiles(SparksCompileRunner.ModulesFolder(output), "*.sparkc", SearchOption.AllDirectories);
        Require(modules.Length == 1 && Path.GetFileName(modules[0]).StartsWith("Door.", StringComparison.Ordinal), "one content-addressed module");

        // 패키지를 모두 지우면 빈 프로그램이 되고, 모듈은 한 세대 뒤에 지워진다.
        Directory.Delete(Path.Combine(project, "Scripts"), recursive: true);
        printed = await CaptureAsync(async () => Require(await SparksCompileRunner.RunAsync(new(project, output, sdk, tool, schema,
            EditorSave: true, IssueIds: true), CancellationToken.None) == 0, "removing every package empties the program"));
        Require(printed.Contains("Sparks: wrote 0 of 0 modules, program changed, ", StringComparison.Ordinal), "empty program output: " + printed);
        await CaptureAsync(async () => Require(await SparksCompileRunner.RunAsync(new(project, output, sdk, tool, schema,
            EditorSave: true, IssueIds: true), CancellationToken.None) == 0, "the second empty compile succeeds"));
        Require(Directory.GetFiles(SparksCompileRunner.ModulesFolder(output), "*.sparkc", SearchOption.AllDirectories).Length == 0,
            "the modules are removed one generation later");
        Console.WriteLine("PASS Sparks compile with SparksCli");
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
