using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;

/// <summary>
/// 켠 엔진 플러그인 모듈의 링크와 모듈 표 행(<see cref="NativeModuleInput.PluginModules"/> — Docs/Design/BuildTargets 3.9절 BD36)을
/// 실제 기술자 해석·컴파일·링크로 검사한다. 픽스처: 가짜 Core(모듈 표 제공)·Engine, 플러그인 Importer(켬, Developer, PostDefault)와
/// Viewer(끔), 주 실행 파일 Tool과 부 실행 파일 Probe(둘 다 플러그인에 의존하지 않는다). 확인하는 것:
/// <list type="bullet">
/// <item>Tool이 Importer를 링크하고 모듈 표에 기술자 단계의 보통 행(요청 시 적재 아님)으로 싣는다. 행은 링크 폐포 뒤, 실행 파일 앞이다.</item>
/// <item>Probe에는 Importer가 없고, 끈 Viewer 모듈은 빌드되지 않는다.</item>
/// <item>주 모듈이 라이브러리인 타깃은 플러그인 모듈을 빌드만 한다.</item>
/// <item>거부: 라이브러리의 PluginModules, 모르는 이름, 중복. Modular 타깃의 플러그인은 ModularManifestTests가 본다(ML5a).</item>
/// </list>
/// </summary>
internal static class PluginModuleLinkTests
{
    // 표 행을 "이름|의존,의존|단계"(요청 시 적재 행이면 "|request"를 덧붙임)로 출력한다.
    private const string MainSource = """
        #include <Core/Module/ModuleEntry.h>
        #include <stdio.h>
        #if __has_include(<Importer/Importer.h>)
        #error "an executable received the include path of a plugin module it does not depend on"
        #endif

        ROCKS_IMPLEMENT_MODULE(Unused, MODULE_NAME)

        int main() {
            const rocks::ModuleTable table = rocks::GeneratedModuleTable();
            for (unsigned long long index = 0; index < table.count; ++index) {
                const rocks::ModuleTableRow& row = table.rows[index];
                printf("%s|", row.name);
                for (unsigned long long dependency = 0; dependency < row.dependencyCount; ++dependency) {
                    printf("%s%s", dependency == 0 ? "" : ",", row.dependencies[dependency]);
                }

                printf("|%d%s\n", static_cast<int>(row.phase), row.onRequest ? "|request" : "");
            }

            return 0;
        }

        """;

    private const string ImporterHeader = """
        #pragma once
        int ImporterValue() noexcept;

        """;

    public static async Task RunAsync(NativeBuildRequest request, string root, Action<string> pass)
    {
        string fixture = Directory.CreateDirectory(Path.Combine(root, "plugin-modules")).FullName;
        string Write(string relative, string content)
        {
            string path = Path.GetFullPath(Path.Combine(fixture, relative));
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, content.Replace("\r\n", "\n", StringComparison.Ordinal));
            return path;
        }

        string coreInclude = Path.GetDirectoryName(Path.GetDirectoryName(Path.GetDirectoryName(
            Write("Core/include/Core/Module/ModuleEntry.h", ModuleTableTests.EntryHeader)))!)!;
        string Simple(string directory, string name) => Write($"{directory}/{name}.cpp",
            $"#include <Core/Module/ModuleEntry.h>\nROCKS_IMPLEMENT_MODULE(Unused, {name})\n");
        const string importerDirectory = "Engine/Plugins/Tools/Importer/Source/Importer";
        const string viewerDirectory = "Engine/Plugins/Tools/Viewer/Source/Viewer";
        Write(importerDirectory + "/Public/Importer/Importer.h", ImporterHeader);
        string importerSource = Write(importerDirectory + "/Private/Importer.cpp",
            "#include <Core/Module/ModuleEntry.h>\n#include <Importer/Importer.h>\nROCKS_IMPLEMENT_MODULE(Unused, Importer)\n" +
            "int ImporterValue() noexcept {\n    return 1;\n}\n");
        Write("Engine/Plugins/Tools/Importer/Importer.rocksplugin", """
            { "fileVersion": 1, "version": 1, "versionName": "1", "friendlyName": "Importer",
              "modules": [ { "name": "Importer", "type": "Developer", "loadingPhase": "PostDefault" } ] }
            """);
        Write("Engine/Plugins/Tools/Viewer/Viewer.rocksplugin", """
            { "fileVersion": 1, "version": 1, "versionName": "1", "friendlyName": "Viewer",
              "modules": [ { "name": "Viewer", "type": "Runtime" } ] }
            """);
        string MainFor(string name) => Write($"Programs/{name}/main.cpp", MainSource.Replace("MODULE_NAME", name, StringComparison.Ordinal));

