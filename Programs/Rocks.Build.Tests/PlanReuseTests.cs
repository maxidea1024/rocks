using System.Text.Json;
using System.Text.Json.Serialization.Metadata;
using Rocks.Build;
using Rocks.Tooling.Common;

/// <summary>
/// 빌드 정보 정의 TU를 더할 때 바뀐 모듈만 다시 계획하는 것(<see cref="ActionGraph.AddSources"/>, Docs/Design/BuildReuse 9.8절)을 검사한다. 모든 경우에
/// 그 계획이 더한 요청을 처음부터 계획한 것과 글자까지 같아야 한다: 모듈 추가·삭제, Build.cs 변경, 생성 헤더·생성 소스 변경, 링크 방식, 유니티·PCH·작업
/// 파일 분리. 다시 계획하지 않은 모듈은 앞 계획의 것 그대로다. 컴파일은 하지 않는다.
/// </summary>
internal static class PlanReuseTests
{
    // 계획 전체를 글자로 적는다. PreRun은 실행 직전 검사(지연 평가)라 뺀다.
    private static readonly JsonSerializerOptions Everything = new()
    {
        WriteIndented = true,
        TypeInfoResolver = new DefaultJsonTypeInfoResolver
        {
            Modifiers =
            {
                info =>
                {
                    foreach (JsonPropertyInfo property in info.Properties.Where(property => property.PropertyType == typeof(Lazy<string>)).ToArray())
                    {
                        info.Properties.Remove(property);
                    }
                }
            }
        }
    };

    public static void Run(NativeBuildRequest request, string root, Action<string> pass)
    {
        string fixture = Directory.CreateDirectory(Path.Combine(root, "plan-reuse")).FullName;
        string Write(string relative, string content)
        {
            string path = Path.GetFullPath(Path.Combine(fixture, relative));
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, content);
            return path;
        }

        Write("core/include/core/Core.h", "#pragma once\nint CoreValue() noexcept;\n");
        Write("core/include/core/CorePch.h", "#pragma once\n#include <core/Core.h>\n");
        Write("headers/include/headers/Only.h", "#pragma once\n");
        Write("extra/include/extra/Extra.h", "#pragma once\n");
        string generatedHeader = Write("out/Generated/Lib/Public/Lib.generated.h", "#pragma once\n");
        string generatedSource = Write("out/Generated/Lib/Source/Lib.generated.cpp", "int LibGenerated() noexcept { return 1; }\n");
        string[] Sources(string module, int count) => [.. Enumerable.Range(0, count).Select(index =>
            Write($"{module}/src/{module}{index}.cpp", $"#include <core/Core.h>\nint {module}Value{index}() noexcept {{ return {index}; }}\n"))];

        NativeModuleInput core = new()
        {
            Name = "Core",
            Sources = [.. Sources("core", 4), Write("core/src/raw.c", "int CoreRaw(void) { return 1; }\n"),
                Write("core/src/defines.cpp", "#define EARLY 1\n#include <core/Core.h>\n")],
            PublicIncludeDirectories = [Path.Combine(fixture, "core", "include")],
            SharedPchHeader = "core/CorePch.h",
            Unity = UnityMode.On,
            UnityAnchorFiles = int.MaxValue,
            ProvidesBuildInfo = true,
            ProvidesModuleTable = true
        };
        NativeModuleInput[] modules =
        [
            core,
            new() { Name = "Headers", PublicIncludeDirectories = [Path.Combine(fixture, "headers", "include")], PublicDependencies = ["Core"] },
            new()
            {
                Name = "Launch", Sources = Sources("launch", 1), PublicDependencies = ["Core"], ProvidesLaunch = true
            },
            new()
            {
                Name = "Lib", Sources = Sources("lib", 5), PublicDependencies = ["Headers"], PrivateDefines = ["LIB_PRIVATE=1"],
                PublicIncludeDirectories = [Path.GetDirectoryName(generatedHeader)!], ReflectionSources = [generatedSource],
                Unity = UnityMode.On, UnityAnchorFiles = int.MaxValue
            },
            new() { Name = "App", Kind = NativeModuleKind.Executable, Sources = Sources("app", 2), PublicDependencies = ["Lib", "Launch"] }
        ];
        NativeBuildRequest build = request with
        {
            RootDirectory = fixture,
            OutputDirectory = Path.Combine(fixture, "out"),
            Configuration = NativeConfiguration.Debug,
            EngineVersion = new EngineVersion(1, 2, 3),
            Modules = modules,
            Targets = ["App"],
            TargetName = "Fixture"
        };
        NativeModuleInput[] With(string name, Func<NativeModuleInput, NativeModuleInput> change) =>
            [.. modules.Select(module => module.Name == name ? change(module) : module)];

