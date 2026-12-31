using System.Text.Json.Nodes;
using Rocks.Build.Cli;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;

namespace Rocks.Build.IntegrationTests;

// 게임 프로젝트 선행 작업(Docs/Design/ProjectFiles.ko.md 10.1·10.2·10.5·10.6절, 16절 V8·V9)을 도구 모음 없이 검사한다.
// - V8: SdkAssociation.Resolve(경로·ID·호환 최고 패치·동률·없음·사라진 SDK), associate 쓰기, JSON·Windows 레지스트리 등록부.
// - V9: 게임 입력 snapshot과 규칙 탐색 제외(점 디렉터리, 최상위 out/·Saved/, 최상위 *.slnx). 쓰기 공유 없이 잠긴 .vs 파일도 읽지 않는다.
// - 게임 clean: 기본 출력(<project>/out/<platform>-<target>-<configuration>)과 경계(프로젝트 out의 엄격한 하위, 엔진 옵션 거부).
internal static class GameProjectTests
{
    private const string Incompatible = "incompatible-by-test";

    public static async Task RunAsync()
    {
        string root = Directory.CreateTempSubdirectory("rocks-game-project-").FullName;
        try
        {
            Association(Path.Combine(root, "association"));
            await Registries(Path.Combine(root, "registry"));
            Snapshot(Path.Combine(root, "snapshot"));
            await CleanAsync(Path.Combine(root, "clean"));
            Assembly(Path.Combine(root, "assembly"));
            await GameEnginePluginTests.RunAsync(Path.Combine(root, "engine-plugins"));
            if (OperatingSystem.IsWindows())
            {
                await Shell(Path.Combine(root, "shell"));
            }
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }

        Console.WriteLine("PASS game project: SDK association and registries, input snapshot and rule exclusions, game clean boundaries, " +
            "multi-configuration SDK assembly, shell menu registration");
    }

    private static void Association(string root)
    {
        string sdks = Path.Combine(root, "Sdks");
        string low = Sdk(sdks, "Rocks-0.1.1", 0, 1, 1);
        string high = Sdk(sdks, "Rocks-0.1.2", 0, 1, 2);
        string incompatible = Sdk(sdks, "Rocks-0.1.5-" + Incompatible, 0, 1, 5);
        string otherMinor = Sdk(sdks, "Rocks-0.2.9", 0, 2, 9);
        string missing = Path.Combine(sdks, "Rocks-0.1.7-removed");
        var registry = new MemoryRegistry();
        foreach (string sdk in new[] { low, high, incompatible, otherMinor, missing })
        {
            registry.Register(sdk);
        }

        string gameDirectory = Path.Combine(root, "Game");
        string projectFile = Path.Combine(gameDirectory, "Game.rocksproject");
        Directory.CreateDirectory(gameDirectory);
        File.WriteAllText(projectFile, "{\n  \"fileVersion\": 1,\n  \"engineVersion\": \"0.1\",\n  \"description\": \"게임\"\n}\n");
        static string? Check(string path) => path.Contains(Incompatible, StringComparison.Ordinal) ? "test toolchain mismatch" : null;
        string Resolve(MemoryRegistry entries) => SdkAssociation.Resolve(DescriptorReader.ReadProject(projectFile), entries, Check);

        // 연결이 없으면 호환 후보 중 주·부가 같은 최고 패치다: 호환되지 않는 0.1.5, 주·부가 다른 0.2.9, 사라진 0.1.7은 빠진다.
        Require(Same(Resolve(registry), high), "resolve must pick the highest compatible patch");
        string none = Error(() => Resolve(new MemoryRegistry()));
        Require(none.Contains("no SDK is registered", StringComparison.Ordinal), "an empty registry must say so: " + none);
        var onlyBad = new MemoryRegistry();
        onlyBad.Register(incompatible);
        onlyBad.Register(otherMinor);
        onlyBad.Register(missing);
        string reasons = Error(() => Resolve(onlyBad));
        Require(reasons.Contains("test toolchain mismatch", StringComparison.Ordinal) && reasons.Contains("engine 0.2.9", StringComparison.Ordinal) &&
            reasons.Contains("registered but missing", StringComparison.Ordinal), "no candidate must list every reason: " + reasons);
        string twin = Sdk(Path.Combine(root, "Twins"), "Rocks-0.1.2", 0, 1, 2);
        registry.Register(twin);
        string tie = Error(() => Resolve(registry));
        Require(tie.Contains("all fit engineVersion", StringComparison.Ordinal) && tie.Contains("associate", StringComparison.Ordinal),
            "two SDKs at the highest patch must be ambiguous: " + tie);

        // 같은 SDK를 두 ID로 등록해도 동률이 아니다(경로로 중복을 지운다).
        var duplicated = new MemoryRegistry();
        duplicated.Add(SdkRegistries.NewId(), high);
        duplicated.Add(SdkRegistries.NewId(), high + Path.DirectorySeparatorChar);
        Require(Same(Resolve(duplicated), high), "one SDK registered under two IDs must not be ambiguous");

        // associate: 경로는 프로젝트 기준 상대 경로로 쓰고, 다른 필드와 순서는 그대로 둔다.
        Require(SdkCommands.Run(SdkCommands.Associate, new() { ["project"] = gameDirectory, ["sdk"] = low }, registry) == 0, "associate --sdk");
        JsonObject written = JsonNode.Parse(File.ReadAllText(projectFile))!.AsObject();
        Require(written["engineAssociation"]!.GetValue<string>() == "../Sdks/Rocks-0.1.1", "associate must write a project-relative path");
        Require(written.Select(pair => pair.Key).SequenceEqual(["fileVersion", "engineVersion", "description", "engineAssociation"]) &&
            written["description"]!.GetValue<string>() == "게임", "associate must keep the other fields and their order");
        Require(Same(Resolve(registry), low), "a path association wins over the registry choice");

        // 프로젝트 디렉터리 안의 SDK는 구분자가 없으므로 ./를 붙여 경로로 읽히게 한다.
        string inside = Sdk(gameDirectory, "Sdk", 0, 1, 0);
        SdkCommands.Run(SdkCommands.Associate, new() { ["project"] = projectFile, ["sdk"] = inside }, registry);
        Require(DescriptorReader.ReadProject(projectFile).EngineAssociation == "./Sdk" && Same(Resolve(registry), inside), "associate --sdk inside the project");

        string id = registry.List().Single(entry => Same(entry.Path, twin)).Id;
        SdkCommands.Run(SdkCommands.Associate, new() { ["project"] = projectFile, ["id"] = id.ToLowerInvariant() }, registry);
        Require(Same(Resolve(registry), twin), "an ID association resolves through the registry (case-insensitive)");
        // 등록됐지만 사라진 SDK는 "registered but missing"으로 알린다.
        var vanished = new MemoryRegistry();
        vanished.Add(id, missing);
        string vanishedError = Error(() => Resolve(vanished));
        Require(vanishedError.Contains("is registered but missing", StringComparison.Ordinal) && vanishedError.Contains("sdk-unregister --id", StringComparison.Ordinal),
            "a registered but missing SDK: " + vanishedError);
        registry.Unregister(id);
        string gone = Error(() => Resolve(registry));
        Require(gone.Contains("is not a registered SDK", StringComparison.Ordinal) && gone.Contains("Registered:", StringComparison.Ordinal),
            "an unknown ID must list the registered SDKs: " + gone);
        Error(() => SdkCommands.Run(SdkCommands.Associate, new() { ["project"] = projectFile, ["id"] = id }, registry));
        Error(() => SdkCommands.Run(SdkCommands.Associate, new() { ["project"] = projectFile, ["sdk"] = low, ["id"] = id }, registry));
        Error(() => SdkCommands.Run(SdkCommands.Associate, new() { ["project"] = projectFile, ["version"] = "off" }, registry));
        Error(() => SdkCommands.Run(SdkCommands.Associate, new() { ["project"] = projectFile, ["sdk"] = missing }, registry));

        SdkCommands.Run(SdkCommands.Associate, new() { ["project"] = projectFile, ["version"] = "on" }, registry);
        Require(DescriptorReader.ReadProject(projectFile).EngineAssociation is null && !File.ReadAllText(projectFile).Contains("engineAssociation", StringComparison.Ordinal),
            "associate --version on must remove the field");

        // 경로 연결이 SDK가 아닌 곳을 가리키면 오류다.
        SdkAssociation.Write(projectFile, "../Sdks/Rocks-0.1.7-removed");
        Require(Error(() => Resolve(registry)).Contains("is not an installed SDK", StringComparison.Ordinal), "a path association without a manifest");
    }

