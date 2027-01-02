using Rocks.Build;
using Rocks.Build.Rules;
using Rocks.Tooling.Checks;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// 셰이더 도구 정책(Docs/Design/ShaderSystem 9절)의 저장소 실행과 음성 대조다: 도구 표 참조(shader-tool-table), binary 로드
// (shader-tool-binary-load), 워커 격리(shader-worker-isolation, 11.1절 SC1), Release 배제(release-*).
internal static class ShaderToolPolicyTests
{
    private static readonly string[] BinaryLibraries = ["DirectXShaderCompiler"];

    private static readonly string[] BinaryHeaders = ["dxc/dxcapi.h"];

    public static void Register(TestSuite suite, Options options)
    {
        suite.Add("Policy.RepositoryShaderTools", () => NoFailures(PolicyChecks.ShaderToolReferences(options.Root)));
        suite.Add("Policy.RepositoryShaderToolTable", () => RepositoryShaderToolTable(options.Root));
        suite.Add("Policy.ShaderToolReferenceControls", ReferenceControls);
        suite.Add("Policy.RepositoryReleaseExclusion", () =>
        {
            ReleaseExclusionResult result = ReleaseExclusion.Check(options.Root, ReleaseExclusion.DefaultRulesAssembly(options.Root));
            NoFailures(result.Failures);
            // SH2에서 알려진 예외(D3D12·D3D11 d3dcompiler, Windows OpenGLGraphics)를 모두 지웠다(ShaderSystem 16.1절 SH2e2).
            Verify.That(result.Notices.Count == 0, "unexpected Release exception notices: " + string.Join('\n', result.Notices));
        });
        suite.Add("Policy.ReleaseExclusionControls", ReleaseControls);
        suite.Add("Policy.RepositoryCookerModuleSet",
            () => NoFailures(CookerModuleSet.Check(options.Root, ReleaseExclusion.DefaultRulesAssembly(options.Root))));
        suite.Add("Policy.CookerModuleSetControls", CookerControls);
        suite.Add("Policy.RepositoryShaderTypeRegistrations", () => RepositoryShaderTypeModules(options.Root));
        suite.Add("Policy.ShaderTypeSourceControls", ShaderTypeSourceControls);
        suite.Add("Policy.ShaderTypeModuleControls", ShaderTypeModuleControls);
        suite.Add("Policy.RepositoryEngineRuntimeCoverage",
            () => NoFailures(EngineRuntimeCoverage.Check(options.Root, ReleaseExclusion.DefaultRulesAssembly(options.Root))));
        suite.Add("Policy.EngineRuntimeCoverageControls", RuntimeCoverageControls);
        suite.Add("Policy.RepositoryEditorReflectionModules",
            () => NoFailures(EditorReflectionModules.Check(options.Root, ReleaseExclusion.DefaultRulesAssembly(options.Root))));
        suite.Add("Policy.EditorReflectionModuleControls", EditorReflectionControls);
    }

    // 에디터가 싣고 시작하는 리플렉션 모듈(Docs/Design/BuildTargets 3.3절 BD70)의 음성 대조다.
    private static void EditorReflectionControls()
    {
        NativeModuleInput[] modules =
        [
            new() { Name = "Editor", Kind = NativeModuleKind.Executable, PublicDependencies = ["Launch"], DynamicModules = ["Shell", "Ai", "Console"] },
            new() { Name = "Launch" }, new() { Name = "Shell", PublicDependencies = ["World"] }, new() { Name = "World" },
            new() { Name = "Ai", PrivateDependencies = ["Navigation"] }, new() { Name = "Navigation" }, new() { Name = "Console" }, new() { Name = "Lost" },
            new() { Name = "Exchange", PublicDependencies = ["ExchangeTypes"] }, new() { Name = "ExchangeTypes" }
        ];
        IReadOnlyList<CheckFailure> Check(string module, params string[] started) =>
            EditorReflectionModules.Analyze(modules, [module], ["Editor"], ["Exchange"], started, NativePlatform.Windows);
        void Single(IReadOnlyList<CheckFailure> failures, string expected) =>
            Verify.That(failures.Count == 1 && failures[0].ToString().Contains(expected, StringComparison.Ordinal), $"expected '{expected}': " + string.Join('\n', failures));

        // 실행 파일의 링크 의존, 이름으로 시작한 모듈과 그 링크 의존, 플러그인 모듈은 시작한다.
        foreach (string module in new[] { "Launch", "World", "Ai", "Navigation", "Exchange", "ExchangeTypes" })
        {
            NoFailures(Check(module, "Shell", "Ai"));
        }

        Single(Check("Lost", "Shell", "Ai"), "module Lost has reflected types but RocksStrata does not carry it");
        // 시작 목록에 적어도 싣지 않으면 시작할 수 없다.
        Single(Check("Lost", "Shell", "Lost"), "does not carry it");
        Single(Check("Console", "Shell", "Ai"), "module Console has reflected types but RocksStrata never starts it");
        Single(Check("Navigation", "Shell"), "never starts it");

        const string source = "constexpr StringView First[] = {\n    \"Ai\", \"World\",\n};\nconstexpr StringView Second[] = {\"Shell\"};\n";
        Verify.That(EditorReflectionModules.ListedModules(source, "First").SequenceEqual(["Ai", "World"]), "the module list must be read in order");
        Verify.That(EditorReflectionModules.ListedModules(source, "Second").SequenceEqual(["Shell"]), "the second module list must be read");
        Verify.That(EditorReflectionModules.ListedModules(source, "Third").Count == 0, "a missing module list is empty");

        using TemporaryDirectory temporary = new();
        const string entry = """{ "schema": 1, "entries": [{ "kind": "KIND", "name": "a", "id": "0", "aliases": [], "retired": RETIRED }] }""";
        NativeModuleInput Module(string name, string kind, string retired, bool testOnly = false)
        {
            temporary.Write($"Engine/Source/Runtime/{name}/{name}.rocksids.json",
                entry.Replace("KIND", kind, StringComparison.Ordinal).Replace("RETIRED", retired, StringComparison.Ordinal));
            return new() { Name = name, ModuleDirectory = $"Engine/Source/Runtime/{name}", TestOnly = testOnly };
        }

        NativeModuleInput[] files =
        [
            Module("Live", "type", "false"), Module("Retired", "type", "true"), Module("Field", "field", "false"), Module("Fixture", "type", "false", testOnly: true),
            new() { Name = "Plain", ModuleDirectory = "Engine/Source/Runtime/Plain" }, new() { Name = "Vendor" }
        ];
        Verify.That(EditorReflectionModules.ReflectionModules(temporary.Root, files).SequenceEqual(["Live"]), "only a live type of a product module counts");
    }

