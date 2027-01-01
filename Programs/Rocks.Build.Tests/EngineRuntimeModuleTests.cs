using System.Reflection;
using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

/// <summary>
/// 설치 SDK가 싣는 엔진 런타임 모듈(Docs/Design/BuildTargets 3.14절 BD54)을 본다.
/// <list type="bullet">
/// <item>타깃의 모듈 목록 펼치기: 두 런타임 폴더, 종류, SdkExclusionReason, 시험 전용 모듈.</item>
/// <item>감싼 타깃이 TargetRules의 재정의할 수 있는 속성을 모두 넘긴다.</item>
/// <item>BuildAllRuntimeModules를 켤 수 없는 타깃의 거부.</item>
/// <item>출시 실행 파일용 검사: 라이브러리만 짓는 타깃은 건너뛰고, 게임은 받는다.</item>
/// </list>
/// </summary>
internal static class EngineRuntimeModuleTests
{
    private static readonly NativeModuleInput[] Modules =
    [
        Module("World", "Engine/Source/Runtime/World", ModuleType.Runtime), Module("Core", "Core/Source/Runtime/Core", ModuleType.Runtime),
        Module("Window", @"Engine\Source\Runtime\Window", ModuleType.ClientOnly), Module("Host", "Engine/Source/Runtime/Host/", ModuleType.ServerOnly),
        Module("Cooker", "Engine/Source/Developer/Cooker", ModuleType.Developer), Module("Zlib", "Core/Source/ThirdParty/Zlib", ModuleType.Runtime),
        Module("Probe", "Core/Source/Runtime/Probe", ModuleType.Runtime) with { TestOnly = true },
        Module("Browser", "Engine/Source/Runtime/Browser", ModuleType.ClientOnly) with { SdkExclusionReason = "big files" },
        Module("Unplaced", null, ModuleType.Runtime), Module("RuntimeTools", "Engine/Source/RuntimeTools/RuntimeTools", ModuleType.Runtime),
        Module("Game", "Programs/Game", ModuleType.Runtime) with { Kind = NativeModuleKind.Executable }
    ];

    public static void Run(Action<string> pass)
    {
        CheckLists();
        pass("engine runtime modules: a target that builds them all gets every fitting module of the two runtime folders");
        CheckForwarding();
        pass("engine runtime modules: a target with a replaced module list keeps every other target property");
        CheckRejectedTargets();
        pass("engine runtime modules: executables, other target types, plugins, companions and game projects are rejected");
        CheckDeclarations();
        pass("engine runtime modules: SdkExclusionReason survives an overridden Configure and depends on the build context");
        CheckShippingRules();
        pass("engine runtime modules: library targets skip the shipping executable checks and games do not");
    }

    private static void CheckLists()
    {
        void Expect(TargetType type, string[] listed, params string[] expected)
        {
            TargetRules target = RuleLoader.WithRuntimeModules(new Probe(type) { All = true, Selected = listed }, Modules);
            Check(target.Modules.SequenceEqual(expected), $"{type}: {string.Join(", ", target.Modules)}");
        }

        Expect(TargetType.Game, [], "Core", "Host", "Window", "World");
        Expect(TargetType.Server, [], "Core", "Host", "World");
        // 규칙이 적은 모듈이 먼저이고(첫 항목이 주 모듈이다) 두 번 나오지 않는다.
        Expect(TargetType.Game, ["World", "Zlib"], "World", "Zlib", "Core", "Host", "Window");
        // 새 모듈은 폴더에 있기만 하면 들어간다.
        TargetRules grown = RuleLoader.WithRuntimeModules(new Probe(TargetType.Server) { All = true },
            [.. Modules, Module("Added", "Engine/Source/Runtime/Added", ModuleType.Runtime)]);
        Check(grown.Modules.Contains("Added"), "a new runtime module joins the target");
        var plain = new Probe(TargetType.Game) { Selected = ["World"] };
        Check(ReferenceEquals(RuleLoader.WithRuntimeModules(plain, Modules), plain), "a target without the property keeps its own list");
        string[] Names(TargetType type) => [.. EngineRuntimeModules.ExcludedFrom(new(type), Modules).Select(module => module.Name)];
        Check(Names(TargetType.Game).SequenceEqual(["Browser"]) && Names(TargetType.Server).Length == 0, "excluded modules that fit the target");
    }