    private static async Task Registries(string root)
    {
        string first = Sdk(root, "First", 0, 1, 0);
        string second = Sdk(root, "Second", 0, 1, 1);
        string file = Path.Combine(root, "config", "Sdks.json");
        Exercise(new JsonSdkRegistry(file), first, second, "JSON");
        JsonNode saved = JsonNode.Parse(File.ReadAllText(file))!;
        Require(saved["fileVersion"]!.GetValue<int>() == 1 && saved["sdks"]!.AsArray().Count == 1, "JSON registry file format");
        JsonFileRobustness(Path.Combine(root, "robust"), first, second);
        Concurrency(Path.Combine(root, "concurrent", "Sdks.json"));
        await CrossProcessAsync(Path.Combine(root, "processes", "Sdks.json"));
        await ContentionAsync(Path.Combine(root, "contention", "Sdks.json"));

        if (OperatingSystem.IsWindows())
        {
            const string testsKey = @"Software\Rocks\Tests";
            string subKey = testsKey + @"\" + Guid.NewGuid().ToString("B");
            try
            {
                Exercise(new WindowsSdkRegistry(subKey), first, second, "registry");
                using (var key = Microsoft.Win32.Registry.CurrentUser.CreateSubKey(subKey))
                {
                    key.SetValue("{00000000-0000-0000-0000-000000000001}", 5, Microsoft.Win32.RegistryValueKind.DWord);
                    key.SetValue("{00000000-0000-0000-0000-000000000002}", "relative/sdk", Microsoft.Win32.RegistryValueKind.String);
                }

                var problems = new List<string>();
                Require(new WindowsSdkRegistry(subKey).List(problems).Count == 1 && problems.Count == 2 &&
                    problems.Any(problem => problem.Contains("not a string", StringComparison.Ordinal)) &&
                    problems.Any(problem => problem.Contains("not an absolute path", StringComparison.Ordinal)), "registry: unreadable values are reported");
                Require(new WindowsSdkRegistry(subKey).Unregister("{00000000-0000-0000-0000-000000000001}"), "registry: an unreadable value can be removed by ID");
            }
            finally
            {
                Microsoft.Win32.Registry.CurrentUser.DeleteSubKeyTree(subKey, throwOnMissingSubKey: false);
                // 시험 키의 부모가 비었으면 지운다(다른 시험이 쓰는 중이면 남긴다).
                bool empty;
                using (var tests = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(testsKey))
                {
                    empty = tests is not null && tests.SubKeyCount == 0 && tests.ValueCount == 0;
                }

                if (empty)
                {
                    Microsoft.Win32.Registry.CurrentUser.DeleteSubKey(testsKey, throwOnMissingSubKey: false);
                }
            }
        }

        // 환경 변수 재정의는 호스트와 무관하게 JSON 파일이다(시험·CI용).
        string overrideFile = Path.Combine(root, "override", "Sdks.json");
        string? previous = Environment.GetEnvironmentVariable(SdkRegistries.OverrideVariable);
        Environment.SetEnvironmentVariable(SdkRegistries.OverrideVariable, overrideFile);
        try
        {
            Require(SdkRegistries.Default() is JsonSdkRegistry, "the override variable must select a JSON registry");
            Require(SdkCommands.Run(SdkCommands.Register, new() { ["sdk"] = first }, SdkRegistries.Default()) == 0 && File.Exists(overrideFile),
                "sdk-register must write the override registry");
            Require(SdkCommands.Run(SdkCommands.Unregister, new() { ["sdk"] = first }, SdkRegistries.Default()) == 0 &&
                SdkRegistries.Default().List().Count == 0, "sdk-unregister --sdk");
            Error(() => SdkCommands.Run(SdkCommands.Register, new() { ["sdk"] = root }, SdkRegistries.Default()));
        }
        finally
        {
            Environment.SetEnvironmentVariable(SdkRegistries.OverrideVariable, previous);
        }
    }

    // JSON 등록부: 읽기는 틀린 항목을 이유와 함께 빼고, 쓰기는 그 항목과 모르는 칸을 보존한다. 깨졌거나 판을 모르는 파일은 쓰지 않는다.
    private static void JsonFileRobustness(string root, string first, string second)
    {
        string file = Path.Combine(root, "Sdks.json");
        Directory.CreateDirectory(root);
        var initial = new JsonObject
        {
            ["fileVersion"] = 1,
            ["note"] = "kept",
            ["sdks"] = new JsonArray(
                new JsonObject { ["id"] = 5 },
                new JsonObject { ["id"] = "{00000000-0000-0000-0000-000000000003}", ["path"] = "relative/sdk" },
                new JsonObject { ["id"] = "{00000000-0000-0000-0000-000000000004}", ["path"] = Path.GetFullPath(first), ["extra"] = true })
        };
        File.WriteAllText(file, initial.ToJsonString());
        var registry = new JsonSdkRegistry(file);
        var problems = new List<string>();
        Require(registry.List(problems).Single().Id == "{00000000-0000-0000-0000-000000000004}" && problems.Count == 2 &&
            problems.Any(problem => problem.Contains("not an absolute path", StringComparison.Ordinal)), "JSON: unreadable entries are reported: " +
            string.Join("; ", problems));
        registry.Register(second);
        JsonObject saved = JsonNode.Parse(File.ReadAllText(file))!.AsObject();
        JsonArray sdks = saved["sdks"]!.AsArray();
        Require(saved["note"]!.GetValue<string>() == "kept" && sdks.Count == 4 && sdks[0]!["id"]!.GetValue<int>() == 5 &&
            sdks[2]!["extra"]!.GetValue<bool>() && registry.List().Count == 2, "JSON: registering must keep unreadable entries and unknown fields");
        Require(registry.Unregister("{00000000-0000-0000-0000-000000000004}") && JsonNode.Parse(File.ReadAllText(file))!["sdks"]!.AsArray().Count == 3,
            "JSON: unregistering removes only that entry");

        foreach (string text in new[] { "{ broken", "{ \"fileVersion\": 2, \"sdks\": [] }", "{ \"fileVersion\": 1, \"sdks\": {} }",
            "{ \"fileVersion\": 1, \"fileVersion\": 1, \"sdks\": [] }", "{ \"fileVersion\": 1, \"sdks\": [ { \"id\": \"a\", \"id\": \"b\", \"path\": \"x\" } ] }" })
        {
            File.WriteAllText(file, text);
            var unreadable = new List<string>();
            Require(registry.List(unreadable).Count == 0 && unreadable.Count == 1, "JSON: an unreadable file lists nothing and says why: " + text);
            try
            {
                registry.Register(first);
                throw new InvalidOperationException("JSON: registering into an unreadable file must fail: " + text);
            }
            catch (InvalidDataException error) when (error.Message.Contains("Next:", StringComparison.Ordinal))
            {
            }

            Require(File.ReadAllText(file) == text, "JSON: an unreadable registry file must stay unchanged: " + text);
        }
    }

    // 교차 프로세스 잠금: 자식 프로세스 둘이 같은 등록부에 동시에 등록해도 항목을 잃지 않는다(JSON은 잠금 파일, Windows 레지스트리는 사용자 SID
    // 전역 mutex). 같은 프로세스 안 시험(Concurrency)과 달리 운영체제 잠금이 프로세스 사이에서 배제하는지 본다.
    private static async Task CrossProcessAsync(string file)
    {
        const int perWriter = 12;
        string writer = typeof(GameProjectTests).Assembly.Location;
        async Task Run(string kind, string target)
        {
            ProcessResult[] results = await Task.WhenAll(new[] { "A", "B" }.Select(prefix => ProcessRunner.RunAsync(new("dotnet",
                [writer, "--registry-writer", kind, target, prefix, perWriter.ToString(System.Globalization.CultureInfo.InvariantCulture)],
                Path.GetDirectoryName(writer)!, Timeout: TimeSpan.FromMinutes(5)))));
            Require(results.All(result => result.ExitCode == 0), kind + " registry writers failed: " + string.Join("\n", results.Select(result => result.StdOut + result.StdErr)));
            ISdkRegistry registry = kind == "json" ? new JsonSdkRegistry(target) : OperatingSystem.IsWindows() ? new WindowsSdkRegistry(target) : throw new PlatformNotSupportedException();
            Require(registry.List().Count == 2 * perWriter, $"{kind}: concurrent registrations from two processes lost entries: {registry.List().Count}");
        }

        await Run("json", file);
        if (OperatingSystem.IsWindows())
        {
            string subKey = @"Software\Rocks\Tests\" + Guid.NewGuid().ToString("B");
            try
            {
                await Run("windows", subKey);
            }
            finally
            {
                Microsoft.Win32.Registry.CurrentUser.DeleteSubKeyTree(subKey, throwOnMissingSubKey: false);
            }
        }
    }