    // 엔진 런타임 모듈을 게임 구성으로 짓는 타깃(Docs/Design/BuildTargets 3.14절 BD54)의 음성 대조다.
    private static void RuntimeCoverageControls()
    {
        static NativeModuleInput Module(string name, string folder, Rocks.Build.Descriptors.ModuleType type = Rocks.Build.Descriptors.ModuleType.Runtime) =>
            new() { Name = name, ModuleDirectory = $"{folder}/{name}", Type = type };
        NativeModuleInput[] modules =
        [
            Module("Core", "Core/Source/Runtime"), Module("World", "Engine/Source/Runtime"),
            Module("Window", "Engine/Source/Runtime", Rocks.Build.Descriptors.ModuleType.ClientOnly),
            Module("Browser", "Engine/Source/Runtime", Rocks.Build.Descriptors.ModuleType.ClientOnly) with { SdkExclusionReason = "big files" },
            Module("Tools", "Engine/Source/Developer", Rocks.Build.Descriptors.ModuleType.Developer)
        ];
        static EngineRuntimeCoverage.EvaluatedTarget Target(string name, TargetType type, params string[] built) =>
            new(name, new(type), new HashSet<string>(built, StringComparer.OrdinalIgnoreCase));
        EngineRuntimeCoverage.EvaluatedTarget game = Target("Engine", TargetType.Game, "Core", "World", "Window");
        EngineRuntimeCoverage.EvaluatedTarget server = Target("EngineServer", TargetType.Server, "Core", "World");
        EngineRuntimeCoverage.EvaluatedTarget sandbox = Target("Sandbox", TargetType.Game, "Core", "Browser");
        IReadOnlyList<CheckFailure> Check(NativePlatform platform, params EngineRuntimeCoverage.EvaluatedTarget[] targets) =>
            EngineRuntimeCoverage.Analyze(modules, targets, platform, NativeConfiguration.Release);
        void Single(IReadOnlyList<CheckFailure> failures, string expected) =>
            Verify.That(failures.Count == 1 && failures[0].ToString().Contains(expected, StringComparison.Ordinal), $"expected '{expected}': " + string.Join('\n', failures));

        NoFailures(Check(NativePlatform.Windows, game, server, sandbox));
        // Server 타깃은 Windows에서만 짓는다.
        NoFailures(Check(NativePlatform.Android, game, sandbox));
        Single(Check(NativePlatform.Windows, game, sandbox), "target EngineServer is missing");
        Single(Check(NativePlatform.Windows, Target("Engine", TargetType.Game, "Core", "World"), server, sandbox), "target Engine does not build module Window");
        Single(Check(NativePlatform.Windows, game, Target("EngineServer", TargetType.Server, "Core"), sandbox), "target EngineServer does not build module World");
        Single(Check(NativePlatform.Windows, game, server), "module Browser is left out of the installed SDK");
        Single(Check(NativePlatform.Windows, Target("Engine", TargetType.Game, "Core", "World", "Window", "Browser"), server, sandbox),
            "module Browser declares SdkExclusionReason but a module of target Engine depends on it");
        // 에디터 데이터를 켠 타깃과 내보내는 타깃은 뺀 모듈의 게임 구성 컴파일을 대신하지 못한다.
        Single(Check(NativePlatform.Windows, game, server, Target("Strata", TargetType.Editor, "Browser")), "module Browser is left out of the installed SDK");
    }

    // 저장소의 셰이더 도구 표에는 이 다섯만 있다(Docs/Design/ShaderSystem 9절). 셰이더와 상관없는 binary 라이브러리를 더했는데 여기서 걸리면, 그
    // 파일의 role이 runtime이나 tool이 아닌지 본다(실행 파일 옆에 복사하는 파일은 redist다). C++ 시험 ShaderToolTable_*과 같은 목록이다.
    private static void RepositoryShaderToolTable(string root)
    {
        string[] expected = ["D3DCompiler", "DirectXShaderCompiler", "MetalToolchain", "SpirvCross", "SpirvTools"];
        string[] tools = [.. ThirdPartyManifest.LibraryDirectories(root).Select(ThirdPartyManifest.Read).Where(manifest => manifest.IsShaderTool)
            .Select(manifest => manifest.Name).Order(StringComparer.Ordinal)];
        Verify.That(tools.SequenceEqual(expected, StringComparer.Ordinal), "shader tools of the repository: " + string.Join(", ", tools));
        foreach (string host in ThirdPartyManifest.HostKeys)
        {
            Verify.That(ShaderToolTableSource.Generate(root, host).Contains($"Span<const ShaderTool>(Tools, {expected.Length}u)", StringComparison.Ordinal),
                $"the shader tool table of {host} does not list the {expected.Length} tools");
        }
    }

