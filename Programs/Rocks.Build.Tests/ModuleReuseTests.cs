using System.Text.Json.Nodes;
using Rocks.Build;
using Rocks.Tooling.Common;

/// <summary>
/// 모듈이 늘거나 줄어도 상관없는 컴파일을 다시 쓰는 판정(Docs/Design/BuildReuse 11장)을 검사한다. 번역 단위마다 규칙 하나를 쓰는 모듈을 짓고, 모듈을 더하거나
/// include 디렉터리를 바꾼 뒤 어느 것이 다시 도는지 본다.
/// <list type="bullet">
/// <item>매크로: 글자 그대로의 이름, <c>#ifdef</c>, 주석, 줄 이음, 이어 붙인 이름과 그 다른 철자, 서드파티의 비슷한 이름, 값의 변화.</item>
/// <item>디렉터리: 새 경쟁 파일, <c>__has_include</c>, 매크로 include, 순서, 상위 폴더로 연 헤더.</item>
/// <item>다시 쓴 object가 새로 컴파일한 것과 byte까지 같다.</item>
/// <item>견주기(맞은 판정, 다른 object, 실패한 컴파일), 옛 기록의 이전, PCH를 쓰는 모듈의 C 소스, 공유 PCH의 추가 정의 헤더.</item>
/// </list>
/// </summary>
internal static class ModuleReuseTests
{
    // 새 모듈 Other를 의존에 더하면 다시 돌아야 하는 것과 그렇지 않은 것이다.
    private static readonly (string Name, bool Stale, string Text)[] Sources =
    [
        ("plain", false, "int Read_plain() { return 1; }\n"),
        ("literal", false, "#include <dep.h>\nint Read_literal() { return Dep(); }\n"),
        ("words", false, "// The API of this file. ORE_API, ROCKS_.\nint Read_words() { return sizeof(\"THER_API\") != 0; }\n"),
        ("foreign", false, "#define ZZ_COMMON_API\n#define ROCKS_LOCAL_(a) a\nZZ_COMMON_API int Read_foreign() { return ROCKS_LOCAL_(1); }\n"),
        ("value", false, "#include <value.h>\nint Read_value() { return VALUE; }\n"),
        ("parent", false, "#include <../shared/up.h>\nint Read_parent() { return UP; }\n"),
        ("asked", true, "#if defined(ROCKS_OTHER_API)\nint Read_asked() { return 1; }\n#else\nint Read_asked() { return 2; }\n#endif\n"),
        ("hidden", true, "#if 0\n#ifdef ROCKS_OTHER_API\n#endif\n#endif\nint Read_hidden() { return 1; }\n"),
        ("splice", true, "#ifdef ROCKS_OT\\\nHER_API\nint Read_splice() { return 1; }\n#else\nint Read_splice() { return 2; }\n#endif\n"),
        ("joined", true, "#define NAME(m) ROCKS_##m##_API\n#define TEXT(a) TEXT2(a)\n#define TEXT2(a) sizeof(#a)\nint Read_joined() { return (int)TEXT(NAME(OTHER)); }\n"),
        ("passed", true, "#define C(a, b) C2(a, b)\n#define C2(a, b) a##b\n#define TAIL THER_API\n#define TEXT(a) TEXT2(a)\n#define TEXT2(a) sizeof(#a)\n" +
            "int Read_passed() { return (int)TEXT(C(ROCKS_O, TAIL)); }\n"),
        ("digraph", true, "#define C(a) ROCKS_OTHER_A%:%:a\n#define TEXT(a) TEXT2(a)\n#define TEXT2(a) sizeof(#a)\nint Read_digraph() { return (int)TEXT(C(PI)); }\n"),
        ("present", true, "#if __has_include(<other.h>)\nint Read_present() { return 1; }\n#else\nint Read_present() { return 2; }\n#endif\n"),
        ("macro", true, "#define NAME <value.h>\n#include NAME\nint Read_macro() { return VALUE; }\n")
    ];

    private static readonly string[] Changed = [.. Sources.Where(source => source.Stale).Select(source => source.Name).Order(StringComparer.Ordinal)];