    // 잠금 경합: 자식이 잠금을 쥐고 HELD를 쓰면, 부모의 등록은 경합을 관찰하고(hook) 끝나지 않은 채 기다리다가, gate(표준 입력 한 줄)로 자식이 놓은 뒤
    // 성공한다. 순서는 신호와 gate가 정하고 시간 대기는 쓰지 않는다(hook 대기의 상한은 멈춤 방지일 뿐이다).
    private static async Task ContentionAsync(string file)
    {
        string writer = typeof(GameProjectTests).Assembly.Location;
        var start = new System.Diagnostics.ProcessStartInfo("dotnet", [writer, "--registry-lock-holder", file])
        {
            UseShellExecute = false,
            RedirectStandardInput = true,
            RedirectStandardOutput = true
        };
        using var holder = System.Diagnostics.Process.Start(start)!;
        Require(holder.StandardOutput.ReadLine() == "HELD", "the lock holder did not take the lock");
        using var contended = new ManualResetEventSlim();
        SdkRegistries.ContentionObserved = _ => contended.Set();
        try
        {
            Task<string> register = Task.Run(() => new JsonSdkRegistry(file).Register(Path.Combine(Path.GetDirectoryName(file)!, "Contended")));
            Require(contended.Wait(TimeSpan.FromMinutes(2)), "registration did not observe the held lock");
            Require(!register.IsCompleted, "registration must wait while another process holds the lock");
            holder.StandardInput.WriteLine();
            holder.StandardInput.Flush();
            await holder.WaitForExitAsync();
            string id = await register;
            Require(holder.ExitCode == 0 && new JsonSdkRegistry(file).List().Any(entry => entry.Id == id), "registration after the lock was released");
        }
        finally
        {
            SdkRegistries.ContentionObserved = null;
        }
    }

    /// <summary>교차 프로세스 시험의 자식 본문이다: 접두가 붙은 SDK 경로 count개를 등록한다.</summary>
    internal static void WriteRegistry(string kind, string target, string prefix, int count)
    {
        ISdkRegistry registry = kind == "json" ? new JsonSdkRegistry(target)
            : OperatingSystem.IsWindows() ? new WindowsSdkRegistry(target) : throw new PlatformNotSupportedException(kind);
        for (int index = 0; index < count; ++index)
        {
            registry.Register(Path.Combine(Path.GetTempPath(), "rocks-registry-writer", prefix + index.ToString(System.Globalization.CultureInfo.InvariantCulture)));
        }
    }

    // 등록·해제는 등록부 잠금 안에서 하므로 동시에 등록해도 항목을 잃지 않는다.
    private static void Concurrency(string file)
    {
        const int writers = 16;
        string[] paths = [.. Enumerable.Range(0, writers).Select(index => Path.Combine(Path.GetDirectoryName(file)!, "Sdk" + index))];
        Parallel.For(0, writers, new ParallelOptions { MaxDegreeOfParallelism = writers }, index => new JsonSdkRegistry(file).Register(paths[index]));
        IReadOnlyList<SdkRegistration> entries = new JsonSdkRegistry(file).List();
        Require(entries.Count == writers && paths.All(path => entries.Any(entry => Same(entry.Path, path))), "concurrent registrations lost entries: " + entries.Count);
    }

    // 등록은 같은 경로면 같은 ID이고, ID(대소문자 무관)·경로로 지운다.
    private static void Exercise(ISdkRegistry registry, string first, string second, string what)
    {
        Require(registry.List().Count == 0, what + ": a new registry is empty");
        string id = registry.Register(first);
        Require(Guid.TryParse(id, out _) && id.StartsWith('{') && registry.Register(first + Path.DirectorySeparatorChar) == id,
            what + ": registering the same path again keeps its ID");
        string other = registry.Register(second);
        Require(other != id && registry.List().Count == 2, what + ": two SDKs");
        Require(registry.Unregister(id.ToLowerInvariant()) && registry.List().Single().Id == other, what + ": unregister by ID");
        Require(!registry.Unregister(id), what + ": unregistering twice");
        Require(registry.Unregister(second) && registry.List().Count == 0, what + ": unregister by path");
        registry.Register(first);
    }

    private static void Snapshot(string root)
    {
        string project = Path.Combine(root, "Game");
        string sdk = Path.Combine(root, "Sdk");
        Directory.CreateDirectory(sdk);
        string output = GameProjectLayout.DefaultOutput(project, "Game", NativeConfiguration.Debug);
        Write(project, "Game.Build.cs", "// rules");
        Write(project, "Game.Target.cs", "// target");
        Write(project, "Source/Main.cpp", "int main() { return 0; }");
        Write(project, "Source/Tools/Extra.Build.cs", "// nested rules");
        Write(project, "Source/Saved/Kept.txt", "nested Saved is an input");
        Write(project, "Source/Intermediate/Kept.txt", "nested Intermediate is an input");
        Write(project, "Source/out/Kept.txt", "nested out is an input");
        Write(project, "Source/Game.slnx", "nested solution is an input");
        Write(project, ".editorconfig", "dot files are inputs");
        string Capture() => GameInputSnapshot.Capture(project, output, sdk, []);
        string baseline = Capture();

        // 빼는 곳은 만들고 바꿔도 snapshot이 같다. .vs 파일은 쓰기 공유 없이 연 채로 둔다(Visual Studio가 Browse.VC.db를 그렇게 연다).
        Write(project, ".vs/Game/v18/Browse.VC.db", "database");
        Write(project, "Source/.cache/index", "nested dot directory");
        Write(project, "Saved/Crashes/crash.dmp", "dump");
        // Intermediate/는 편집기가 실행 중에 쓴다(Sparks 사전, 에셋 색인 캐시 — ProjectFiles 개정 23).
        Write(project, "Intermediate/Sparks/Project.sparkdict.json", "{}");
        Write(project, "Intermediate/AssetIndex.cache", "cache");
        Write(project, "Intermediate/Copy.Build.cs", "// a copy is not a rule");
        Write(project, "out/windows-game-release/action-report.json", "{}");
        Write(project, "out/ProjectFiles/Game.vcxproj", "<Project />");
        Write(project, "out/windows-game-release/Copy.Build.cs", "// a copy is not a rule");
        Write(project, "Saved/Copy.Target.cs", "// a copy is not a rule");
        Write(project, ".vs/Copy.Build.cs", "// a copy is not a rule");
        Write(project, "Game.slnx", "<Solution />");
        Write(output, "obj/a.obj", "object");
        using (new FileStream(Path.Combine(project, ".vs/Game/v18/Browse.VC.db"), FileMode.Open, FileAccess.ReadWrite, FileShare.None))
        {
            Require(Capture() == baseline, "excluded paths must not change the game input snapshot");
        }

        Require(GameProjectLayout.RuleFiles(project, output, sdk).Select(file => Path.GetRelativePath(project, file).Replace('\\', '/'))
            .SequenceEqual(["Game.Build.cs", "Game.Target.cs", "Source/Tools/Extra.Build.cs"]), "rule discovery must skip excluded directories: " +
            string.Join(", ", GameProjectLayout.RuleFiles(project, output, sdk)));

        // 명시 입력과 그 아래는 제외 규칙과 무관하다.
        Require(GameInputSnapshot.Capture(project, output, sdk, [Path.Combine(project, "Saved/Crashes/crash.dmp")]) != baseline,
            "an explicit input under an excluded directory must be captured");
        foreach ((string input, string changed) in new[] { ("Saved", "Saved/Crashes/crash.dmp"), ("Source", "Source/.cache/index"), (".vs", ".vs/Copy.Build.cs") })
        {
            string explicitBaseline = GameInputSnapshot.Capture(project, output, sdk, [Path.Combine(project, input)]);
            string path = Path.Combine(project, changed);
            string text = File.ReadAllText(path);
            File.WriteAllText(path, text + " changed");
            Require(GameInputSnapshot.Capture(project, output, sdk, [Path.Combine(project, input)]) != explicitBaseline,
                $"{changed} under the explicit input {input} must be captured");
            File.WriteAllText(path, text);
        }

        // 프로젝트 안에 둔 SDK는 규칙 탐색에서 빠진다.
        string innerSdk = Path.Combine(project, "Sdk");
        Write(innerSdk, "Copy.Build.cs", "// SDK files are not game rules");
        Require(!GameProjectLayout.RuleFiles(project, output, innerSdk).Any(file => file.StartsWith(innerSdk, StringComparison.OrdinalIgnoreCase)),
            "rule discovery must skip an SDK inside the project");
        Directory.Delete(innerSdk, recursive: true);

        // 입력은 지금처럼 잡는다: 소스, 중첩된 Saved/·out/, 점 파일.
        foreach (string input in new[] { "Source/Main.cpp", "Source/Saved/Kept.txt", "Source/Intermediate/Kept.txt", "Source/out/Kept.txt", "Source/Game.slnx", ".editorconfig" })
        {
            string path = Path.Combine(project, input);
            string text = File.ReadAllText(path);
            File.WriteAllText(path, text + " changed");
            Require(Capture() != baseline, input + " must stay a game input");
            File.WriteAllText(path, text);
        }

        Require(Capture() == baseline, "restoring the inputs must restore the snapshot");
        // out·Saved·.slnx는 호스트와 무관하게 대소문자를 가리지 않는다(macOS 기본 볼륨도 가리지 않는다).
        Require(GameProjectLayout.IsExcluded(project, Path.Combine(project, "out")) && GameProjectLayout.IsExcluded(project, Path.Combine(project, "SAVED", "x")) &&
            GameProjectLayout.IsExcluded(project, Path.Combine(project, "OUT", "x")) && GameProjectLayout.IsExcluded(project, Path.Combine(project, "Game.SLNX")) &&
            GameProjectLayout.IsExcluded(project, Path.Combine(project, "INTERMEDIATE", "x")) &&
            !GameProjectLayout.IsExcluded(project, project) && !GameProjectLayout.IsExcluded(project, Path.Combine(root, ".outside")), "exclusion edge cases");

        // 규칙 탐색은 링크를 따라가지 않고 거부한다(입력 snapshot과 같다).
        string target = Path.Combine(root, "LinkTarget");
        Write(target, "Linked.Build.cs", "// behind a link");
        string link = Path.Combine(project, "Source", "Linked");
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

        try
        {
            GameProjectLayout.RuleFiles(project, output, sdk);
            throw new InvalidOperationException("rule discovery followed a link");
        }
        catch (IOException error) when (error.Message.Contains("cannot follow links", StringComparison.Ordinal))
        {
        }
        finally
        {
            Directory.Delete(link);
        }
    }