    // 쿠커 모듈 집합(Docs/Design/BuildTargets 3.10절 4항)의 음성 대조다: 출시 타깃 폐포의 Runtime·ClientOnly 엔진 모듈이 쿠커 폐포에 없으면 실패,
    // Developer 모듈·실행 파일·플러그인 모듈은 대상이 아니고, 쿠커에만 있는 모듈(⊇)은 허용이다.
    private static void CookerControls()
    {
        NativeModuleInput[] modules =
        [
            new() { Name = "Game", Kind = NativeModuleKind.Executable, PublicDependencies = ["Engine", "Renderer", "Importer"] },
            new() { Name = "Engine", PublicDependencies = ["Core"] },
            new() { Name = "Core" },
            new() { Name = "Renderer", Type = Rocks.Build.Descriptors.ModuleType.ClientOnly, PublicDependencies = ["Engine"] },
            new() { Name = "Importer", PublicDependencies = ["Engine", "VendorSdk"] },
            new() { Name = "VendorSdk" },
            new() { Name = "Tools", Type = Rocks.Build.Descriptors.ModuleType.Developer, PublicDependencies = ["Engine"] },
            new() { Name = "Cooker", Kind = NativeModuleKind.Executable, PublicDependencies = ["Engine", "Tools"] },
            new() { Name = "FullCooker", Kind = NativeModuleKind.Executable, PublicDependencies = ["Engine", "Renderer", "Tools"] }
        ];
        var plugin = new HashSet<string>(["Importer"], StringComparer.OrdinalIgnoreCase);
        var none = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

        // 쿠커가 Renderer(ClientOnly)를 링크하지 않으면 그 모듈 하나가 실패다. Importer는 플러그인 모듈이라 대상이 아니다.
        IReadOnlyList<CheckFailure> missing = CookerModuleSet.Analyze(modules, ["Cooker"], [("Game", ["Game"], plugin)], NativePlatform.Windows);
        Verify.That(missing.Count == 1 && missing[0].ToString().Contains("module Renderer is not linked into the Commandlet", StringComparison.Ordinal),
            "a shipping ClientOnly module the cooker does not link must fail: " + string.Join('\n', missing));

        // 플러그인 표시가 없으면 Importer와 그 의존 VendorSdk도 엔진 모듈이라 실패다(표시가 있으면 플러그인을 거쳐서만 닿는 VendorSdk는
        // 플러그인 몫이다).
        IReadOnlyList<CheckFailure> unmarked = CookerModuleSet.Analyze(modules, ["FullCooker"], [("Game", ["Game"], none)], NativePlatform.Windows);
        Verify.That(unmarked.Count == 2 && unmarked.Any(failure => failure.ToString().Contains("module Importer", StringComparison.Ordinal)) &&
                    unmarked.Any(failure => failure.ToString().Contains("module VendorSdk", StringComparison.Ordinal)),
            "an engine Runtime module the cooker does not link must fail: " + string.Join('\n', unmarked));

        // 쿠커가 출시 폐포를 모두 링크하면 통과한다(쿠커에만 있는 Developer 모듈 Tools는 허용).
        NoFailures(CookerModuleSet.Analyze(modules, ["FullCooker"], [("Game", ["Game"], plugin)], NativePlatform.Windows));
        Verify.That(Throws(() => CookerModuleSet.Analyze(modules, ["Missing"], [], NativePlatform.Windows)),
            "an unknown cooker module must be an argument error");
    }

    // 저장소에서 셰이더 타입을 등록하는 모듈이다. 소스에서 찾는 방법이 아무것도 못 찾게 되면 cooker-module-set의 셰이더 규칙이 조용히 비므로, 엔진의
    // 셋이 늘 있는지 본다.
    private static void RepositoryShaderTypeModules(string root)
    {
        NoFailures(PolicyChecks.ShaderTypeRegistrations(root));
        IReadOnlyList<string> names = PolicyChecks.ShaderTypeModuleNames(root);
        foreach (string name in new[] { "RenderBase", "RendererShaders", "UiRender" })
        {
            Verify.That(names.Contains(name), $"the shader type module {name} was not found: " + string.Join(", ", names));
        }

        Verify.That(!names.Contains("ShaderCore") && !names.Contains("ShaderCompiler"),
            "a module that only defines or mentions the registration is not a shader type module: " + string.Join(", ", names));
    }