    public static async Task RunAsync(NativeBuildRequest request, string root, Action<string> pass)
    {
        ReadsNames();
        pass("module reuse: names and pieces of API macros in text, comments, joined lines and joined names");
        ReadsOptions();
        string fixture = Directory.CreateDirectory(Path.Combine(root, "module reuse 모듈")).FullName;
        var project = new Project(request, Path.Combine(fixture, "plain"));
        await project.BuildAsync(project.Request, NativeModuleReuse.On);
        Judges(project);
        pass("module reuse: a new module makes only the translation units stale that can see it");
        await MatchesCompilingAsync(project);
        pass("module reuse: reused objects are the ones that compiling gives");
        await ComparesAsync(new(request, Path.Combine(fixture, "shadow")));
        pass("module reuse: shadow compiles and reports equal objects, different objects and failures; old records are completed");
        await UsesPchAsync(new(request, Path.Combine(fixture, "private pch"), true));
        pass("module reuse: units of a private PCH are compiled again, C sources of the same module are not");
        await UsesSharedPchAsync(new(request, Path.Combine(fixture, "shared pch")));
        pass("module reuse: units of a shared PCH ignore new lines in their extra definitions header");
    }

    private static void ReadsNames()
    {
        static void Expect(string text, string names, string pieces)
        {
            ApiMacroUse use = ApiMacroUse.Read(text);
            string actual = string.Join(' ', use.Names) + "|" + string.Join(' ', use.Pieces);
            Check(actual == names + "|" + pieces, $"{text}: {actual}");
        }

        Expect("int a; // API", "", "");
        Expect("void ROCKS_CORE_API F();", "ROCKS_CORE_API", "");
        Expect("// ROCKS_CORE_API\n/* ROCKS_UI_API */ \"ROCKS_A_API\"", "ROCKS_A_API ROCKS_CORE_API ROCKS_UI_API", "");
        Expect("XROCKS_CORE_API ROCKS_CORE_APIX", "", "*XROCKS_CORE_API");
        Expect("ROCKS_CO\\\nRE_API ROCKS_U\\ \t\r\nI_API", "ROCKS_CORE_API ROCKS_UI_API", "");
        Expect("#define A(m) ROCKS_##m##_API", "", "*_API ROCKS_*");
        Expect("#define A(m) ROCKS_C /* x */ ## m", "", "ROCKS_C*");
        Expect("#define A(m) ROCKS_C%:%:m", "", "ROCKS_C*");
        Expect("C(ROCKS_, 3D, _API) C(ROCKS_CORE_, API)", "", "*API *_API ROCKS_* ROCKS_CORE_*");
        Expect("C(ROCKS_3, D_API) 3D_API", "", "*3D_API *D_API");
        Expect("C(ROCKS_CORE_AP, I) C(ROCKS_UI_A, PI)", "", "ROCKS_CORE_AP* ROCKS_UI_A*");
        Expect("ROCKS_API ROCKS__API", "", "*ROCKS_API *ROCKS__API");
        Check(ApiMacroUse.CanMake("*ORE_API", "ROCKS_CORE_API") && !ApiMacroUse.CanMake("*ORE_API", "ROCKS_UI_API") && ApiMacroUse.CanMake("ROCKS_C*", "ROCKS_CORE_API") &&
            !ApiMacroUse.CanMake("ROCKS_C*", "ROCKS_UI_API"), "pieces match by their end or start");
    }

    private static void ReadsOptions()
    {
        string? previous = Environment.GetEnvironmentVariable(NativeModuleReuses.Variable);
        try
        {
            foreach ((string? value, NativeModuleReuse? expected) in new (string?, NativeModuleReuse?)[]
                     { (null, NativeModuleReuse.Shadow), ("on", NativeModuleReuse.On), ("shadow", NativeModuleReuse.Shadow), ("off", NativeModuleReuse.Off), ("yes", null) })
            {
                Environment.SetEnvironmentVariable(NativeModuleReuses.Variable, value);
                NativeModuleReuse? read;
                try
                {
                    read = NativeModuleReuses.FromEnvironment();
                }
                catch (ArgumentException error) when (error.Message.Contains("must be on, shadow or off (got 'yes')", StringComparison.Ordinal))
                {
                    read = null;
                }

                Check(read == expected, $"{NativeModuleReuses.Variable}={value}: {read}");
            }
        }
        finally
        {
            Environment.SetEnvironmentVariable(NativeModuleReuses.Variable, previous);
        }
    }