    private static async Task CleanAsync(string root)
    {
        string project = Path.Combine(root, "Game");
        Directory.CreateDirectory(project);
        Dictionary<string, string> Options(params (string Key, string Value)[] extra)
        {
            var options = new Dictionary<string, string> { ["project"] = project, ["target"] = "Game", ["configuration"] = "Debug" };
            foreach ((string key, string value) in extra)
            {
                options[key] = value;
            }

            return options;
        }

        string output = GameProjectLayout.DefaultOutput(project, "Game", NativeConfiguration.Debug);
        Require(Path.GetFileName(output) == $"{GameProjectLayout.HostPlatformName}-game-debug", "game output name: " + output);
        Require(await CleanCommand.RunAsync(Options(), CancellationToken.None) == 0, "a missing game output is nothing to clean");
        Write(output, "bin/Game.exe", "x");
        await Expect(() => CleanCommand.RunAsync(Options(), CancellationToken.None), "has no .native-build.lock");
        Write(output, CleanCommand.OutputMarker, "");
        string other = GameProjectLayout.DefaultOutput(project, "Game", NativeConfiguration.Release);
        Write(other, "bin/Game.exe", "release");
        Require(await CleanCommand.RunAsync(Options(), CancellationToken.None) == 0, "game clean");
        Require(Directory.EnumerateFileSystemEntries(output).Select(Path.GetFileName).Order(StringComparer.Ordinal)
            .SequenceEqual([CleanCommand.OutputMarker, ".rocks-invocation.lock"], StringComparer.Ordinal), "game clean must keep only the lock files");
        Require(File.Exists(Path.Combine(other, "bin/Game.exe")), "game clean must not touch another configuration");

        // 네이티브 빌드 전에 실패한 출력(호출 잠금만 있다)도 Rocks 출력이라 비운다 — 실패한 빌드 뒤 Rebuild가 막히지 않는다.
        string failed = GameProjectLayout.DefaultOutput(project, "Game", NativeConfiguration.Development);
        Write(failed, ".rocks-invocation.lock", "");
        Write(failed, "game-build-evidence.json", "{}");
        Require(await CleanCommand.RunAsync(Options(("configuration", "Development")), CancellationToken.None) == 0 &&
            Directory.EnumerateFileSystemEntries(failed).Select(Path.GetFileName).SequenceEqual([".rocks-invocation.lock"]),
            "an output with the invocation lock and a build record is a Rocks output");
        // 호출 잠금만 있고 실행 기록이 없으면(예: 생성 영역 밖의 다른 잠금 사용자) 거부한다.
        Write(failed, "kept.txt", "x");
        await Expect(() => CleanCommand.RunAsync(Options(("configuration", "Development")), CancellationToken.None), "has no .native-build.lock");
        // 프로젝트 파일 생성 영역은 호출 잠금과 실행 기록이 있어도 늘 거부한다(게임·엔진 모두).
        string projectFiles = Path.Combine(project, "out", "ProjectFiles");
        Write(projectFiles, ".rocks-invocation.lock", "");
        Write(projectFiles, "action-report.json", "{}");
        Write(projectFiles, "Game.vcxproj", "<Project />");
        await Expect(() => CleanCommand.RunAsync(Options(("output", projectFiles)), CancellationToken.None), "generated project files area");
        await Expect(() => CleanCommand.RunAsync(Options(("output", Path.Combine(projectFiles, "Programs"))), CancellationToken.None), "generated project files area");
        await Expect(() => CleanCommand.CleanAsync(root, Path.Combine(root, "out", "ProjectFiles"), CancellationToken.None), "generated project files area");
        Require(File.Exists(Path.Combine(projectFiles, "Game.vcxproj")), "clean touched the project files area");

        await Expect(() => CleanCommand.RunAsync(Options(("output", Path.Combine(project, "out"))), CancellationToken.None), "only build outputs under");
        await Expect(() => CleanCommand.RunAsync(Options(("output", Path.Combine(project, "Source"))), CancellationToken.None), "only build outputs under");
        await Expect(() => CleanCommand.RunAsync(Options(("output", Path.Combine(root, "out", "x"))), CancellationToken.None), "only build outputs under");
        await Expect(() => CleanCommand.RunAsync(Options(("root", root)), CancellationToken.None), "belong to engine targets");
        await Expect(() => CleanCommand.RunAsync(Options(("platform", "android")), CancellationToken.None), "belong to engine targets");
    }