    // 소스에서 셰이더 타입 모듈과 등록부 직접 호출을 찾는 검사의 양성·음성 대조다(Docs/Design/ShaderSystem 16.9절 SSD120).
    private static void ShaderTypeSourceControls()
    {
        using TemporaryDirectory temporary = new();
        const string registration = "class M { shader::ShaderTypeModuleRegistration shaders_{Types()}; };\n";
        temporary.Write("Engine/Source/Runtime/Sky/Private/SkyModule.cpp", registration);
        temporary.Write("Engine/Plugins/Editor/Paint/Source/PaintGpu/Private/PaintGpuModule.cpp", registration);

        // 정의하는 모듈, 주석과 문자열, 시험, 실행 파일은 셰이더 타입 모듈이 아니다. 거기(와 등록부가 아닌 것)의 Register도 위반이 아니다.
        temporary.Write("Engine/Source/Runtime/ShaderCore/Private/ShaderTypeRegistry.cpp",
            "Result<void> ShaderTypeModuleRegistration::Startup() { ShaderTypeRegistry* registry = services.Find<ShaderTypeRegistry>();\n" +
            "registry->Register(types_); registry->RegisterVertexInputTypes(inputs_); }\n");
        temporary.Write("Engine/Source/Developer/Notes/Private/Notes.cpp",
            "// ShaderTypeModuleRegistration; registry.RegisterVertexInputTypes(x)\nconst char* text = \"ShaderTypeModuleRegistration\";\n");
        temporary.Write("Engine/Source/Runtime/Water/Tests/WaterTests.cpp",
            registration + "ShaderTypeRegistry registry(allocator); registry.Register(types); registry.RegisterVertexInputTypes(inputs);\n");
        temporary.Write("Engine/Plugins/Editor/Paint/Source/Paint/Tests/PaintTests.cpp", registration + "host.Registry().Register(types);\n");
        temporary.Write("Programs/Viewer/Private/Viewer.cpp", registration + "host.Registry().Register(types);\n");
        temporary.Write("Engine/Source/Runtime/Host/Private/Host.cpp",
            "auto created = UniquePtr<ShaderTypeRegistry>::TryMake(allocator); services.Register(*created.Value()); services.Register(registry_);\n" +
            "cvars.Register(entry); const ShaderTypeRegistry& registry = host.Registry(); registry.Find(hash);\n");
        temporary.Write("Engine/Source/Runtime/Host/Private/Assets.cpp", "AssetTypes& registry = assets; registry.Register(type);\n");
        IReadOnlyList<string> names = PolicyChecks.ShaderTypeModuleNames(temporary.Root);
        Verify.That(names.SequenceEqual(["PaintGpu", "Sky"], StringComparer.Ordinal), "shader type modules: " + string.Join(", ", names));
        NoFailures(PolicyChecks.ShaderTypeRegistrations(temporary.Root));

        // 엔진과 플러그인의 모듈이 등록부를 직접 부르는 모양이다. 마지막은 멤버가 헤더에 있는 경우다.
        temporary.Write("Engine/Source/Runtime/Sky/Private/Direct.h", "class Direct { UniquePtr<shader::ShaderTypeRegistry> owned_; };\n");
        foreach (string source in new[]
        {
            "auto* found = services.Find<shader::ShaderTypeRegistry>(); found->Register(Types());",
            "Result<void> Add(ShaderTypeRegistry& registry) { return registry.Register(Types()); }",
            "Result<void> Add(ShaderTypeRegistry* const registry) { return registry->Register(Types()); }",
            "ShaderTypeRegistry local{allocator}; local\n    .Register(Types());",
            "(void)host.Registry().Register(Types());",
            "(void)shaders_.Registry()->Register(Types());",
            "anything.RegisterVertexInputTypes(Inputs());",
            "owned_->Register(Types());"
        })
        {
            foreach (string file in new[] { "Engine/Source/Runtime/Sky/Private/Direct.cpp", "Engine/Plugins/Editor/Paint/Source/PaintGpu/Private/Direct.cpp" })
            {
                bool member = source.StartsWith("owned_", StringComparison.Ordinal);
                if (member && file.StartsWith("Engine/Plugins/", StringComparison.Ordinal))
                {
                    continue;
                }

                temporary.Write(file, "// first line\n" + source + "\n");
                IReadOnlyList<CheckFailure> failures = PolicyChecks.ShaderTypeRegistrations(temporary.Root);
                Verify.That(failures.Count == 1 && failures[0].Path == file && failures[0].Line == 2 && failures[0].Rule == "shader-type-registration",
                    $"a direct shader registry call escaped audit in {file}: {source}\n" + string.Join('\n', failures));
                temporary.Write(file, "// clean\n");
            }
        }
    }