        // 경우마다 요청과, 요청을 만들기 전에 바꿀 파일이다. 빌드마다 첫 계획은 늘 처음부터 만들므로 앞 경우의 계획이 남지 않는다.
        (string Name, NativeBuildRequest Request, Action? Prepare)[] cases =
        [
            ("base", build, null),
            ("module added", build with
            {
                Modules = [.. With("App", module => module with { PublicDependencies = ["Lib", "Launch", "Extra"] }),
                    new() { Name = "Extra", Sources = Sources("extra", 2), PublicDependencies = ["Core"], PublicIncludeDirectories = [Path.Combine(fixture, "extra", "include")] }]
            }, null),
            ("module removed", build with
            {
                Modules = [.. With("App", module => module with { PublicDependencies = ["Launch"] }).Where(module => module.Name is not ("Lib" or "Headers"))]
            }, null),
            ("Build.cs definitions", build with { Modules = With("Lib", module => module with { PublicDefines = ["LIB_PUBLIC=2"] }) }, null),
            ("Build.cs dependencies", build with { Modules = With("Lib", module => module with { PublicDependencies = [], PrivateDependencies = ["Core"] }) }, null),
            ("Build.cs link settings", build with { Modules = With("Core", module => module with { AdditionalLinkArguments = ["/RocksPlanReuse"] }) }, null),
            ("Build.cs without unity", build with { Modules = With("Core", module => module with { Unity = UnityMode.Off }) }, null),
            ("generated header changed", build, () => File.WriteAllText(generatedHeader, "#pragma once\n#define LIB_GENERATED 2\n")),
            ("generated source added", build with
            {
                Modules = With("Lib", module => module with
                {
                    ReflectionSources = [generatedSource, Write("out/Generated/Lib/Source/Second.generated.cpp", "int LibSecond() noexcept { return 2; }\n")]
                })
            }, null),
            ("source added", build with { Modules = With("Core", module => module with { Sources = [.. module.Sources, Write("core/src/late.cpp", "int Late() { return 1; }\n")] }) }, null),
            ("without unity", build with { Unity = false }, null),
            ("without PCH", build with { Pch = false }, null),
            ("timing", build with { Timing = true }, null),
            ("working files", build with
            {
                WorkingSet = new HashSet<string>(NativeToolchains.PathComparer) { core.Sources[1], modules[3].Sources[2] }
            }, null)
        ];
        NativeLinkType[] linkTypes = request.Toolchain.Platform == NativePlatform.Android ? [NativeLinkType.Monolithic] : [NativeLinkType.Monolithic, NativeLinkType.Modular];
        foreach (NativeLinkType linkType in linkTypes)
        {
            // Monolithic은 실행 파일이, Modular는 빌드 정보를 주는 모듈이 정의 TU를 갖는다.
            string owner = linkType == NativeLinkType.Modular ? "Core" : "App";
            foreach ((string name, NativeBuildRequest input, Action? prepare) in cases)
            {
                prepare?.Invoke();
                string label = $"{linkType}, {name}";
                NativeBuildRequest planned = PathSpelling.OnDisk(input with { LinkType = linkType, OutputDirectory = Directory.CreateDirectory(Path.Combine(fixture, "out")).FullName });
                NativePlan first = ActionGraph.Create(planned);
                BuildInfoPreparation prepared = BuildInfoGenerator.Prepare(planned);
                Same(prepared.Plan, ActionGraph.Create(prepared.Request), label);
                SameText(planned, first, label);
                string definition = Path.Combine(planned.OutputDirectory, "BuildInfo", "App.BuildInfo.cpp");
                Check(prepared.Plan.Actions.Single(action => action.Source == definition).Module == owner && first.Actions.All(action => action.Source != definition),
                    $"{label}: the definition unit must be compiled by {owner}");
                Check(prepared.Request.Modules.Count(module => module.Sources.Contains(definition)) == 1, $"{label}: the definition unit must be added once");

                // 더한 모듈만 새 계획이다.
                (_, NativePlan extended) = ActionGraph.AddSources(planned, first, new Dictionary<string, string> { [owner] = definition });
                Same(extended, prepared.Plan, label + ", added again");
                string[] again = [.. extended.Modules.Where(pair => !ReferenceEquals(pair.Value, first.Modules[pair.Key])).Select(pair => pair.Key)];
                Check(again.SequenceEqual([owner]), $"{label}: planned again: {string.Join(", ", again)}");
            }

            // 코드가 없던 모듈에 더하면 소비 모듈의 링크도 바뀐다.
            NativeBuildRequest headerOnly = PathSpelling.OnDisk(build with { LinkType = linkType });
            string late = Write("headers/src/late.cpp", "int HeadersLate() noexcept { return 1; }\n");
            (NativeBuildRequest withLate, NativePlan latePlan) = ActionGraph.AddSources(headerOnly, ActionGraph.Create(headerOnly),
                new Dictionary<string, string> { ["headers"] = late });
            Same(latePlan, ActionGraph.Create(withLate), $"{linkType}, a module without code");
            Check(latePlan.Actions.Single(action => action.Id == "App:link").Inputs.Contains(latePlan.ModuleOutputs["Headers"]) || linkType == NativeLinkType.Modular,
                "the executable must link the new library");
        }