    // 다중 구성 SDK 조립(Docs/Design/ProjectFiles.ko.md 10.3절, V10의 내보내기 오류): Libraries/·Metadata/는 구성 디렉터리로 가고, 한 벌 파일은
    // 구성마다 같아야 하며 한 구성에만 있어도 오류다. 실패하면 대상이 생기지 않고 stage도 남지 않는다.
    private static void Assembly(string root)
    {
        Directory.CreateDirectory(root);
        string Stage(string name, params (string Path, string Text)[] files)
        {
            string directory = Path.Combine(root, "stage-" + name);
            foreach ((string path, string text) in files)
            {
                Write(directory, path, text);
            }

            return directory;
        }

        string destination = Path.Combine(root, "Sdk");
        using (var assembly = new SdkAssembly(destination))
        {
            string[] debug = assembly.Merge(NativeConfiguration.Debug, Stage("debug", ("Headers/M/0/M.h", "header"), ("Libraries/M.lib", "debug"),
                ("Metadata/M/M.rocksmeta.json", "meta"), ("Tools/Tool.dll", "tool")));
            Require(debug.SequenceEqual(["Configurations/Debug/Libraries/M.lib", "Configurations/Debug/Metadata/M/M.rocksmeta.json"]),
                "per-configuration files go under Configurations/Debug: " + string.Join(", ", debug));
            assembly.Merge(NativeConfiguration.Release, Stage("release", ("Headers/M/0/M.h", "header"), ("Libraries/M.lib", "release"),
                ("Metadata/M/M.rocksmeta.json", "meta"), ("Tools/Tool.dll", "tool")));
            assembly.RequireSameSharedFiles();
            try
            {
                assembly.Merge(NativeConfiguration.Development, Stage("development", ("Headers/M/0/M.h", "other header")));
                throw new InvalidOperationException("a configuration-independent file that differs must fail the export");
            }
            catch (InvalidOperationException error) when (error.Message.Contains("SDK file Headers/M/0/M.h differs between the Debug and Development", StringComparison.Ordinal))
            {
            }
        }

        using (var assembly = new SdkAssembly(destination))
        {
            assembly.Merge(NativeConfiguration.Debug, Stage("debug-extra", ("Headers/M/0/M.h", "header"), ("Headers/M/0/Extra.h", "extra")));
            assembly.Merge(NativeConfiguration.Release, Stage("release-extra", ("Headers/M/0/M.h", "header")));
            try
            {
                assembly.RequireSameSharedFiles();
                throw new InvalidOperationException("a configuration-independent file in one configuration only must fail the export");
            }
            catch (InvalidOperationException error) when (error.Message.Contains("Headers/M/0/Extra.h is in the Debug configuration but not in Release", StringComparison.Ordinal))
            {
            }

            try
            {
                assembly.Publish();
                throw new InvalidOperationException("publishing an assembly without a built configuration must fail");
            }
            catch (InvalidOperationException error) when (error.Message.Contains("no configuration to publish", StringComparison.Ordinal))
            {
            }
        }

        Require(!Directory.Exists(destination) && !Directory.EnumerateDirectories(root, "Sdk.staging-*").Any(), "a failed assembly must leave no SDK or stage");
        Directory.CreateDirectory(destination);
        try
        {
            using var existing = new SdkAssembly(destination);
            throw new InvalidOperationException("an existing SDK destination must be rejected");
        }
        catch (IOException error) when (error.Message.Contains("already exists", StringComparison.Ordinal))
        {
        }

        // new-project(Docs/Design/ProjectFiles.ko.md 11절): 이름 검사, 두 단계 치환, 템플릿 철자 검사.
        NewProjectCommand.ValidateName("MyGame", ["Core", "Launch"]);
        foreach (string bad in new[] { "Ab", "lowercase", "Bad-Name", "Rocks", "ROCKS", "RocksSdk", "Std", "Posix", "Core", "LAUNCH", "Class", "Namespace",
            "A23456789012345678901234567890123", "CON", "Nul", "COM1", "Lpt9", "Errno", "Stdin", "Stderr", "Near", "Far", "Interface", "Linux", "Unix", "Small",
            "Hyper", "Pascal", "Cdecl" })
        {
            Error(() => NewProjectCommand.ValidateName(bad, ["Core", "Launch"]));
        }

        Require(NewProjectCommand.Replace("FoundationTemplate FOUNDATIONTEMPLATE foundationtemplate Foundationtemplate", "FoundationTemplate", "Zed") ==
            "Zed ZED zed Foundationtemplate", "three spellings, case sensitive");
        // 템플릿 이름을 담은 이름은 쓰기 전에 거부한다(대소문자 무시).
        NewProjectCommand.RequireDistinctFromTemplate("Zed", "FoundationTemplate");
        Error(() => NewProjectCommand.RequireDistinctFromTemplate("FoundationTemplateX", "FoundationTemplate"));
        Error(() => NewProjectCommand.RequireDistinctFromTemplate("MyFoundationtemplate", "FoundationTemplate"));
        string templateRoot = Path.Combine(root, "template");
        Write(templateRoot, NewProjectCommand.TemplateFile, "{ \"fileVersion\": 1, \"templateName\": \"FixtureTemplate\", \"description\": \"x\", " +
            "\"ignore\": [\"Template.json\"], \"replaceInExtensions\": [\".h\"] }");
        Write(templateRoot, "Source/FixtureTemplate.h", "namespace fixturetemplate {}");
        NewProjectCommand.CheckTemplate(NewProjectCommand.ReadTemplate(templateRoot));
        Write(templateRoot, "Source/Mixed.h", "struct Fixturetemplate;");
        try
        {
            NewProjectCommand.CheckTemplate(NewProjectCommand.ReadTemplate(templateRoot));
            throw new InvalidOperationException("a mixed template spelling must be rejected");
        }
        catch (InvalidDataException error) when (error.Message.Contains("'Fixturetemplate'", StringComparison.Ordinal))
        {
        }

        // 복사 대상: 빌드·IDE 산출물(out/·Saved/·점 디렉터리·최상위 *.slnx)은 기본으로 빼고, ignore는 파일·디렉터리·glob을 받는다.
        File.Delete(Path.Combine(templateRoot, "Source/Mixed.h"));
        Write(templateRoot, NewProjectCommand.TemplateFile, "{ \"fileVersion\": 1, \"templateName\": \"FixtureTemplate\", \"description\": \"x\", " +
            "\"ignore\": [\"Template.json\", \"Docs/\", \"*.md\", \"Source/Gen?.h\"], \"replaceInExtensions\": [\".h\"] }");
        foreach (string produced in new[] { "out/windows-x-debug/a.obj", "out/ProjectFiles/X.vcxproj", ".vs/X/db", "Saved/Crashes/x.dmp", "X.slnx",
            "Docs/Guide.txt", "README.md", "Source/Gen1.h" })
        {
            Write(templateRoot, produced, "x");
        }

        string[] copied = [.. NewProjectCommand.Files(NewProjectCommand.ReadTemplate(templateRoot)).Select(file => file.Relative)];
        Require(copied.SequenceEqual(["Source/FixtureTemplate.h"]), "template files to copy: " + string.Join(", ", copied));

        // 인코딩: 엄격한 UTF-8, BOM 여부를 돌려주고, NUL 바이트와 잘못된 바이트는 거부한다.
        string text = Path.Combine(templateRoot, "encoded.h");
        File.WriteAllBytes(text, [0xEF, 0xBB, 0xBF, (byte)'a']);
        Require(NewProjectCommand.ReadText(text) == ("a", true), "BOM is reported and stripped from the text");
        File.WriteAllBytes(text, [(byte)'a', 0, (byte)'b']);
        try
        {
            NewProjectCommand.ReadText(text);
            throw new InvalidOperationException("a NUL byte must be rejected");
        }
        catch (InvalidDataException error) when (error.Message.Contains("NUL", StringComparison.Ordinal))
        {
        }

        File.WriteAllBytes(text, [(byte)'a', 0xC3, 0x28]);
        try
        {
            NewProjectCommand.ReadText(text);
            throw new InvalidOperationException("invalid UTF-8 must be rejected");
        }
        catch (InvalidDataException error) when (error.Message.Contains("not valid UTF-8", StringComparison.Ordinal))
        {
        }

        Write(templateRoot, NewProjectCommand.TemplateFile, "{ \"fileVersion\": 1, \"templateName\": \"FixtureTemplate\", \"description\": \"x\", " +
            "\"ignore\": [], \"replaceInExtensions\": [], \"extra\": 1 }");
        try
        {
            NewProjectCommand.ReadTemplate(templateRoot);
            throw new InvalidOperationException("an unknown Template.json field must be rejected");
        }
        catch (InvalidDataException error) when (error.Message.Contains("unknown field 'extra'", StringComparison.Ordinal))
        {
        }

        // 에디터가 쓰는 선택 필드(11.2절): 문자열이고 비지 않아야 한다.
        static string WithOptional(string fields) => "{ \"fileVersion\": 1, \"templateName\": \"FixtureTemplate\", \"description\": \"x\", " +
            "\"ignore\": [], \"replaceInExtensions\": [], " + fields + " }";
        Write(templateRoot, NewProjectCommand.TemplateFile,
            WithOptional("\"displayName\": \"Fixture\", \"category\": \"Games\", \"sortKey\": \"1\""));
        NewProjectCommand.ReadTemplate(templateRoot);
        foreach ((string fields, string expected) in new[]
        {
            ("\"displayName\": 1", "'displayName' must be a string"),
            ("\"category\": \"\"", "'category' must not be empty"),
            ("\"sortKey\": null", "'sortKey' must be a string"),
        })
        {
            Write(templateRoot, NewProjectCommand.TemplateFile, WithOptional(fields));
            try
            {
                NewProjectCommand.ReadTemplate(templateRoot);
                throw new InvalidOperationException($"a wrong optional Template.json field must be rejected: {fields}");
            }
            catch (InvalidDataException error) when (error.Message.Contains(expected, StringComparison.Ordinal))
            {
            }
        }

        // 실패한 new-project는 제가 만든 것만 지운다: 있던 파일은 덮지 않고, 그사이 들어온 파일과 그 폴더는 남긴다.
        string createdRoot = Path.Combine(templateRoot, "created");
        Directory.CreateDirectory(createdRoot);
        string keptFile = Path.Combine(createdRoot, "existing.txt");
        File.WriteAllText(keptFile, "kept");
        var created = new CreatedEntries();
        created.CreateDirectory(Path.Combine(createdRoot, "a", "b"));
        created.CreateDirectory(Path.Combine(createdRoot, "c"));
        using (FileStream made = created.CreateFile(Path.Combine(createdRoot, "a", "b", "made.json")))
        {
            made.WriteByte(1);
        }

        File.WriteAllText(Path.Combine(createdRoot, "a", "b", "made.json." + new string('0', 32) + ".tmp"), "left by a stopped tool");
        string foreign = Path.Combine(createdRoot, "c", "foreign.txt");
        File.WriteAllText(foreign, "kept");
        try
        {
            using FileStream taken = created.CreateFile(keptFile);
            throw new InvalidOperationException("an existing file must not be opened as a new one");
        }
        catch (IOException)
        {
        }

        created.Remove();
        Require(File.ReadAllText(keptFile) == "kept" && File.ReadAllText(foreign) == "kept" && !Directory.Exists(Path.Combine(createdRoot, "a")),
            "a failed new-project removes only what it created");

        // 게임 프로젝트 파일의 구성은 SDK 구성 ∩ IDE 구성이다(구성 순서, Coverage는 빠진다).
        Require(GameProjectFiles.Configurations(["Release", "Coverage", "Asan", "Development"])
            .SequenceEqual([NativeConfiguration.Development, NativeConfiguration.Release, NativeConfiguration.Asan]) &&
            GameProjectFiles.Configurations(["Coverage"]).Length == 0, "game project files configuration intersection");

        // 구성 목록: 쉼표·세미콜론, 구성 순서로 정렬, 이름은 정확히, 중복·빈 칸 거부.
        Require(SdkExportCommand.Parse("Release;Debug").SequenceEqual([NativeConfiguration.Debug, NativeConfiguration.Release]) &&
            SdkExportCommand.Parse("Debug, Development").SequenceEqual([NativeConfiguration.Debug, NativeConfiguration.Development]), "configuration list parsing");
        foreach (string bad in new[] { "debug", "Debug,Debug", "", "Debug,", "Fast" })
        {
            Error(() => SdkExportCommand.Parse(bad));
        }

        EditorVariant(root, Stage);
        ServerVariant(root, Stage);
    }