    // 셰이더 타입 모듈의 종류·단계와 쿠커·출시 타깃의 집합 규칙의 양성·음성 대조다(같은 절 규칙 1–4).
    private static void ShaderTypeModuleControls()
    {
        const Rocks.Build.Descriptors.ModuleType runtime = Rocks.Build.Descriptors.ModuleType.Runtime;
        const Rocks.Build.Descriptors.ModuleType clientOnly = Rocks.Build.Descriptors.ModuleType.ClientOnly;
        const Rocks.Build.Descriptors.ModuleType editor = Rocks.Build.Descriptors.ModuleType.Editor;
        const Rocks.Build.Descriptors.LoadingPhase normal = Rocks.Build.Descriptors.LoadingPhase.Default;
        const Rocks.Build.Descriptors.LoadingPhase late = Rocks.Build.Descriptors.LoadingPhase.PostEngineInit;
        static void One(IReadOnlyList<CheckFailure> failures, string part, string what) => Verify.That(
            failures.Count == 1 && failures[0].Rule == "cooker-module-set" && failures[0].Message.Contains(part, StringComparison.Ordinal),
            what + ": " + string.Join('\n', failures));

        // 규칙과 기술자에서 찾기: 플러그인 모듈은 기술자의 종류·단계·플랫폼이고, 규칙이 없는 모듈은 실패다.
        Rocks.Build.Descriptors.PluginDescriptor plugin = new("Paint", "Engine/Plugins/Editor/Paint/Paint.rocksplugin", 1, 1, "1.0", "Paint", "", "Editor",
            false, [new("PaintGpu", editor, late, null), new("PaintWind", clientOnly, normal, [NativePlatform.Windows, NativePlatform.Android])], [])
        {
            Platforms = [NativePlatform.Windows, NativePlatform.MacOS]
        };
        NativeModuleInput[] rules = [new() { Name = "Sky", Type = clientOnly }, new() { Name = "PaintGpu" }, new() { Name = "PaintWind" }];
        List<CheckFailure> unknown = [];
        IReadOnlyList<ShaderTypeModule> found = ShaderTypeModules.Describe(["PaintGpu", "PaintWind", "Sky", "Stray"], rules, [plugin], unknown);
        One(unknown, "module Stray registers shader types but has no build rule", "a shader type module without a rule must fail");
        Verify.That(found.Count == 3 && found[0] is { Plugin: "Paint", Type: Rocks.Build.Descriptors.ModuleType.Editor, LoadingPhase: late } &&
                    found[1].SupportsPlatform(NativePlatform.Windows) && !found[1].SupportsPlatform(NativePlatform.MacOS) &&
                    !found[1].SupportsPlatform(NativePlatform.Android) && found[0].SupportsPlatform(NativePlatform.MacOS) &&
                    found[2] is { Plugin: null, Type: Rocks.Build.Descriptors.ModuleType.ClientOnly } && found[2].SupportsPlatform(NativePlatform.IOS),
            "shader type modules take the plugin descriptor values: " + string.Join('\n', found));

        // 규칙 1·2: 단계와 종류.
        NoFailures(ShaderTypeModules.CheckDeclarations([new("A", runtime, normal), new("B", clientOnly, Rocks.Build.Descriptors.LoadingPhase.None),
            new("C", editor, normal, "Paint"), new("D", runtime, Rocks.Build.Descriptors.LoadingPhase.PostDefault, "Paint")]));
        One(ShaderTypeModules.CheckDeclarations([new("A", runtime, late)]), "starts at PostEngineInit", "an engine module after the freeze must fail");
        One(ShaderTypeModules.CheckDeclarations([new("C", editor, late, "Paint")]), "starts at PostEngineInit", "a plugin module after the freeze must fail");
        One(ShaderTypeModules.CheckDeclarations([new("A", editor, normal)]), "is a Editor module; use Runtime or ClientOnly", "an engine Editor module must fail");
        One(ShaderTypeModules.CheckDeclarations([new("A", Rocks.Build.Descriptors.ModuleType.Developer, normal)]), "is a Developer module",
            "an engine Developer module must fail");
        One(ShaderTypeModules.CheckDeclarations([new("A", Rocks.Build.Descriptors.ModuleType.ServerOnly, normal)]), "is a ServerOnly module",
            "an engine ServerOnly module must fail");
        One(ShaderTypeModules.CheckDeclarations([new("C", Rocks.Build.Descriptors.ModuleType.Developer, normal, "Paint")]), "Runtime, ClientOnly or Editor",
            "a plugin Developer module must fail");

        // 규칙 3: 엔진의 집합은 양쪽이 같다. 셰이더 타입 모듈이 없는 타깃은 보지 않고, 셰이더와 상관없는 모듈은 달라도 된다.
        ShaderTypeModule[] engine = [new("Sky", runtime, normal), new("Water", runtime, normal)];
        static IReadOnlySet<string> Set(params string[] names) => names.ToHashSet(StringComparer.Ordinal);
        NoFailures(ShaderTypeModules.CheckClosures(engine, Set("Sky", "Water", "Tools"),
            [("Game", Set("Sky", "Water", "Core")), ("Engine", Set("Core"))], NativePlatform.Windows));
        One(ShaderTypeModules.CheckClosures(engine, Set("Sky"), [("Game", Set("Sky", "Water"))], NativePlatform.Windows),
            "Water is linked into Game but not into Commandlet", "a shipping shader type module the cooker does not link must fail");
        One(ShaderTypeModules.CheckClosures(engine, Set("Sky", "Water"), [("Game", Set("Sky", "Water")), ("Small", Set("Sky"))], NativePlatform.Windows),
            "Water is linked into Commandlet but not into Small", "a shader type module only the cooker links must fail");

        // 규칙 4: 이 플랫폼을 지원하는 플러그인의 게임용 모듈만 쿠커에 있어야 한다. 플러그인 모듈은 규칙 3의 대상이 아니다.
        ShaderTypeModule wind = new("PaintWind", runtime, normal, "Paint", [NativePlatform.Windows]);
        ShaderTypeModule[] plugins = [.. engine, wind, new("PaintGpu", editor, normal, "Paint")];
        IReadOnlySet<string> both = Set("Sky", "Water");
        One(ShaderTypeModules.CheckClosures(plugins, both, [("Game", both)], NativePlatform.Windows),
            "PaintWind of plugin Paint is not linked into the Commandlet", "a plugin shader type module the cooker does not link must fail");
        NoFailures(ShaderTypeModules.CheckClosures(plugins, both, [("Game", both)], NativePlatform.MacOS));
        NoFailures(ShaderTypeModules.CheckClosures(plugins, Set("Sky", "Water", "PaintWind"), [("Game", both)], NativePlatform.Windows));
    }

    private static bool Throws(Action action)
    {
        try
        {
            action();
        }
        catch (ArgumentException)
        {
            return true;
        }

        return false;
    }