    // 감싼 타깃이 속성을 빠뜨리면 기본값으로 조용히 바뀐다. TargetRules에 속성을 더한 사람이 이 시험에서 안다.
    private static void CheckForwarding()
    {
        Type wrapped = RuleLoader.WithRuntimeModules(new Probe(TargetType.Game) { All = true }, Modules).GetType();
        string[] missing = [.. typeof(TargetRules).GetProperties().Where(property => property.GetMethod is { IsVirtual: true, IsFinal: false })
            .Where(property => wrapped.GetProperty(property.Name, BindingFlags.Public | BindingFlags.Instance | BindingFlags.DeclaredOnly) is null)
            .Select(property => property.Name)];
        Check(missing.Length == 0, $"{wrapped.Name} does not forward TargetRules properties: {string.Join(", ", missing)}");
        TargetRules target = RuleLoader.WithRuntimeModules(new Probe(TargetType.Server) { All = true, Headers = true }, Modules);
        Check(target.BuildAllRuntimeModules && target.CheckPublicHeaders && target.Type == TargetType.Server && target.Name == "Probe" &&
            target.ScriptPolicies.LibrariesOnly && target.RuleType == typeof(Probe), "the wrapped target returns the values of the rule");
    }

    private static void CheckRejectedTargets()
    {
        void Rejects(Probe target, string expected)
        {
            string? error = Error(() => RuleLoader.ValidateTargetProperties(target)) ?? Error(() => RuleLoader.WithRuntimeModules(target, Modules));
            Check(error is not null && error.Contains(expected, StringComparison.Ordinal), $"expected '{expected}', got: {error ?? "accepted"}");
        }

        const string kinds = "is for Monolithic Game and Server targets";
        Rejects(new(TargetType.Program) { All = true }, kinds);
        Rejects(new(TargetType.Editor) { All = true }, kinds);
        Rejects(new(TargetType.Client) { All = true }, kinds);
        Rejects(new(TargetType.Game) { All = true, Link = NativeLinkType.Modular }, kinds);
        Rejects(new(TargetType.Game) { All = true, Enabled = [new("Foliage", true)] }, kinds);
        Rejects(new(TargetType.Game) { All = true, Companions = ["Other"] }, kinds);
        Rejects(new(TargetType.Game) { All = true, Selected = ["Game"] }, "selects the executable module 'Game'");
        // 켜지 않은 플러그인까지 짓는 것은 설치 SDK로 내보내는 타깃뿐이다(BD56).
        foreach (TargetType type in Enum.GetValues<TargetType>().Where(type => type != TargetType.Editor))
        {
            Rejects(new(type) { Carry = true }, "CarryAllEnginePlugins is for the targets that the installed SDK exports");
        }

        RuleLoader.ValidateTargetProperties(new Probe(TargetType.Editor) { Carry = true });
        RuleLoader.ValidateTargetProperties(new Probe(TargetType.Server) { All = true, Carry = true });
        string? project = Error(() => RuleLoader.WithRuntimeModules(new Probe(TargetType.Game) { All = true }, [Module("Sample", "Source/Sample", ModuleType.Runtime)]));
        Check(project is not null && project.Contains("no engine runtime modules", StringComparison.Ordinal), "a game project target: " + (project ?? "accepted"));
    }

    private static void CheckDeclarations()
    {
        BuildContext Context(NativePlatform platform) => new(Path.GetTempPath(), Path.GetTempPath(), platform, NativeArchitecture.X64, NativeConfiguration.Debug);
        Check(new Rule("not here", null).Evaluate(Context(NativePlatform.Windows)).SdkExclusionReason == "not here" &&
            new Rule("not here", null).Evaluate(Context(NativePlatform.MacOS)).SdkExclusionReason is null, "the reason depends on the context");
        Check(Error(() => new Rule(null, "direct").Evaluate(Context(NativePlatform.Windows))) is { } direct &&
            direct.Contains("sets NativeModuleInput.SdkExclusionReason", StringComparison.Ordinal), "a rule that sets the input directly was accepted");
        Check(Error(() => new Rule(" ", null).Evaluate(Context(NativePlatform.Windows))) is { } empty && empty.Contains("empty SdkExclusionReason", StringComparison.Ordinal),
            "an empty reason was accepted");
    }