    private static void Judges(Project project)
    {
        project.Expect("nothing changed", project.Request, []);
        project.Expect("a new module", project.WithOther(), Changed);
        project.Expect("a module that is removed", project.Change(module => module with { PrivateDependencies = [] }), ["joined", "literal", "macro"]);

        // 지금 형식의 key에도 드는 것은 그대로 다시 돈다.
        string[] all = [.. Sources.Select(source => source.Name).Order(StringComparer.Ordinal)];
        project.Expect("another define", project.Change(module => module with { PrivateDefines = ["EXTRA=1"] }), all);

        string first = project.At("p/pub");
        string second = project.At("q/pub");
        string empty = Directory.CreateDirectory(project.At("empty/pub")).FullName;
        NativeBuildRequest Folders(params string[] folders) => project.Change(module => module with { PrivateIncludeDirectories = folders });
        string[] searched = ["macro", "parent", "value"];
        project.Expect("the order of two directories with the same names", Folders(second, first), searched);
        project.Expect("the directory of the opened headers is gone", Folders(second), searched);
        // 뒤의 value.h는 결과를 바꾸지 못했다. 상위 폴더로 찾는 up.h는 순서를 좁힐 수 없어 다시 돈다.
        project.Expect("a later directory is gone", Folders(first), ["macro", "parent"]);
        project.Expect("a new first directory with a header of the same name", Folders(project.At("o/pub"), first, second), ["macro", "present", "value"]);
        project.Expect("a new last directory with a header of the same name", Folders(first, second, project.At("o/pub")), ["macro", "present"]);
        project.Expect("an empty directory", Folders(empty, first, second), ["macro"]);

        // 디렉터리의 상위 폴더에서 열리는 헤더다.
        project.Write("r/shared/up.h", "#pragma once\n#define UP 9\n");
        project.Write("r/pub/readme.h", "#pragma once\n");
        project.Expect("a header beside a new first directory", Folders(project.At("r/pub"), first, second), ["macro", "parent"]);

        // 매크로의 값이 바뀐다.
        NativeBuildRequest valued = project.Request;
        (ModuleCheck check, NativeAction action) = project.Check(valued, "literal");
        string definitions = action.Definitions!;
        string original = File.ReadAllText(definitions);
        var includes = new IncludeState(0, [], new Dictionary<string, IReadOnlyList<string>>());
        string[] opened = [project.At("d/pub/dep.h"), action.Source!, definitions];
        ModuleState state = check.Capture(action, opened, includes);
        // 자기 매크로의 줄은 key에 남는다. 이름은 적히지만 다른 모듈의 것이 아니라 값이 없다.
        Check(state.Macros.Count == 2 && state.Macros["ROCKS_DEP_API"] == "" && state.Macros["ROCKS_REUSELIB_API"] is null, "the values of the macros: " + string.Join(' ', state.Macros));
        foreach ((string text, string? expected) in new[]
                 {
                     (original, null),
                     (original.Replace("#define ROCKS_DEP_API ", "#define ROCKS_DEP_API __declspec(dllimport)", StringComparison.Ordinal), "ROCKS_DEP_API changed"),
                     (original.Replace("#define ROCKS_DEP_API \n", "", StringComparison.Ordinal), "ROCKS_DEP_API changed"),
                     (original + "#define ROCKS_NEW_API \n", null)
                 })
        {
            File.WriteAllText(definitions, text);
            string? difference = project.Check(valued, "literal", false).Check.Difference(action, opened, includes, state);
            Check(difference == expected, $"{text}: {difference}");
        }

        // 한 줄이 다음 줄의 뜻을 바꾸는 헤더는 가르지 않는다.
        foreach (string odd in new[] { "#define TEXT a \\\n", "#define TEXT /* \n" })
        {
            File.WriteAllText(definitions, original + odd);
            Check(!project.Check(valued, "literal", false).Check.Covers(action), "a definitions header that cannot be split by lines: " + odd);
        }

        File.WriteAllText(definitions, original);
    }