    private static void ReferenceControls()
    {
        using TemporaryDirectory temporary = new();
        IReadOnlyList<CheckFailure> Run() => PolicyChecks.ShaderToolReferences(temporary.Root, BinaryLibraries, BinaryHeaders);

        // 양성 대조: 메인 프로세스는 표·너겟을, 공용 모듈은 표를, 워커 본체와 형식 모듈은 공용 모듈·표·로더·binary 헤더·절대 경로 열기를,
        // Runtime은 OpenSystem을 쓴다.
        temporary.Write("Engine/Source/Developer/ShaderCompiler/ShaderCompiler.Build.cs",
            "PublicDependencies => [\"ShaderCompilerCommon\", \"AssetNugget\", \"ShaderToolTable\"];\n");
        temporary.Write("Engine/Source/Developer/ShaderCompiler/Private/Keys.cpp",
            "#include <ShaderToolTable/ShaderToolTable.h>\n#include <AssetNugget/NuggetKey.h>\n");
        temporary.Write("Engine/Source/Developer/ShaderCompilerCommon/ShaderCompilerCommon.Build.cs", "PublicDependencies => [\"ShaderToolTable\"];\n");
        temporary.Write("Engine/Source/Developer/ShaderCompilerCommon/Private/Format.cpp", "#include <ShaderToolTable/ShaderToolTable.h>\n");
        temporary.Write("Engine/Source/Developer/ShaderWorker/ShaderWorker.Build.cs",
            "PublicDependencies => [\"ShaderCompilerCommon\", \"ShaderToolLoader\", \"ShaderToolTable\"];\n");
        temporary.Write("Engine/Source/Developer/ShaderWorker/Private/Worker.cpp",
            "#include <ShaderCompilerCommon/ShaderFormatDefinition.h>\n#include <ShaderToolLoader/ShaderToolLoader.h>\n" +
            "#include <ShaderToolTable/ShaderToolTable.h>\n// #include <ShaderCompiler/ShaderJobKey.h> in a comment is not code\n");
        temporary.Write("Programs/ShaderCompileWorker/ShaderCompileWorker.Build.cs", "PublicDependencies = [\"ShaderWorker\"];\n");
        temporary.Write("Engine/Source/Developer/ShaderFormatD3D/ShaderFormatD3D.Build.cs",
            "PublicDependencies => [\"ShaderToolLoader\", \"ShaderToolTable\"]; Headers(\"DirectXShaderCompiler\");\n");
        temporary.Write("Engine/Source/Developer/ShaderFormatD3D/Private/Win64/Dxc.cpp",
            "#include <ShaderToolLoader/ShaderToolLoader.h>\n#include <dxc/dxcapi.h>\nvoid F(platform::DynamicLibrary& l) { (void)l.Open(\"C:/x.dll\"); }\n");
        temporary.Write("Engine/Source/Runtime/Probe/Private/Vulkan.cpp",
            "#include <Platform/DynamicLibrary.h>\nvoid G(platform::DynamicLibrary& l) { (void)l.OpenSystem(\"vulkan-1.dll\"); }\n" +
            "// #include <ShaderToolTable/ShaderToolTable.h> and l.Open(path) in a comment are not code\n");
        temporary.Write("Engine/Source/Runtime/Probe/Probe.Build.cs", "// depends on \"ShaderToolTable\" only in a comment\nPublicDependencies => [\"Core\"];\n");
        NoFailures(Run());

        (string File, string Content, string Rule)[] cases =
        [
            ("Engine/Source/Runtime/Probe/Private/Table.cpp", "#include <ShaderToolTable/ShaderToolTable.h>\n", "shader-tool-table"),
            ("Engine/Source/Runtime/Probe/Probe.Build.cs", "PublicDependencies => [\"ShaderToolTable\"];\n", "shader-tool-table"),
            ("Engine/Source/Runtime/Probe/Probe.Build.cs", "Headers(\"DirectXShaderCompiler\");\n", "shader-tool-binary-load"),
            ("Engine/Source/Runtime/Probe/Private/Dxc.cpp", "#include <dxc/dxcapi.h>\n", "shader-tool-binary-load"),
            ("Engine/Source/Runtime/Probe/Private/Open.cpp",
                "#include <Platform/DynamicLibrary.h>\nvoid H(platform::DynamicLibrary& l, const char* p) { (void)l.Open(p); }\n", "shader-tool-binary-load"),
            // 메인 프로세스(ShaderCompiler)는 표는 쓰지만 binary를 열지 않는다.
            ("Engine/Source/Developer/ShaderCompiler/Private/Load.cpp", "#include <ShaderToolLoader/ShaderToolLoader.h>\n", "shader-tool-binary-load"),
            ("Engine/Source/Developer/ShaderCompiler/ShaderCompiler.Build.cs", "PublicDependencies => [\"ShaderToolTable\", \"ShaderToolLoader\"];\n",
                "shader-tool-binary-load"),
            // 이름이 비슷한 폴더는 형식 모듈이 아니다.
            ("Engine/Source/Developer/ShaderFormat/Private/Load.cpp", "#include <ShaderToolLoader/ShaderToolLoader.h>\n", "shader-tool-binary-load"),
            // SH0 도구 스파이크는 SH1e에서 지웠다 — 그 폴더도 이제 허용 위치가 아니다.
            ("Programs/ShaderToolSpike/Private/Dxc.cpp", "#include <dxc/dxcapi.h>\n", "shader-tool-binary-load"),
            // 워커 쪽은 메인 프로세스 전용 모듈(ShaderCompiler)과 에셋 너겟에 닿지 않는다(shader-worker-isolation).
            ("Engine/Source/Developer/ShaderWorker/ShaderWorker.Build.cs", "PublicDependencies => [\"ShaderCompilerCommon\", \"ShaderCompiler\"];\n",
                "shader-worker-isolation"),
            ("Engine/Source/Developer/ShaderWorker/Private/Nugget.cpp", "#include <AssetNugget/NuggetCache.h>\n", "shader-worker-isolation"),
            ("Engine/Source/Developer/ShaderFormatD3D/Private/Key.cpp", "#include <ShaderCompiler/ShaderJobKey.h>\n", "shader-worker-isolation"),
            ("Engine/Source/Developer/ShaderFormatVulkan/ShaderFormatVulkan.Build.cs", "PublicDependencies => [\"AssetNugget\"];\n",
                "shader-worker-isolation"),
            ("Programs/ShaderCompileWorker/ShaderCompileWorker.Build.cs", "PublicDependencies = [\"ShaderWorker\", \"AssetNugget\"];\n",
                "shader-worker-isolation"),
            ("Programs/ShaderCompileWorker/Private/Main.cpp", "#include \"ShaderCompiler/ShaderPreprocessor.h\"\n", "shader-worker-isolation")
        ];
        foreach ((string file, string content, string rule) in cases)
        {
            string? original = File.Exists(temporary.FilePath(file)) ? File.ReadAllText(temporary.FilePath(file)) : null;
            temporary.Write(file, content);
            IReadOnlyList<CheckFailure> failures = Run();
            Verify.That(failures.Count == 1 && failures[0].Rule == rule && failures[0].Path == file,
                $"{file} ({rule}) escaped or over-reported: {string.Join('\n', failures)}");
            if (original is null)
            {
                File.Delete(temporary.FilePath(file));
            }
            else
            {
                temporary.Write(file, original);
            }
        }

        NoFailures(Run());
    }