    // SDK Editor 변형(Docs/Design/RocksStrata 30.4절 1): 변형 목록 파싱, Editor 빌드 명령줄, 빌드 출력 모양의 구성 디렉터리 배치, 한 벌 파일을 변형마다
    // 따로 비교(Release에는 Editor 변형이 없다).
    private static void EditorVariant(string root, Func<string, (string Path, string Text)[], string> stage)
    {
        Require(SdkExportCommand.ParseVariants("Game").SequenceEqual([SdkVariant.Game]) &&
            SdkExportCommand.ParseVariants("Editor;Game").SequenceEqual([SdkVariant.Game, SdkVariant.Editor]) &&
            SdkExportCommand.ParseVariants("Server, Game").SequenceEqual([SdkVariant.Game, SdkVariant.Server]) &&
            SdkExportCommand.ParseVariants("Game+Editor+Server").Count == 3, "variant list parsing");
        foreach (string bad in new[] { "Editor", "Server", "Editor+Server", "game", "Game+Game", "Game+Server+Server", "", "Game,", "Game+Client", "Game+2" })
        {
            Error(() => SdkExportCommand.ParseVariants(bad));
        }

        Require(SdkExportCommand.EditorConfigurations.SequenceEqual([NativeConfiguration.Debug, NativeConfiguration.Development]),
            "the Editor variant is exported for Debug and Development (no shipping editor)");
        string[] arguments = SdkExportCommand.VariantBuildArguments(new(StringComparer.Ordinal)
        {
            ["root"] = "R",
            ["target"] = "Engine",
            ["destination"] = "D",
            ["register"] = "on",
            ["variants"] = "Game+Editor",
            ["jobs"] = "4",
            ["editor-target"] = "RocksStrata",
            ["server-target"] = "EngineServer",
            ["header-checks"] = "off",
            ["output"] = "out/x"
        }, "RocksStrata", NativeConfiguration.Development);
        Require(arguments.SequenceEqual(["build", "--root", "R", "--jobs", "4", "--header-checks", "off", "--target", "RocksStrata", "--configuration", "Development", "--output",
            "out/x-rocksstrata"]), "Editor variant build arguments: " + string.Join(" ", arguments));

        // SDK 도구 빌드(Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.89절 f3-D3): SDK 전용 옵션을 빼고 Development, --output이면 형제 출력이다.
        string[] tool = SdkExportCommand.ToolBuildArguments(new(StringComparer.Ordinal)
        {
            ["root"] = "R",
            ["target"] = "Engine",
            ["destination"] = "D",
            ["configurations"] = "Debug+Release",
            ["variants"] = "Game+Editor",
            ["compiler"] = "clang-cl",
            ["output"] = "out/x"
        }, SdkExportCommand.SparksToolTarget);
        Require(tool.SequenceEqual(["build", "--root", "R", "--compiler", "clang-cl", "--target", "SparksCli", "--configuration", "Development",
            "--output", "out/x-sparkscli"]), "SDK tool build arguments: " + string.Join(" ", tool));

        // 도구 배치(32.91절 f3r-D3): 실행 파일·공유 라이브러리·버전 붙은 .so·pdb를 싣고 import 라이브러리는 싣지 않는다.
        string toolBin = Path.Combine(root, "ToolBin");
        string toolExecutable = OperatingSystem.IsWindows() ? "Tool.exe" : "Tool";
        foreach (string file in new[] { toolExecutable, "Tool.pdb", "dep.dll", "libdep.so.1", "Tool.lib", "Tool.exp" })
        {
            Write(toolBin, file, file);
        }

        using (var toolAssembly = new SdkAssembly(Path.Combine(root, "ToolSdk")))
        {
            Failure(() => toolAssembly.AddTool("Missing", toolBin));
            toolAssembly.AddTool("Tool", toolBin);
            string[] staged = Directory.GetDirectories(root, "ToolSdk.staging-*");
            Require(staged.Length == 1, "one tool stage");
            string[] names = [.. Directory.GetFiles(Path.Combine(staged[0], "Tools", "Tool")).Select(Path.GetFileName).Order(StringComparer.Ordinal)!];
            string[] expectedNames = [.. new[] { toolExecutable, "Tool.pdb", "dep.dll", "libdep.so.1" }.Order(StringComparer.Ordinal)];
            Require(names.SequenceEqual(expectedNames), "SDK tool files: " + string.Join(", ", names));
        }

        // 동반 파일(32.91절 f3r-D1): 같은 이름은 내용이 같으면 하나로 받고, 다르면 두 출처를 넣은 오류다.
        string editorBin = Path.Combine(root, "CompanionStage", "bin");
        Write(editorBin, "RocksStrata.exe", "editor");
        Write(editorBin, "shared.dll", "same");
        string first = Put(Path.Combine(root, "first-bin"), "Worker.exe", "worker");
        string firstShared = Put(Path.Combine(root, "first-bin"), "common.dll", "common");
        string secondShared = Put(Path.Combine(root, "second-bin"), "common.dll", "common");
        string sameAsOutput = Put(Path.Combine(root, "second-bin"), "shared.dll", "same");
        InstalledSdk.CopyCompanions(editorBin, [first, firstShared, secondShared, sameAsOutput], "RocksStrata");
        Require(File.ReadAllText(Path.Combine(editorBin, "common.dll")) == "common" && File.Exists(Path.Combine(editorBin, "Worker.exe")),
            "equal companion files are taken once");
        string differs = Put(Path.Combine(root, "third-bin"), "common.dll", "other");
        string message = Failure(() => InstalledSdk.CopyCompanions(editorBin, [differs], "RocksStrata"));
        Require(message.Contains(differs, StringComparison.Ordinal) && message.Contains("the RocksStrata build output", StringComparison.Ordinal),
            "a differing companion names both sources: " + message);
        string otherBin = Path.Combine(root, "CompanionStage2", "bin");
        Directory.CreateDirectory(otherBin);
        message = Failure(() => InstalledSdk.CopyCompanions(otherBin, [firstShared, differs], "RocksStrata"));
        Require(message.Contains(differs, StringComparison.Ordinal) && message.Contains(firstShared, StringComparison.Ordinal),
            "two differing companions name each other: " + message);

        string destination = Path.Combine(root, "EditorSdk");
        using var assembly = new SdkAssembly(destination);
        assembly.Merge(NativeConfiguration.Debug, stage("editor-game-debug", [("Headers/M/0/M.h", "header"), ("Libraries/M.lib", "debug")]));
        string[] editor = assembly.Merge(NativeConfiguration.Debug, stage("editor-debug", [("Editor/Headers/M/0/M.h", "editor header"),
            ("Editor/bin/RocksStrata.exe", "exe"), ("Editor/lib/M.lib", "import"), ("Editor/Plugins/P/Binaries/Win64/P.dll", "plugin"),
            ("Editor/Metadata/M/M.rocksmeta.json", "meta"), ("Engine/Config/Engine.json", "config")]), SdkVariant.Editor);
        Require(editor.SequenceEqual(["Configurations/Debug/Editor/Metadata/M/M.rocksmeta.json",
            "Configurations/Debug/Editor/Plugins/P/Binaries/Win64/P.dll", "Configurations/Debug/Editor/bin/RocksStrata.exe",
            "Configurations/Debug/Editor/lib/M.lib"]), "Editor variant output goes under Configurations/Debug/Editor: " + string.Join(", ", editor));
        assembly.Merge(NativeConfiguration.Release, stage("editor-game-release", [("Headers/M/0/M.h", "header"), ("Libraries/M.lib", "release")]));
        // Release는 Editor 변형이 없어도 Editor 한 벌 파일 때문에 실패하지 않는다.
        assembly.RequireSameSharedFiles();
        assembly.Merge(NativeConfiguration.Development, stage("editor-game-development", [("Headers/M/0/M.h", "header"),
            ("Libraries/M.lib", "development")]));
        assembly.Merge(NativeConfiguration.Development, stage("editor-development", [("Editor/bin/RocksStrata.exe", "exe")]), SdkVariant.Editor);
        try
        {
            assembly.RequireSameSharedFiles();
            throw new InvalidOperationException("an Editor shared file in one Editor configuration only must fail the export");
        }
        catch (InvalidOperationException error) when (error.Message.Contains("Editor/Headers/M/0/M.h is in the Debug configuration but not in Development",
            StringComparison.Ordinal))
        {
        }
    }