        NativeModuleInput[] rules =
        [
            new() { Name = "Core", Sources = [Simple("Core/src", "Core")], PublicIncludeDirectories = [coreInclude], ProvidesModuleTable = true,
                ModuleDirectory = "Core/Source/Runtime/Core" },
            new() { Name = "Engine", Sources = [Simple("Engine/src", "Engine")], PublicDependencies = ["Core"],
                ModuleDirectory = "Engine/Source/Runtime/Engine" },
            new()
            {
                Name = "Importer", Sources = [importerSource], PublicIncludeDirectories = [Path.Combine(fixture, importerDirectory, "Public")],
                PublicDependencies = ["Engine"], ModuleDirectory = importerDirectory
            },
            new() { Name = "Viewer", Sources = [Simple(viewerDirectory + "/Private", "Viewer")], PublicDependencies = ["Core"], ModuleDirectory = viewerDirectory },
            new() { Name = "Tool", Kind = NativeModuleKind.Executable, Sources = [MainFor("Tool")], PublicDependencies = ["Core"] },
            new() { Name = "Probe", Kind = NativeModuleKind.Executable, Sources = [MainFor("Probe")], PublicDependencies = ["Core"] }
        ];

        // 기술자 해석(엔진 저장소 타깃, Program Release — Developer 플러그인 모듈이 들어간다)과 주 실행 파일 표시.
        IReadOnlyList<PluginDescriptor> available = PluginCatalog.Discover([Path.Combine(fixture, "Engine", "Plugins")]);
        string[] targetModules = ["Tool", "Probe"];
        var set = DescriptorModuleSet.Resolve(DescriptorOwner.ForEngine("Tool", [new("Importer", true)], fixture), available,
            request.Toolchain.Platform, NativeConfiguration.Release, new TargetKind(TargetType.Program));
        IReadOnlyList<NativeModuleInput> modules = set.LinkIntoPrimary(set.Apply(rules, targetModules), targetModules);
        Check(modules.Single(module => module.Name == "Tool").PluginModules.SequenceEqual(["Importer"]) &&
            modules.Single(module => module.Name == "Probe").PluginModules.Count == 0, "only the primary executable links plugin modules");
        Check(modules.All(module => module.Name != "Viewer"), "a disabled plugin module must not be built");
        Check(modules.Single(module => module.Name == "Importer").LoadingPhase == LoadingPhase.PostDefault, "descriptor loading phase");
        // 플러그인 모듈은 선언한 플러그인과 플러그인 루트 기준 폴더를 받는다(Modular 공유 라이브러리 폴더 — ModuleLoader 3.15절). 엔진 모듈은 없다.
        Check(modules.Single(module => module.Name == "Importer").Plugin == new ModulePlugin("Importer", "Tools/Importer") &&
            modules.Single(module => module.Name == "Engine").Plugin is null, "plugin modules carry their plugin name and folder");

        var byName = modules.ToDictionary(module => module.Name, StringComparer.OrdinalIgnoreCase);
        List<string> linkOrder = LinkClosure.Of("Tool", byName, out HashSet<string> onRequest);
        Check(linkOrder.SequenceEqual(["Core", "Engine", "Importer"]) && onRequest.Count == 0,
            "plugin modules follow the link closure and are linked, not loaded on request: " + string.Join(", ", linkOrder));
        Check(LinkClosure.Reachable(["Tool"], byName).SetEquals(["Tool", "Core", "Engine", "Importer"]), "reachable modules follow PluginModules");

        string[] roots = [.. targetModules, .. set.IncludedPluginModules];
        NativeBuildRequest build = request with { OutputDirectory = Path.Combine(fixture, "out"), Modules = [.. modules], Targets = roots };
        var builder = new NativeBuildEngine();
        NativeBuildResult cold = await builder.BuildAsync(build);
        Check(cold.Succeeded, "plugin module fixture build failed: " + Failure(cold));
        Check(cold.Actions.Any(action => action.Module == "Importer" && action.Kind == "Archive") &&
            !cold.Actions.Any(action => action.Module == "Viewer"), "the enabled plugin module is built and the disabled one is not");
        using (var database = System.Text.Json.JsonDocument.Parse(File.ReadAllText(cold.CompilationDatabasePath)))
        {
            Check(!database.RootElement.EnumerateArray().Any(item =>
                    item.GetProperty("file").GetString()!.EndsWith("main.cpp", StringComparison.Ordinal) &&
                    item.GetProperty("arguments").EnumerateArray().Any(argument => argument.GetString()!.Contains("Importer", StringComparison.Ordinal))),
                "an executable must not receive the include path of a plugin module it only links");
        }