    private static void ReleaseControls()
    {
        Verify.That(new DefaultTarget().Type == TargetType.Game, "a target without a type must be a Game target (UE TargetRules.Type default)");
        NativeModuleInput[] modules =
        [
            new() { Name = "Game", Kind = NativeModuleKind.Executable, PublicDependencies = ["Engine", "Renderer"] },
            new() { Name = "Engine", PublicDependencies = ["Core"] },
            new() { Name = "Core" },
            new() { Name = "Renderer", PublicDependencies = ["Engine"] },
            new() { Name = "Cooker", PublicDependencies = ["Engine"] },
            new() { Name = "D3D12Graphics", SystemLibraries = ["d3d12", "d3dcompiler"] },
            new() { Name = "Dxc", PrebuiltLibraries = ["lib/dxcompiler.lib"] },
            new() { Name = "OpenGLGraphics", SystemLibraries = ["opengl32"] }
        ];
        var developer = new HashSet<string>(["Cooker"], StringComparer.Ordinal);
        IReadOnlyList<ReleaseViolation> Analyze(string[] selected, NativePlatform platform) =>
            ReleaseExclusion.Analyze(modules, developer, [("Game", selected)], platform);

        // 양성 대조: Runtime 모듈만 닿는 Game 타깃.
        Verify.Equal(0, Analyze(["Game"], NativePlatform.Windows).Count, "clean Release target rejected");

        // Developer 모듈 도달.
        IReadOnlyList<ReleaseViolation> reached = Analyze(["Game", "Cooker"], NativePlatform.Android);
        Verify.That(reached.Count == 1 && reached[0].Rule == "release-developer-module" && reached[0].Module == "Cooker",
            "Developer module reached by a Release target escaped: " + string.Join('\n', reached));
        // 실행 중 적재 관계(DynamicModules)로만 닿아도 Monolithic 실행 파일에 링크되므로 같은 위반이다(Docs/Design/ModuleLoader 3.8절).
        NativeModuleInput[] dynamicModules = [.. modules.Select(module => module.Name == "Engine" ? module with { DynamicModules = ["Cooker"] } : module)];
        IReadOnlyList<ReleaseViolation> loaded = ReleaseExclusion.Analyze(dynamicModules, developer, [("Game", ["Game"])], NativePlatform.Windows);
        Verify.That(loaded.Count == 1 && loaded[0].Rule == "release-developer-module" && loaded[0].Module == "Cooker",
            "Developer module loaded at run time by a Release target escaped: " + string.Join('\n', loaded));

        // 셰이더 컴파일러 링크(시스템 라이브러리·prebuilt).
        IReadOnlyList<ReleaseViolation> compilers = Analyze(["Game", "D3D12Graphics", "Dxc"], NativePlatform.MacOS);
        Verify.That(compilers.Count == 2 && compilers.All(violation => violation.Rule == "release-shader-compiler") &&
            compilers.Any(violation => violation.Item == "d3dcompiler") && compilers.Any(violation => violation.Item == "dxcompiler"),
            "shader compiler link escaped: " + string.Join('\n', compilers));

        // Windows Release 대상의 OpenGLGraphics 링크. Android는 GLES backend로 링크한다.
        IReadOnlyList<ReleaseViolation> opengl = Analyze(["Game", "OpenGLGraphics"], NativePlatform.Windows);
        Verify.That(opengl.Count == 1 && opengl[0].Rule == "release-windows-opengl", "Windows OpenGL link escaped: " + string.Join('\n', opengl));
        Verify.Equal(0, Analyze(["Game", "OpenGLGraphics"], NativePlatform.Android).Count, "Android OpenGL ES link rejected");

        // 알려진 예외는 실패가 아니라 알림이고, 맞는 위반이 없는 예외는 실패다(SH2 뒤 지우게 한다).
        ReleaseException known = new("release-shader-compiler", NativePlatform.MacOS, "D3D12Graphics", "d3dcompiler", "SH2", "fixture");
        ReleaseExclusionResult applied = ReleaseExclusion.Apply(compilers, [known]);
        Verify.That(applied.Failures.Count == 1 && applied.Failures[0].Rule == "release-shader-compiler" && applied.Notices.Count == 1 &&
            applied.Notices[0].Contains("until SH2", StringComparison.Ordinal), "known exception handling: " + string.Join('\n', applied.Failures));
        ReleaseExclusionResult stale = ReleaseExclusion.Apply([], [known]);
        Verify.That(stale.Failures.Count == 1 && stale.Failures[0].Rule == "release-exception-stale", "stale exception escaped");

        // Developer 판정은 경로가 아니라 모듈 종류 칸이다(Docs/Design/BuildTargets 3.9절 BD38). 플러그인 경로의 Developer 모듈은
        // Source/Developer가 없어도 잡히고(음성 대조: 예전 경로 판정이 놓치던 모양), 종류가 Runtime이면 Source/Developer 경로라도 아니다.
        NativeModuleInput importer = new()
        {
            Name = "Importer",
            Type = Rocks.Build.Descriptors.ModuleType.Developer,
            ModuleDirectory = "Engine/Plugins/Importers/Importer/Source/Importer"
        };
        NativeModuleInput[] typed = [.. modules, importer];
        IReadOnlySet<string> typedDeveloper = ReleaseExclusion.DeveloperModules(typed);
        Verify.That(typedDeveloper.SetEquals(["Importer"]), "Developer modules by type: " + string.Join(',', typedDeveloper));
        IReadOnlyList<ReleaseViolation> plugin = ReleaseExclusion.Analyze(typed, typedDeveloper, [("Game", ["Game", "Importer"])], NativePlatform.Windows);
        Verify.That(plugin.Count == 1 && plugin[0].Rule == "release-developer-module" && plugin[0].Module == "Importer",
            "plugin Developer module reached by a Release target escaped: " + string.Join('\n', plugin));

        // UncookedOnly 모듈(플러그인의 머티리얼 노드 등)도 출시 실행 파일에 들어가지 않는다(3.3절 개정 63).
        NativeModuleInput[] uncooked = [.. modules, importer with { Type = Rocks.Build.Descriptors.ModuleType.UncookedOnly }];
        IReadOnlyList<ReleaseViolation> nodes = ReleaseExclusion.Analyze(uncooked, ReleaseExclusion.DeveloperModules(uncooked),
            [("Game", ["Game", "Importer"])], NativePlatform.Windows);
        Verify.That(nodes.Count == 1 && nodes[0].Rule == "release-developer-module" && nodes[0].Module == "Importer",
            "plugin UncookedOnly module reached by a Release target escaped: " + string.Join('\n', nodes));

        // 종류 칸과 Group 폴더가 다르면(Configure 재정의가 종류를 잃음) module-type-group이다. 플러그인 경로는 기술자가 정하므로 보지 않는다.
        var directories = new Dictionary<string, string>(StringComparer.Ordinal) { ["Cooker"] = "Engine/Source/Developer/Cooker" };
        IReadOnlyList<CheckFailure> mismatches = ReleaseExclusion.GroupMismatches(typed, directories);
        Verify.That(mismatches.Count == 1 && mismatches[0].Rule == "module-type-group" && mismatches[0].Path == "module Cooker",
            "type and group mismatch escaped: " + string.Join('\n', mismatches));
        NoFailures(ReleaseExclusion.GroupMismatches([.. typed.Where(module => module.Name != "Cooker"),
            new() { Name = "Cooker", Type = Rocks.Build.Descriptors.ModuleType.Developer }], directories));

        // Runtime 폴더의 모듈은 규칙이 ServerOnly·ClientOnly로 좁힐 수 있다(Docs/Design/BuildTargets 3.3절 BS2b). Developer 폴더는 그대로 Developer다.
        var runtimeDirectories = new Dictionary<string, string>(StringComparer.Ordinal)
        {
            ["Net"] = "Engine/Source/Runtime/Net",
            ["Hud"] = "Engine/Source/Runtime/Hud",
            ["Probe"] = "Engine/Source/Developer/Probe"
        };
        NoFailures(ReleaseExclusion.GroupMismatches(
        [
            new() { Name = "Net", Type = Rocks.Build.Descriptors.ModuleType.ServerOnly },
            new() { Name = "Hud", Type = Rocks.Build.Descriptors.ModuleType.ClientOnly }
        ], runtimeDirectories));
        IReadOnlyList<CheckFailure> narrowed = ReleaseExclusion.GroupMismatches(
            [new() { Name = "Probe", Type = Rocks.Build.Descriptors.ModuleType.ServerOnly }], runtimeDirectories);
        Verify.That(narrowed.Count == 1 && narrowed[0].Rule == "module-type-group", "a ServerOnly module in a Developer folder escaped");

        // 평가 대상은 출시 타깃(Game·Client·Server)이고 그 종류가 빌드되는 플랫폼뿐이다(BD20 — Server는 Windows만, Editor·Program 제외).
        Verify.That(ReleaseExclusion.Evaluates(TargetType.Client, NativePlatform.Android) && ReleaseExclusion.Evaluates(TargetType.Server, NativePlatform.Windows) &&
            ReleaseExclusion.Evaluates(TargetType.Game, NativePlatform.Windows) && !ReleaseExclusion.Evaluates(TargetType.Server, NativePlatform.MacOS) && !ReleaseExclusion.Evaluates(TargetType.Server, NativePlatform.Android) &&
            !ReleaseExclusion.Evaluates(TargetType.Editor, NativePlatform.Windows) && !ReleaseExclusion.Evaluates(TargetType.Program, NativePlatform.Windows),
            "Release exclusion target filter");

        // Release 출시 타깃이 Editor 모듈에 닿으면 release-editor-module이다(BD20).
        NativeModuleInput[] withEditor = [.. modules.Where(module => module.Name != "Game"),
            modules.Single(module => module.Name == "Game") with { PrivateDependencies = ["Strata"] },
            new() { Name = "Strata", Type = Rocks.Build.Descriptors.ModuleType.Editor }];
        IReadOnlyList<ReleaseViolation> editor = ReleaseExclusion.Analyze(withEditor, ReleaseExclusion.DeveloperModules(withEditor), [("Game", ["Game"])],
            NativePlatform.Windows);
        Verify.That(editor.Any(violation => violation.Rule == "release-editor-module" && violation.Module == "Strata"),
            "an Editor module reached by a Release target escaped: " + string.Join('\n', editor));
    }

    private static void NoFailures(IReadOnlyList<CheckFailure> failures) => Verify.That(failures.Count == 0, string.Join('\n', failures));

    private sealed class DefaultTarget : TargetRules
    {
        public override string Name => "Fixture";

        public override IReadOnlyList<string> Modules => ["Game"];
    }
}