    private static async Task MatchesCompilingAsync(Project project)
    {
        NativeBuildRequest grown = project.WithOther();
        NativeBuildResult reused = await project.BuildAsync(grown, NativeModuleReuse.On);
        Check(project.Compiled(reused, grown).SequenceEqual(Changed), "only these are compiled: " + string.Join(", ", project.Compiled(reused, grown)));
        Check(reused.ModuleReuse!.Reused == Sources.Length - Changed.Length, "the report counts the others: " + reused.ModuleReuse.Reused);
        Dictionary<string, string> before = project.Objects(grown);
        // 다시 쓴 것은 기록의 key가 옛것이라, 판정을 끄면 모두 다시 컴파일한다.
        NativeBuildResult compiled = await project.BuildAsync(grown, NativeModuleReuse.Off);
        Check(project.Compiled(compiled, grown).Length == Sources.Length - Changed.Length, "turning the check off compiles the reused ones: " + string.Join(", ", project.Compiled(compiled, grown)));
        foreach ((string name, string hash) in project.Objects(grown))
        {
            Check(before[name] == hash, name + " must be the object that compiling gives");
        }

        NativeBuildResult settled = await project.BuildAsync(grown, NativeModuleReuse.On);
        Check(project.Compiled(settled, grown).Length == 0, "the fixture settles");
    }

    private static async Task ComparesAsync(Project project)
    {
        await project.BuildAsync(project.Request, NativeModuleReuse.Shadow);
        NativeBuildRequest grown = project.WithOther();
        int reusable = Sources.Length - Changed.Length;
        NativeBuildResult result = await project.BuildAsync(grown, NativeModuleReuse.Shadow);
        Check(project.Compiled(result, grown).Length == Sources.Length && result.ModuleReuse!.Avoidable == reusable && result.ModuleReuse.Differences.Count == 0,
            $"shadow compiles everything and compares: {project.Compiled(result, grown).Length}, {result.ModuleReuse!.Avoidable}, {string.Join("; ", result.ModuleReuse.Differences)}");

        // 컴파일러가 다른 object를 내면 다르다고 센다.
        result = await project.BuildAsync(project.Request with
        {
            RunProcess = (spec, stop) => ProcessRunner.RunAsync(OperatingSystem.IsWindows() && spec.Arguments.Any(argument => argument.EndsWith("plain.cpp", StringComparison.Ordinal))
                ? spec with { Arguments = [.. spec.Arguments, "/Zl"] } : spec, stop)
        }, NativeModuleReuse.Shadow);
        Check(!OperatingSystem.IsWindows() || (result.ModuleReuse!.Differences.Count == 1 && result.ModuleReuse.Differences.Single().Value.EndsWith(".obj changed", StringComparison.Ordinal)),
            "a different object is reported: " + string.Join("; ", result.ModuleReuse!.Differences));

        // 컴파일이 실패하면 다르다고 센다.
        NativeBuildResult failed = await new NativeBuildEngine().BuildAsync(grown with { ModuleReuse = NativeModuleReuse.Shadow, RunProcess = (_, _) => Task.FromResult(new ProcessResult(1, "", "broken on purpose")) });
        Check(!failed.Succeeded && failed.ModuleReuse!.Differences.Count != 0 && failed.ModuleReuse.Avoidable == 0, "a failed compile is reported");

        // 판정이 없던 때의 기록은 컴파일하지 않고 채운다. 다음에 모듈이 늘면 쓴다.
        string cache = Path.Combine(project.Request.OutputDirectory, "native-cache.json");
        File.Delete(cache);
        await project.BuildAsync(project.Request, NativeModuleReuse.Off);
        Check(!File.ReadAllText(cache).Contains("\"Macros\"", StringComparison.Ordinal), "an off build records nothing");
        result = await project.BuildAsync(project.Request, NativeModuleReuse.On);
        Check(project.Compiled(result, project.Request).Length == 0 && File.ReadAllText(cache).Contains("\"Macros\"", StringComparison.Ordinal), "old records are completed without compiling");
        project.Expect("a completed record", grown, Changed);

        // 그 사이에 먼저 찾아지는 파일이 생긴 기록은 채우지 않는다. 컴파일할 때도 있던 것이 되기 때문이다.
        await project.BuildAsync(project.Request, NativeModuleReuse.Off);
        string early = project.Write("src/readme/value.h", "#pragma once\n");
        NativeBuildRequest with = project.Change(module => module with { PrivateIncludeDirectories = [Path.GetDirectoryName(early)!, project.At("p/pub"), project.At("q/pub")] });
        File.Delete(early);
        await project.BuildAsync(with, NativeModuleReuse.Off);
        project.Write("src/readme/value.h", "#pragma once\n#define VALUE 7\n");
        Check(project.Stale(with).SequenceEqual(["macro", "value"]), "a file that appeared after the compile: " + string.Join(", ", project.Stale(with)));
        JsonObject records = JsonNode.Parse(File.ReadAllText(cache))!["Actions"]!.AsObject();
        Check(records.Where(pair => pair.Key.Contains("value", StringComparison.Ordinal)).All(pair => pair.Value!["Includes"]!["Modules"] is null), "such a record is not completed");
    }