        if (request.Toolchain.Platform != NativePlatform.Android)
        {
            int postDefault = (int)LoadingPhase.PostDefault;
            int none = (int)LoadingPhase.None;
            int core = (int)LoadingPhase.Default;
            ProcessResult tool = await ProcessRunner.RunAsync(new(cold.ModuleOutputs["Tool"], [], fixture, request.Toolchain.Environment));
            Check(tool.ExitCode == 0 && tool.StdOut.Replace("\r", "", StringComparison.Ordinal) ==
                $"Core||{core}\nEngine|Core|{core}\nImporter|Engine|{postDefault}\nTool|Core|{none}\n",
                "module table rows of the primary executable:\n" + tool.StdOut + tool.StdErr);
            ProcessResult probe = await ProcessRunner.RunAsync(new(cold.ModuleOutputs["Probe"], [], fixture, request.Toolchain.Environment));
            Check(probe.ExitCode == 0 && probe.StdOut.Replace("\r", "", StringComparison.Ordinal) == $"Core||{core}\nProbe|Core|{none}\n",
                "a secondary executable must not link plugin modules:\n" + probe.StdOut + probe.StdErr);
        }

        pass("enabled plugin modules link into the primary executable with descriptor phase rows; disabled plugin modules are not built");

        // 주 모듈이 라이브러리인 타깃(엔진 라이브러리 묶음)은 플러그인 모듈을 빌드 대상에만 더한다.
        string[] libraryTarget = ["Engine"];
        IReadOnlyList<NativeModuleInput> library = set.LinkIntoPrimary(set.Apply(rules, libraryTarget), libraryTarget);
        Check(library.All(module => module.PluginModules.Count == 0), "a library target links no plugin module");
        NativeBuildResult libraryBuild = await builder.BuildAsync(request with
        {
            OutputDirectory = Path.Combine(fixture, "out-library"),
            Modules = [.. library],
            Targets = [.. libraryTarget, .. set.IncludedPluginModules]
        });
        Check(libraryBuild.Succeeded && libraryBuild.ModuleOutputs.ContainsKey("Importer") && !libraryBuild.ModuleOutputs.ContainsKey("Tool"),
            "a library target builds the enabled plugin modules only: " + Failure(libraryBuild));
        pass("a target without a primary executable builds enabled plugin modules without linking them");
        await LinksPrebuilt(request, builder, fixture, available, rules, targetModules, cold, pass);