    private static void CheckShippingRules()
    {
        NativeModuleInput compiler = Module("SparksCompiler", "Engine/Source/Runtime/SparksCompiler", ModuleType.Runtime);
        NativeModuleInput preview = Module(ReleaseModuleRules.OpenGLModule, "Engine/Source/Runtime/OpenGLGraphics", ModuleType.ClientOnly);
        NativeModuleInput game = Module("Game", null, ModuleType.Runtime) with { Kind = NativeModuleKind.Executable, PrivateDependencies = [compiler.Name, preview.Name] };
        NativeModuleInput[] modules = [game, compiler, preview];
        foreach (TargetType type in new[] { TargetType.Game, TargetType.Server })
        {
            string? Policies(bool all, NativeConfiguration configuration) =>
                Error(() => new Probe(type) { All = all }.ScriptPolicies.ValidateReach(new(type), configuration, modules, ["Game"]));
            Check(Policies(true, NativeConfiguration.Release) is null && Policies(false, NativeConfiguration.Debug) is null &&
                Policies(false, NativeConfiguration.Release) is { } script && script.Contains("SparksCompiler is excluded", StringComparison.Ordinal),
                $"{type}: the Sparks compiler in a Release game");
            string? Preview(NativePlatform platform, NativeConfiguration configuration) =>
                Error(() => ReleaseModuleRules.ValidateReach(new(type), configuration, platform, modules, ["Game"]));
            Check(Preview(NativePlatform.Windows, NativeConfiguration.Release) is { } opengl && opengl.Contains("development preview", StringComparison.Ordinal) &&
                Preview(NativePlatform.Windows, NativeConfiguration.Development) is null && Preview(NativePlatform.Android, NativeConfiguration.Release) is null,
                $"{type}: the OpenGL preview in a Windows Release game");
        }

        Check(Error(() => ReleaseModuleRules.ValidateReach(new(TargetType.Program), NativeConfiguration.Release, NativePlatform.Windows, modules, ["Game"])) is null,
            "Program targets may link the preview");
        Check(Error(() => ReleaseModuleRules.ValidateReach(new(TargetType.Game), NativeConfiguration.Release, NativePlatform.Windows, modules, [compiler.Name])) is null,
            "an unreached preview module was rejected");
    }

    private static NativeModuleInput Module(string name, string? directory, ModuleType type) =>
        new() { Name = name, Sources = [], ModuleDirectory = directory, Type = type };

    private static string? Error(Action action)
    {
        try
        {
            action();
            return null;
        }
        catch (ArgumentException error)
        {
            return error.Message;
        }
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }

    // Windows에서만 빼는 규칙이다. direct면 입력의 칸을 직접 채운다.
    private sealed class Rule(string? reason, string? direct) : ModuleRules
    {
        protected override string? SdkExclusionReason(BuildContext context) => context.Platform == NativePlatform.Windows ? reason : null;

        public override NativeModuleInput Configure(BuildContext context) => new() { Name = "Rule", Sources = [], SdkExclusionReason = direct };
    }

    private sealed class Probe(TargetType type) : TargetRules
    {
        public bool All { get; init; }

        public bool Carry { get; init; }

        public bool Headers { get; init; }

        public string[] Selected { get; init; } = [];

        public NativeLinkType Link { get; init; } = NativeLinkType.Monolithic;

        public PluginReference[] Enabled { get; init; } = [];

        public string[] Companions { get; init; } = [];

        public override string Name => "Probe";

        public override TargetType Type => type;

        public override IReadOnlyList<string> Modules => Selected;

        public override NativeLinkType LinkType => Link;

        public override IReadOnlyList<PluginReference> Plugins => Enabled;

        public override IReadOnlyList<string> CompanionTargets => Companions;

        public override bool CheckPublicHeaders => Headers;

        public override bool BuildAllRuntimeModules => All;

        public override bool CarryAllEnginePlugins => Carry;
    }
}