    private static async Task UsesPchAsync(Project project)
    {
        await project.BuildAsync(project.Request, NativeModuleReuse.On);
        NativeBuildRequest grown = project.WithOther();
        NativeBuildResult result = await project.BuildAsync(grown, NativeModuleReuse.On);
        Check(project.Compiled(result, grown).SequenceEqual(Sources.Select(source => source.Name).Order(StringComparer.Ordinal)) && result.ModuleReuse!.Reused == 1,
            "the C source is reused: " + string.Join(", ", project.Compiled(result, grown)) + "; " + result.ModuleReuse!.Reused);
    }

    private static async Task UsesSharedPchAsync(Project project)
    {
        project.Write("d/pub/shared_pch.h", "#pragma once\n#include <dep.h>\n");
        NativeBuildRequest Shared(NativeBuildRequest request) => request with
        {
            Modules = [.. request.Modules.Select(module => module.Name == "Dep" ? module with { SharedPchHeader = "shared_pch.h" } : module.Name == "ReuseLib"
                ? module with { PrivateDefines = ["LIB_ONLY=1"] } : module)]
        };
        NativeBuildRequest before = Shared(project.Request);
        NativeBuildRequest grown = Shared(project.WithOther());
        NativeBuildResult first = await project.BuildAsync(before, NativeModuleReuse.On);
        Check(first.PchActions == 1, "the fixture uses the shared PCH");
        NativeBuildResult result = await project.BuildAsync(grown, NativeModuleReuse.On);
        Check(project.Compiled(result, grown).SequenceEqual(Changed), "only these are compiled: " + string.Join(", ", project.Compiled(result, grown)));
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }

    // ReuseLib의 번역 단위마다 규칙 하나를 쓴다. 처음에는 Dep에만 의존한다. Other는 나중에 더하는 모듈이다.
    private sealed class Project
    {
        private readonly string folder;

        public Project(NativeBuildRequest template, string folder, bool pch = false)
        {
            this.folder = folder;
            Write("d/pub/dep.h", "#pragma once\nROCKS_DEP_API int Dep();\n");
            string dep = Write("d/dep.cpp", "#include <dep.h>\nint Dep() { return 3; }\n");
            foreach ((string place, int value) in new[] { ("p", 1), ("q", 2) })
            {
                Write(place + "/pub/value.h", $"#pragma once\n#define VALUE {value}\n");
                Write(place + "/shared/up.h", $"#pragma once\n#define UP {value}\n");
            }

            Write("o/pub/other.h", "#pragma once\nROCKS_OTHER_API int Other();\n");
            Write("o/pub/value.h", "#pragma once\n#define VALUE 5\n");
            string other = Write("o/other.cpp", "#include <other.h>\nint Other() { return 4; }\n");
            string header = Write("src/lib_pch.h", "#pragma once\n");
            string[] sources = [.. Sources.Select(source => Write($"src/{source.Name}.cpp", source.Text))];
            string c = Write("src/plain_c.c", "int Read_plain_c(void) { return 1; }\n");
            string main = Write("app/main.cpp", "int Read_plain();\nint main() { return Read_plain() - 1; }\n");
            Request = template with
            {
                RootDirectory = folder,
                OutputDirectory = At("out"),
                Modules =
                [
                    new() { Name = "Dep", Sources = [dep], PublicIncludeDirectories = [At("d/pub")] },
                    new() { Name = "Other", Sources = [other], PublicIncludeDirectories = [At("o/pub")] },
                    new()
                    {
                        Name = "ReuseLib",
                        Sources = pch ? [.. sources, c] : sources,
                        Unity = UnityMode.Off,
                        PrivateIncludeDirectories = [At("p/pub"), At("q/pub")],
                        PrivateDependencies = ["Dep"],
                        PrivatePchHeader = pch ? header : null,
                        PrivatePchMinTus = 1
                    },
                    new() { Name = "ReuseApp", Kind = NativeModuleKind.Executable, Sources = [main], PrivateDependencies = ["ReuseLib"] }
                ],
                Targets = ["ReuseApp"],
                IncludeCheck = NativeIncludeCheck.On
            };
        }