        // 거부.
        NativeModuleInput[] Replace(NativeModuleInput replacement) =>
            [.. modules.Where(module => module.Name != replacement.Name), replacement];
        await Rejects(builder, build with { Modules = Replace(byName["Engine"] with { PluginModules = ["Importer"] }) },
            "only an executable links plugin modules", "plugin modules on a library");
        await Rejects(builder, build with { Modules = Replace(byName["Tool"] with { PluginModules = ["Missing"] }) },
            "unknown module Missing", "an unknown plugin module");
        await Rejects(builder, build with { Modules = Replace(byName["Tool"] with { PluginModules = ["Importer", "Importer"] }) },
            "listed twice", "a plugin module listed twice");
        pass("plugin module links are validated (executables only, known names, once)");
    }

    // 설치 SDK로 짓는 게임이다(Docs/Design/BuildTargets 3.14절 BD58): 엔진과 플러그인 모듈이 미리 빌드한 정적 라이브러리이고, 켠 플러그인의 모듈은 게임이 참조하지
    // 않아도 링크되어 모듈 표에 자기 단계로 들어간다. 끄면 표에도 링크에도 없다.
    private static async Task LinksPrebuilt(NativeBuildRequest request, NativeBuildEngine builder, string fixture, IReadOnlyList<PluginDescriptor> available,
        NativeModuleInput[] rules, string[] targetModules, NativeBuildResult engine, Action<string> pass)
    {
        // Developer 모듈은 SDK 게임에 들어가지 않으므로 같은 모듈을 Runtime으로 선언한 기술자를 쓴다.
        PluginDescriptor importer = available.Single(plugin => plugin.Name == "Importer");
        IReadOnlyList<PluginDescriptor> carried = [importer with { Modules = [.. importer.Modules.Select(module => module with { Type = ModuleType.Runtime })] }];
        string projectFile = Path.Combine(fixture, "SdkGame", "SdkGame.rocksproject");
        Directory.CreateDirectory(Path.GetDirectoryName(projectFile)!);
        File.WriteAllText(projectFile, """
            { "fileVersion": 1, "engineVersion": "0.1", "modules": [ { "name": "Tool", "type": "Runtime" }, { "name": "Probe", "type": "Runtime" } ],
              "targetPlatforms": ["Windows", "MacOS", "Android", "IOS"] }
            """);
        ProjectDescriptor project = DescriptorReader.ReadProject(projectFile);
        NativeModuleInput[] own = [.. rules.Where(module => module.Kind == NativeModuleKind.Executable)];
        // 게임이 SDK 모듈의 선언에서 만드는 입력과 같은 모양이다. 소스가 없고 라이브러리만 있다.
        NativeModuleInput[] installed =
        [
            .. rules.Where(module => module.Name is "Core" or "Engine" or "Importer").Select(module => module with
            {
                Sources = [], ModuleDirectory = null, PrebuiltLibraries = [engine.ModuleOutputs[module.Name]],
                LoadingPhase = module.Name == "Importer" ? LoadingPhase.PostDefault : LoadingPhase.Default
            })
        ];
        // 같은 출력에서 켜고 끄고 다시 켠다. 증분 빌드가 모듈 표와 링크를 다시 한다.
        foreach (bool enabled in new[] { true, false, true })
        {
            DescriptorModuleSet set = DescriptorModuleSet.Resolve(DescriptorOwner.ForProject(project, "Tool", [new("Importer", enabled)]) with
            {
                PrebuiltPlugins = new HashSet<string>(StringComparer.Ordinal) { "Importer" }
            }, carried, request.Toolchain.Platform, NativeConfiguration.Debug, new TargetKind(TargetType.Program));
            NativeModuleInput[] modules = [.. installed.Where(module => enabled || module.Name != "Importer"), .. set.Apply(own, targetModules)];
            Check(set.LinkIntoPrimary(modules, targetModules).All(module => module.PluginModules.Count == 0), "a Modular editor does not link prebuilt plugin modules");
            IReadOnlyList<NativeModuleInput> linked = set.LinkIntoPrimary(modules, targetModules, linkPrebuilt: true);
            Check(linked.Single(module => module.Name == "Tool").PluginModules.SequenceEqual(enabled ? ["Importer"] : []) &&
                linked.Single(module => module.Name == "Probe").PluginModules.Count == 0, "the primary executable links the enabled prebuilt plugin modules");
            NativeBuildResult game = await builder.BuildAsync(request with
            {
                OutputDirectory = Path.Combine(fixture, "out-game"),
                Modules = [.. linked],
                Targets = targetModules
            });
            Check(game.Succeeded, "game with prebuilt plugin modules: " + Failure(game));
            if (request.Toolchain.Platform == NativePlatform.Android)
            {
                continue;
            }

            string importerRow = enabled ? $"Engine|Core|{(int)LoadingPhase.Default}\nImporter|Engine|{(int)LoadingPhase.PostDefault}\n" : "";
            ProcessResult tool = await ProcessRunner.RunAsync(new(game.ModuleOutputs["Tool"], [], fixture, request.Toolchain.Environment));
            Check(tool.ExitCode == 0 && tool.StdOut.Replace("\r", "", StringComparison.Ordinal) ==
                $"Core||{(int)LoadingPhase.Default}\n{importerRow}Tool|Core|{(int)LoadingPhase.None}\n", $"module table with the plugin {(enabled ? "on" : "off")}:\n" + tool.StdOut + tool.StdErr);
        }

        pass("a game links the prebuilt modules of the engine plugins it enables, and nothing of the others");
    }

    private static async Task Rejects(NativeBuildEngine builder, NativeBuildRequest request, string expected, string name)
    {
        try
        {
            await builder.BuildAsync(request with { OutputDirectory = request.OutputDirectory + "-rejected" });
        }
        catch (ArgumentException error)
        {
            Check(error.Message.Contains(expected, StringComparison.Ordinal), $"{name}: unexpected message: {error.Message}");
            return;
        }

        throw new InvalidOperationException($"{name} was accepted");
    }

    private static string Failure(NativeBuildResult result) =>
        result.Failure + "\n" + string.Join("\n", result.Actions.Where(action => !action.Succeeded).Select(action => action.StdOut + action.StdErr));

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