    // SDK Server 변형(Docs/Design/BuildTargets 3.7절 BS7b): Server/ 아래는 모두 구성 디렉터리로 가고, 공개 헤더는 Game 변형과 한 벌이라 다르면
    // 오류다. 한 벌 파일은 Server 변형을 실은 구성끼리만 비교한다. IDE 계획은 변형이 있는 구성에서만 Server 타깃을 계획한다.
    private static void ServerVariant(string root, Func<string, (string Path, string Text)[], string> stage)
    {
        using var assembly = new SdkAssembly(Path.Combine(root, "ServerSdk"));
        assembly.Merge(NativeConfiguration.Debug, stage("server-game-debug", [("Headers/M/0/M.h", "header"), ("Libraries/M.lib", "game"),
            ("Tools/Tool.dll", "tool")]));
        string[] files = assembly.Merge(NativeConfiguration.Debug, stage("server-debug", [("Headers/M/0/M.h", "header"), ("Server/Libraries/M.lib", "server"),
            ("Server/Metadata/M/M.rocksmeta.json", "meta"), ("Server/Sparks/Schema/M.sparkbind.json", "schema")]), SdkVariant.Server);
        Require(files.SequenceEqual(["Configurations/Debug/Server/Libraries/M.lib", "Configurations/Debug/Server/Metadata/M/M.rocksmeta.json",
            "Configurations/Debug/Server/Sparks/Schema/M.sparkbind.json"]), "Server variant files go under Configurations/Debug/Server: " + string.Join(", ", files));
        // Release에 Server 변형이 없어도, Server 변형이 Tools/를 싣지 않아도 실패하지 않는다.
        assembly.Merge(NativeConfiguration.Release, stage("server-game-release", [("Headers/M/0/M.h", "header"), ("Libraries/M.lib", "release"),
            ("Tools/Tool.dll", "tool")]));
        assembly.RequireSameSharedFiles();
        string message = Failure(() => assembly.Merge(NativeConfiguration.Release, stage("server-release", [("Headers/M/0/M.h", "server header")]),
            SdkVariant.Server));
        Require(message.Contains("SDK file Headers/M/0/M.h differs between the Debug and Release Server builds", StringComparison.Ordinal),
            "a Server variant header that differs from the Game variant fails the export: " + message);

        var without = new SdkConfiguration([], [], null, null, [], null);
        var with = without with { Server = new SdkServerVariant("EngineServer", [], [], null) };
        var target = new ServerProbe();
        Require(!GamePlanning.Builds(target, NativeConfiguration.Release, without) && GamePlanning.Builds(target, NativeConfiguration.Release, with),
            "a Server target is planned only for configurations with the Server variant");

        // SDK가 싣지 않은 엔진 모듈(Docs/Design/BuildTargets 3.14절 BD54)을 쓰면 "모르는 모듈" 대신 까닭을 말한다. 공개, 비공개, 동적 의존과 타깃 목록을 본다.
        SdkExcludedModule[] excluded = [new("Browser", "big files")];
        NativeModuleInput user = new() { Name = "Sample", Sources = [] };
        NativeModuleInput[] users =
        [
            user with { PublicDependencies = ["Browser"] }, user with { PrivateDependencies = ["Core", "browser"] }, user with { DynamicModules = ["Browser"] }
        ];
        foreach (NativeModuleInput module in users)
        {
            string shipped = Failure<ArgumentException>(() => GamePlanning.RequireShipped(target, [module], excluded));
            Require(shipped.StartsWith("Module Sample uses the engine module", StringComparison.Ordinal) && shipped.EndsWith("leaves out: big files.", StringComparison.Ordinal),
                "a dependency on an excluded engine module: " + shipped);
        }

        GamePlanning.RequireShipped(target, [user with { PublicDependencies = ["Core"] }], excluded);
        string selected = Failure<ArgumentException>(() => GamePlanning.RequireShipped(target, [], [new("Probe", "not here")]));
        Require(selected.StartsWith("Target ProbeServer uses the engine module Probe", StringComparison.Ordinal), "a target that selects an excluded module: " + selected);

        // 내보낼 때: 뺀 모듈의 이름과 까닭을 적고, 싣는 모듈이 그 모듈에 의존하면 멈춘다. 고른 모듈만 싣는 타깃은 목록이 없다.
        NativeModuleInput browser = user with { Name = "Browser", ModuleDirectory = "Engine/Source/Runtime/Browser", SdkExclusionReason = "big files" };
        NativeModuleInput world = user with { Name = "World", ModuleDirectory = "Engine/Source/Runtime/World" };
        var library = new LibraryProbe();
        Require(InstalledSdk.Excluded(library, [browser, world], [world]).SequenceEqual(excluded) && InstalledSdk.Excluded(target, [browser, world], [world]).Length == 0,
            "the excluded modules of an exported target");
        string carried = Failure<ArgumentException>(() => InstalledSdk.Excluded(library, [browser, world], [world, browser]));
        Require(carried.StartsWith("Module Browser declares SdkExclusionReason, but target LibraryProbe still builds it", StringComparison.Ordinal),
            "an excluded module that is carried anyway: " + carried);
    }

    private sealed class LibraryProbe : TargetRules
    {
        public override string Name => "LibraryProbe";

        public override IReadOnlyList<string> Modules => [];

        public override bool BuildAllRuntimeModules => true;
    }

    private sealed class ServerProbe : TargetRules
    {
        public override string Name => "ProbeServer";

        public override TargetType Type => TargetType.Server;

        public override IReadOnlyList<string> Modules => ["Probe"];
    }