        // 계획이 읽은 뒤에 바뀐 소스와 새로 생긴 헤더는 빌드 끝의 비교가 잡아야 한다: 메모에 남은 값은 계획 전의 것이다.
        foreach (string moment in new[] { "build-info.inputs", "build-info.graph" })
        {
            NativeBuildRequest edited = PathSpelling.OnDisk(build);
            string source = Path.Combine(fixture, "lib", "src", "lib0.cpp");
            string include = Path.Combine(fixture, "core", "include");
            string header = Path.Combine(include, "core", "Late.h");
            string original = File.ReadAllText(source);
            int reached = 0;
            BuildInfoPreparation prepared = BuildInfoGenerator.Prepare(edited, phase =>
            {
                if (phase == moment)
                {
                    ++reached;
                    File.WriteAllText(source, "#define LATE 1\n" + original);
                    File.WriteAllText(header, "#pragma once\n");
                }
            });
            var after = new FileDigests();
            Check(reached == 1 && prepared.Digests.Raw(source) != after.Raw(source) &&
                !prepared.Digests.Tree(include, true, edited.OutputDirectory, edited.RootDirectory).Contains(header) &&
                after.Tree(include, true, edited.OutputDirectory, edited.RootDirectory).Contains(header),
                $"a file changed after {moment} must differ from the remembered inputs");
            File.WriteAllText(source, original);
            File.Delete(header);
        }

        // ISPC 원본만 있던 모듈은 라이브러리가 있어도 API 매크로가 비어 있다. 첫 C++ 소스를 더하면 소비 모듈의 매크로도 바뀐다.
        if (linkTypes.Contains(NativeLinkType.Modular))
        {
            NativeBuildRequest kernels = PathSpelling.OnDisk(build with
            {
                LinkType = NativeLinkType.Modular,
                Ispc = new IspcTool("ispc", "1.0.0", new string('0', 64)),
                Modules = [.. With("App", module => module with { PublicDependencies = ["Lib", "Launch", "Kernels"] }),
                    new() { Name = "Kernels", IspcSources = [Write("kernels/src/Kernel.ispc", "export void Kernel() {}\n")], PublicDependencies = ["Core"] }]
            });
            string first = Write("kernels/src/first.cpp", "int KernelsFirst() noexcept { return 1; }\n");
            (NativeBuildRequest withFirst, NativePlan firstPlan) = ActionGraph.AddSources(kernels, ActionGraph.Create(kernels),
                new Dictionary<string, string> { ["Kernels"] = first });
            Same(firstPlan, ActionGraph.Create(withFirst), "a module with ISPC sources only");
        }