        public NativeBuildRequest Request { get; }

        public string At(string relative) => Path.GetFullPath(Path.Combine(folder, relative));

        public string Write(string relative, string text)
        {
            string path = At(relative);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, text);
            // 빌드는 시작과 50 ms 안에 바뀐 파일을 도는 중에 바뀐 것으로 본다.
            File.SetLastWriteTimeUtc(path, DateTime.UtcNow.AddSeconds(-2));
            return path;
        }

        public NativeBuildRequest Change(Func<NativeModuleInput, NativeModuleInput> change) =>
            Request with { Modules = [.. Request.Modules.Select(module => module.Name == "ReuseLib" ? change(module) : module)] };

        public NativeBuildRequest WithOther() => Change(module => module with { PrivateDependencies = ["Dep", "Other"] });

        public async Task<NativeBuildResult> BuildAsync(NativeBuildRequest request, NativeModuleReuse mode)
        {
            await Task.Delay(100);
            NativeBuildResult result = await new NativeBuildEngine().BuildAsync(request with { ModuleReuse = mode });
            Check(result.Succeeded, "module reuse fixture build failed: " + result.Failure + "\n" +
                string.Join("\n", result.Actions.Where(action => !action.Succeeded).Select(action => action.StdOut + action.StdErr)));
            return result;
        }

        public string[] Compiled(NativeBuildResult result, NativeBuildRequest request)
        {
            Dictionary<string, string> sources = Compiles(ActionGraph.Create(request)).ToDictionary(action => action.Id, action => action.Source!);
            return [.. result.Actions.Where(action => action.Executed && sources.ContainsKey(action.Id)).Select(action => Path.GetFileNameWithoutExtension(sources[action.Id]))
                .Order(StringComparer.Ordinal)];
        }

        public Dictionary<string, string> Objects(NativeBuildRequest request) =>
            Compiles(ActionGraph.Create(request)).ToDictionary(action => Path.GetFileNameWithoutExtension(action.Source!), action => Fingerprints.ComputeFileHash(action.Outputs[0]));

        public void Expect(string what, NativeBuildRequest request, string[] stale)
        {
            string[] actual = Stale(request);
            Check(actual.SequenceEqual(stale), $"{what}: expected [{string.Join(", ", stale)}], got [{string.Join(", ", actual)}]");
        }

        // 컴파일하지 않고 판정만 한다. 정의 헤더는 계획이 쓰는 파일이라 먼저 쓴다.
        public string[] Stale(NativeBuildRequest request)
        {
            NativePlan plan = Plan(request, true);
            var check = new IncludeCheck(NativeIncludeCheck.On, plan, request.Toolchain, request.RootDirectory, request.OutputDirectory, null, NativeModuleReuse.On);
            var inputs = new BuildInputs(request.RootDirectory, request.OutputDirectory, request.Toolchain, plan) { Includes = check };
            string toolchain = Fingerprints.Toolchain(request.Toolchain);
            var store = new IncrementalStore(request.OutputDirectory);
            return [.. Compiles(plan).Where(action => !store.Judge(action, action.Keys(toolchain, inputs), inputs).Current)
                .Select(action => Path.GetFileNameWithoutExtension(action.Source!)).Order(StringComparer.Ordinal)];
        }

        public (ModuleCheck Check, NativeAction Action) Check(NativeBuildRequest request, string source, bool write = true) =>
            (new(NativeModuleReuse.On, File.ReadAllText), Compiles(Plan(request, write)).Single(action => Path.GetFileNameWithoutExtension(action.Source) == source));

        private static void Check(bool condition, string message) => ModuleReuseTests.Check(condition, message);

        private static IEnumerable<NativeAction> Compiles(NativePlan plan) => plan.Actions.Where(action => action.Kind == "Compile" && action.Module == "ReuseLib" &&
            !action.Source!.EndsWith(".c", StringComparison.Ordinal));

        private static NativePlan Plan(NativeBuildRequest request, bool write)
        {
            NativePlan plan = ActionGraph.Create(request);
            foreach (PlannedFile file in write ? plan.GeneratedFiles : [])
            {
                Directory.CreateDirectory(Path.GetDirectoryName(file.Path)!);
                File.WriteAllText(file.Path, file.Content.ToString()!);
            }

            return plan;
        }
    }
}