    // 셸 메뉴 등록(Docs/Design/ProjectFiles.ko.md 12절, PJ8): 임시 하위 키를 Classes·선택기 키로 주어 실제 HKCU Classes에는 쓰지 않는다.
    [System.Runtime.Versioning.SupportedOSPlatform("windows")]
    private static async Task Shell(string root)
    {
        string FakeSdk(string name, int manifest, string engine, bool cli)
        {
            string sdk = Path.Combine(root, name);
            string[] parts = engine.Split('.');
            Write(sdk, SdkAssociation.ManifestName, $"{{ \"Version\": {manifest}, \"EngineVersion\": {{ \"Major\": {parts[0]}, \"Minor\": {parts[1]}, \"Patch\": {parts[2]} }} }}");
            if (cli)
            {
                Write(sdk, "Tools/Rocks.Build.Cli/Rocks.Build.Cli.dll", "");
            }

            // 메뉴 shim이 부르는 SDK 스크립트의 가짜다: 받은 -Project를 파일에 적고 종료 코드를 돌려준다.
            Write(sdk, "Build/GenerateProjectFiles.ps1",
                "param([string] $Project)\nSet-Content -LiteralPath (Join-Path $PSScriptRoot 'received.txt') -Value $Project -Encoding utf8NoBOM\n" +
                "exit $(if ($Project.EndsWith('fail.rocksproject')) { 1 } else { 0 })\n");
            return sdk;
        }

        int current = InstalledSdk.ManifestVersion;
        string low = FakeSdk("Low", current, "0.1.5", true);
        string high = FakeSdk("High", current, "0.2.0", true);
        string oldManifest = FakeSdk("OldManifest", current - 1, "0.3.0", true);
        string noCli = FakeSdk("NoCli", current, "0.4.0", false);
        string broken = FakeSdk("Broken", current, "0.5.0", true);
        File.WriteAllText(Path.Combine(broken, SdkAssociation.ManifestName), "{ \"Version\": " + current + ", \"EngineVersion\": [ }");
        var registry = new MemoryRegistry();
        foreach (string sdk in new[] { low, high, oldManifest, noCli, broken, Path.Combine(root, "Removed") })
        {
            registry.Register(sdk);
        }

        const string testsKey = @"Software\Rocks\Tests";
        string scope = testsKey + @"\" + Guid.NewGuid().ToString("B");
        var locations = new ShellLocations(scope + @"\Classes", scope + @"\ProjectSelector", Path.Combine(root, "shim", "ShellMenu.ps1"));
        string pwsh = Environment.GetEnvironmentVariable("PATH")!.Split(Path.PathSeparator).Select(directory => Path.Combine(directory.Trim('"'), "pwsh.exe"))
            .First(File.Exists);
        string? Value(string key, string name = "")
        {
            using var opened = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(key);
            return opened?.GetValue(name) as string;
        }

        bool HasValue(string key, string name)
        {
            using var opened = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(key);
            return opened?.GetValueNames().Contains(name, StringComparer.OrdinalIgnoreCase) == true;
        }

        string verb = locations.Classes + @"\SystemFileAssociations\.rocksproject\shell\rocksgenproj";
        try
        {
            // 연결이 비어 있으면 기본 연결을 잡는다. 동사는 SystemFileAssociations에 있다. 손상된 manifest는 그 SDK만 버린다.
            ShellSelection selection = ShellRegistration.Write(registry, locations, pwsh);
            Require(Same(selection.Sdk, high), "the selector is the highest valid SDK: " + selection.Sdk);
            string command = Value(verb + @"\command")!;
            Require(Value(verb) == "Generate Visual Studio project files" && command == ShellRegistration.MenuCommand(pwsh, locations.Shim) &&
                !command.Contains("cmd.exe", StringComparison.OrdinalIgnoreCase) && command.EndsWith("-Project \"%1\"", StringComparison.Ordinal),
                "shell menu verb and command: " + command);
            Require(Value(locations.Classes + @"\.rocksproject") == ShellRegistration.ProgId &&
                HasValue(locations.Classes + @"\.rocksproject\OpenWithProgids", ShellRegistration.ProgId) &&
                Same(Value(locations.Selector, "Sdk")!, high) && Value(locations.Selector, "Shim") == locations.Shim, "association and selector values");

            // shim 회귀: %·!·공백·괄호가 든 경로를 그대로 넘기고, 실패하면 종료 코드가 남는다. SDK 스크립트·dotnet이 없으면 안내한다.
            async Task<ProcessResult> Menu(string project, IReadOnlyDictionary<string, string?>? environment = null) => await ProcessRunner.RunAsync(
                // -NonInteractive: 실패 경로의 Enter 대기(Read-Host)가 시험을 멈추지 않게 한다(오류를 쓰고 종료 코드는 그대로다).
                new(pwsh, ["-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", locations.Shim, "-Project", project], root, environment,
                    Timeout: TimeSpan.FromMinutes(2)));
            string tricky = Path.Combine(root, "%USERNAME% !x! (1)", "My Game.rocksproject");
            var ran = await Menu(tricky);
            Require(ran.ExitCode == 0 && File.ReadAllText(Path.Combine(high, "Build", "received.txt")).Trim() == tricky,
                "the menu shim must pass the project path unexpanded: " + ran.StdOut + ran.StdErr);
            var failed = await Menu(Path.Combine(root, "fail.rocksproject"));
            Require(failed.ExitCode == 1, "a failed generation keeps its exit code: " + failed.ExitCode);
            var withoutDotnet = await Menu(tricky, new Dictionary<string, string?>(StringComparer.OrdinalIgnoreCase)
            {
                ["PATH"] = Environment.GetFolderPath(Environment.SpecialFolder.System),
                ["SystemRoot"] = Environment.GetEnvironmentVariable("SystemRoot")
            });
            Require(withoutDotnet.ExitCode == 1 && withoutDotnet.StdOut.Contains("needs the .NET SDK", StringComparison.Ordinal),
                "the menu must explain a missing dotnet: " + withoutDotnet.StdOut + withoutDotnet.StdErr);
            File.Delete(Path.Combine(high, "Build", "GenerateProjectFiles.ps1"));
            var removed = await Menu(tricky);
            Require(removed.ExitCode == 1 && removed.StdOut.Contains("shell-register again", StringComparison.Ordinal),
                "the menu must explain a removed SDK: " + removed.StdOut + removed.StdErr);

            // 같은 엔진 버전이면 등록 ID ordinal 첫째다.
            string twin = FakeSdk("Twin", current, "0.2.0", true);
            registry.Register(twin);
            string expected = registry.List().Where(entry => Same(entry.Path, high) || Same(entry.Path, twin)).OrderBy(entry => entry.Id, StringComparer.Ordinal).First().Path;
            Require(Same(ShellRegistration.Write(registry, locations, pwsh).Sdk, expected), "equal engine versions pick the first ID");

            // 해제는 우리 값만 지운다: 처음부터 우리 연결이면 키까지 사라진다.
            ShellRegistration.Remove(locations);
            Require(Microsoft.Win32.Registry.CurrentUser.OpenSubKey(locations.Classes + @"\.rocksproject") is null &&
                Microsoft.Win32.Registry.CurrentUser.OpenSubKey(locations.Classes + @"\SystemFileAssociations") is null &&
                Microsoft.Win32.Registry.CurrentUser.OpenSubKey(locations.Classes + @"\" + ShellRegistration.ProgId) is null &&
                Microsoft.Win32.Registry.CurrentUser.OpenSubKey(locations.Selector) is null && !File.Exists(locations.Shim), "shell-unregister removes what it wrote");

            // 다른 프로그램의 연결을 미리 심어 두면: 등록은 기본값을 바꾸지 않고 OpenWithProgids에 더하며, 해제는 그 연결을 그대로 남긴다.
            using (var key = Microsoft.Win32.Registry.CurrentUser.CreateSubKey(locations.Classes + @"\.rocksproject"))
            {
                key.SetValue("", "Other.Application");
            }

            using (var key = Microsoft.Win32.Registry.CurrentUser.CreateSubKey(locations.Classes + @"\.rocksproject\OpenWithProgids"))
            {
                key.SetValue("Other.Application", Array.Empty<byte>(), Microsoft.Win32.RegistryValueKind.None);
            }

            using (var key = Microsoft.Win32.Registry.CurrentUser.CreateSubKey(locations.Classes + @"\SystemFileAssociations\.rocksproject\shell\othertool"))
            {
                key.SetValue("", "Other tool");
            }

            Write(high, "Build/GenerateProjectFiles.ps1", "exit 0\n");
            ShellRegistration.Write(registry, locations, pwsh);
            Require(Value(locations.Classes + @"\.rocksproject") == "Other.Application" &&
                HasValue(locations.Classes + @"\.rocksproject\OpenWithProgids", ShellRegistration.ProgId) &&
                HasValue(locations.Classes + @"\.rocksproject\OpenWithProgids", "Other.Application") && Value(verb) is not null,
                "shell-register keeps another program's association and adds itself to OpenWithProgids");
            ShellRegistration.Remove(locations);
            Require(Value(locations.Classes + @"\.rocksproject") == "Other.Application" &&
                HasValue(locations.Classes + @"\.rocksproject\OpenWithProgids", "Other.Application") &&
                !HasValue(locations.Classes + @"\.rocksproject\OpenWithProgids", ShellRegistration.ProgId) &&
                Value(locations.Classes + @"\SystemFileAssociations\.rocksproject\shell\othertool") == "Other tool" && Value(verb) is null,
                "shell-unregister keeps another program's association, its OpenWithProgids entry and its verbs");

            // 유효한 SDK가 없으면 이유를 적은 오류다(손상된 manifest 포함).
            var invalid = new MemoryRegistry();
            invalid.Register(oldManifest);
            invalid.Register(noCli);
            invalid.Register(broken);
            string error = Error(() => ShellRegistration.Write(invalid, locations, pwsh));
            Require(error.Contains("manifest version", StringComparison.Ordinal) && error.Contains("no build CLI", StringComparison.Ordinal) &&
                error.Contains("unreadable SDK manifest", StringComparison.Ordinal), "no valid selector SDK: " + error);
        }
        finally
        {
            Microsoft.Win32.Registry.CurrentUser.DeleteSubKeyTree(scope, throwOnMissingSubKey: false);
            bool empty;
            using (var tests = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(testsKey))
            {
                empty = tests is not null && tests.SubKeyCount == 0 && tests.ValueCount == 0;
            }

            if (empty)
            {
                Microsoft.Win32.Registry.CurrentUser.DeleteSubKey(testsKey, throwOnMissingSubKey: false);
            }
        }
    }

    private sealed class MemoryRegistry : ISdkRegistry
    {
        private readonly List<SdkRegistration> entries = [];

        public IReadOnlyList<SdkRegistration> List(ICollection<string>? problems = null) => [.. entries.OrderBy(entry => entry.Id, StringComparer.Ordinal)];

        // 경로 중복 검사 없이 넣는다(다른 도구가 같은 경로를 두 ID로 등록한 등록부).
        public void Add(string id, string path) => entries.Add(new(id, Path.GetFullPath(path)));

        public string Register(string path)
        {
            string full = Path.GetFullPath(path);
            SdkRegistration? existing = entries.FirstOrDefault(entry => Same(entry.Path, full));
            if (existing is not null)
            {
                return existing.Id;
            }

            string id = Guid.NewGuid().ToString("B").ToUpperInvariant();
            entries.Add(new(id, full));
            return id;
        }

        public bool Unregister(string idOrPath) =>
            entries.RemoveAll(entry => string.Equals(entry.Id, idOrPath, StringComparison.OrdinalIgnoreCase) || Same(entry.Path, idOrPath)) != 0;
    }

    // SDK 해석이 보는 manifest 칸(EngineVersion)만 가진 가짜 SDK다.
    private static string Sdk(string parent, string name, int major, int minor, int patch)
    {
        string path = Path.Combine(parent, name);
        Write(path, SdkAssociation.ManifestName, $"{{ \"EngineVersion\": {{ \"Major\": {major}, \"Minor\": {minor}, \"Patch\": {patch} }} }}");
        return path;
    }

    private static void Write(string directory, string relative, string text)
    {
        string path = Path.Combine(directory, relative);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, text);
    }

    private static bool Same(string left, string right) =>
        string.Equals(Path.TrimEndingDirectorySeparator(Path.GetFullPath(left)), Path.TrimEndingDirectorySeparator(Path.GetFullPath(right)),
            OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal);

    private static string Error(Action action)
    {
        try
        {
            action();
        }
        catch (ArgumentException error)
        {
            return error.Message;
        }

        throw new InvalidOperationException("Expected an ArgumentException");
    }

    // 파일을 쓰고 그 경로를 돌려준다.
    private static string Put(string directory, string relative, string text)
    {
        Write(directory, relative, text);
        return Path.Combine(directory, relative);
    }

    // action이 InvalidOperationException으로 끝나야 하고 그 문장을 돌려준다.
    private static string Failure(Action action) => Failure<InvalidOperationException>(action);

    // action이 TException으로 끝나야 하고 그 문장을 돌려준다.
    private static string Failure<TException>(Action action) where TException : Exception
    {
        try
        {
            action();
        }
        catch (TException error)
        {
            return error.Message;
        }

        throw new InvalidOperationException($"Expected {typeof(TException).Name} from the operation");
    }

    private static async Task Expect(Func<Task> action, string fragment)
    {
        try
        {
            await action();
        }
        catch (ArgumentException error) when (error.Message.Contains(fragment, StringComparison.Ordinal))
        {
            return;
        }

        throw new InvalidOperationException("Expected an error containing: " + fragment);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