        try
        {
            ActionGraph.AddSources(build, ActionGraph.Create(build), new Dictionary<string, string> { ["Missing"] = generatedSource });
            throw new InvalidOperationException("a source was added to an unknown module");
        }
        catch (ArgumentException error) when (error.Message.Contains("Missing is not in the plan", StringComparison.Ordinal))
        {
        }

        pass("plan reuse: adding the build information unit gives the same plan as planning everything again");
        CompilationDatabaseText();
        pass("plan reuse: shared argument text gives the same manifest and compile database as writing every command");
    }

    // 앞부분을 함께 쓰지 않는 계획은 명령마다 인자를 모두 적는다. 두 방식의 매니페스트와 compile DB가 글자까지 같아야 한다.
    private static void SameText(NativeBuildRequest request, NativePlan plan, string name)
    {
        Check(plan.LogicalCompiles.Any(compile => compile.Arguments is SharedArguments { Common.Count: > 0 }), name + ": no command shares its arguments");
        NativePlan separate = plan with { LogicalCompiles = [.. plan.LogicalCompiles.Select(compile => compile with { Arguments = compile.Arguments.ToArray() })] };
        string Manifest(NativePlan value) => BuildInfoGenerator.Manifest(request, value, "App", new string('0', 64), new FileDigests()).ToString();
        Check(Manifest(plan) == Manifest(separate), name + ": the build information manifest differs");
        string expected = JsonSerializer.Serialize(plan.LogicalCompiles.Select(compile => new
        {
            directory = request.RootDirectory,
            file = compile.Source,
            output = compile.Object,
            arguments = new[] { compile.Tool }.Concat(NativeAction.Resolve(compile.Arguments, [compile.Object])).ToArray()
        }), new JsonSerializerOptions { WriteIndented = true });
        Check(CompilationDatabase.Content(request.RootDirectory, plan.LogicalCompiles).ToString() == expected &&
            CompilationDatabase.Content(request.RootDirectory, separate.LogicalCompiles).ToString() == expected, name + ": the compile database differs");
    }

    // 계획에 잘 나오지 않는 글자와, 앞부분에 object 자리 표시가 있는 명령이다.
    private static void CompilationDatabaseText()
    {
        string[] awkward = ["-DNAME=\"a b\"", "C:\\한글 폴더\\<x>&'y'", "\u0001\t", "\ud83d\ude00", ""];
        LogicalCompile Command(string name, IReadOnlyList<string> common) => new("M", name + " \"소스\".cpp", "clang", new SharedArguments(common, ["-o", "{OUTPUT0}"]),
            name + ".o", name, []);
        string[] placed = ["-MF{OUTPUT0}.d", .. awkward];
        foreach (LogicalCompile[] commands in new LogicalCompile[][] { [], [Command("a", awkward)], [Command("a", awkward), Command("b", awkward), Command("c", placed), Command("d", placed), Command("e", [])] })
        {
            string expected = JsonSerializer.Serialize(commands.Select(compile => new
            {
                directory = "루트",
                file = compile.Source,
                output = compile.Object,
                arguments = new[] { compile.Tool }.Concat(NativeAction.Resolve(compile.Arguments, [compile.Object])).ToArray()
            }), new JsonSerializerOptions { WriteIndented = true });
            Check(CompilationDatabase.Content("루트", commands).ToString() == expected, $"compile database of {commands.Length} commands");
        }
    }

    private static void Same(NativePlan actual, NativePlan expected, string name)
    {
        string[] actualLines = JsonSerializer.Serialize(actual, Everything).Split('\n');
        string[] expectedLines = JsonSerializer.Serialize(expected, Everything).Split('\n');
        int difference = actualLines.Zip(expectedLines).TakeWhile(pair => pair.First == pair.Second).Count();
        Check(actualLines.Length == expectedLines.Length && difference == actualLines.Length,
            $"{name}: line {difference + 1} of the plan differs: '{actualLines.ElementAtOrDefault(difference)}', expected '{expectedLines.ElementAtOrDefault(difference)}'");
        Check(actual.Actions.Count > 5 && actual.LogicalCompiles.Count > 5, name + ": the fixture plan is too small");
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException("Plan reuse: " + message);
        }
    }
}
