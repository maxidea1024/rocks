using Rocks.Build.Cli;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;

namespace Rocks.Build.IntegrationTests;

/// <summary>
/// 설치 SDK의 엔진 플러그인 시험이다(Docs/Design/BuildTargets 3.14절 BS14c). 도구 모음 없이 본다.
/// <list type="bullet">
/// <item>내보내기: 변형이 싣고 뺄 플러그인 모듈, 스크립트 스키마를 나눠 싣기, 엔진 데이터와 타입 id 파일, manifest 목록의 검사, 내보낼 수 없는 타깃.</item>
/// <item>게임 빌드: 켠 플러그인만 링크, 끈 플러그인, 기본 활성, Editor 타깃, 뺀 모듈의 까닭, 낡은 SDK, 플러그인을 싣지 않은 SDK.</item>
/// </list>
/// </summary>
internal static class GameEnginePluginTests
{
    // 시험 플러그인이다. Foliage와 Tools는 기본으로 켜지고, Wind는 꺼져 있으며 Foliage에 의존한다. Vendor는 SDK에 실을 수 없다.
    private static readonly (string Name, string Text)[] Plugins =
    [
        ("Foliage", """
            "enabledByDefault": true, "modules": [ { "name": "Foliage", "type": "Runtime", "loadingPhase": "PostDefault" } ]
            """),
        ("Wind", """
            "modules": [ { "name": "Wind", "type": "Runtime" }, { "name": "WindServer", "type": "ServerOnly" }, { "name": "WindView", "type": "ClientOnly" },
                { "name": "WindGraph", "type": "Runtime", "requiresEditorData": true }, { "name": "WindTools", "type": "Developer", "requiresEditorData": true } ],
            "plugins": [ { "name": "Foliage", "enabled": true } ]
            """),
        ("Tools", """
            "enabledByDefault": true, "modules": [ { "name": "Importer", "type": "Developer" }, { "name": "ToolPanel", "type": "Editor" } ]
            """),
        ("Vendor", """
            "modules": [ { "name": "Vendor", "type": "Runtime" } ]
            """),
        ("Phone", """
            "platforms": ["Android"], "modules": [ { "name": "Phone", "type": "Runtime" } ]
            """)
    ];

    private const string VendorReason = "it needs vendor.dll next to the executable";

    private static readonly NativeToolchain Toolchain = new() { Platform = NativePlatform.Windows, CompilerPath = "clang", ArchiverPath = "ar", Identity = "test" };

    public static async Task RunAsync(string root)
    {
        string repository = Path.Combine(root, "repository");
        string sdk = Path.Combine(root, "sdk");
        foreach (string folder in new[] { repository, sdk })
        {
            foreach ((string name, string text) in Plugins)
            {
                Write(folder, $"Engine/Plugins/Runtime/{name}/{name}.rocksplugin",
                    $"{{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", \"friendlyName\": \"{name}\", {text} }}");
            }
        }

        Contents(repository);
        Schemas(repository, Path.Combine(root, "stage"));
        EngineData(repository, Path.Combine(root, "stage-data"));
        ManifestList();
        await Games(root, sdk);
        Console.WriteLine("PASS installed SDK engine plugins: export contents, script schemas, manifest list, enabled and disabled plugins in games");
    }

    private static NativeModuleInput Module(string name, ModuleType type, params string[] dependencies) => new()
    {
        Name = name,
        Sources = [],
        Type = type,
        ModuleDirectory = $"Engine/Source/Runtime/{name}",
        PublicDependencies = dependencies
    };

    private static NativeModuleInput PluginModule(string plugin, string name, params string[] dependencies) =>
        Module(name, ModuleType.Runtime, dependencies) with { ModuleDirectory = $"Engine/Plugins/Runtime/{plugin}/Source/{name}" };

    // beside는 Foliage 모듈이 실행 파일 옆에 두는 파일이다.
    private static NativeModuleInput[] Rules(params string[] beside) =>
    [
        Module("Core", ModuleType.Runtime), PluginModule("Foliage", "Foliage", "Core") with { RedistributableFiles = beside },
        PluginModule("Wind", "Wind", "Foliage"),
        PluginModule("Wind", "WindServer", "Wind"), PluginModule("Wind", "WindView", "Wind"), PluginModule("Wind", "WindGraph", "Wind"),
        PluginModule("Wind", "WindTools", "WindGraph"), PluginModule("Tools", "Importer", "Core"), PluginModule("Tools", "ToolPanel", "Importer"),
        PluginModule("Vendor", "Vendor", "Core") with { SdkExclusionReason = VendorReason }, PluginModule("Phone", "Phone", "Core")
    ];

    private static (DescriptorModuleSet Set, SdkContents Contents) Export(string repository, TargetRules target, NativeModuleInput[]? modules = null)
    {
        NativeModuleInput[] rules = modules ?? Rules();
        IReadOnlyList<PluginDescriptor> plugins = PluginCatalog.Discover([Path.Combine(repository, "Engine", "Plugins")]);
        DescriptorModuleSet set = EngineTargetPlugins.Resolve(target, rules, plugins, repository, NativePlatform.Windows, NativeConfiguration.Debug);
        IReadOnlyList<NativeModuleInput> planned = set.Apply(rules, target.Modules);
        return (set, InstalledSdk.Contents(target, set, rules, planned, [.. target.Modules, .. set.IncludedPluginModules]));
    }

    private static string Describe(SdkPlugin[]? plugins) => plugins is null ? "none" : string.Join("; ", plugins.Select(plugin =>
        $"{plugin.Name}: {string.Join(' ', plugin.Modules)}{string.Concat(plugin.Excluded.Select(module => $" -{module.Name}"))}"));

    private static void Contents(string repository)
    {
        void Expect(TargetRules target, string expected)
        {
            (DescriptorModuleSet set, SdkContents contents) = Export(repository, target);
            Require(Describe(contents.EnginePlugins) == expected, $"{target.Type} variant plugins: {Describe(contents.EnginePlugins)}");
            string[] listed = [.. contents.EnginePlugins!.SelectMany(plugin => plugin.Modules)];
            string[] carried = [.. contents.Modules.Where(module => module.Plugin is not null).Select(module => module.Name)];
            Require(listed.Order(StringComparer.Ordinal).SequenceEqual(carried.Order(StringComparer.Ordinal)),
                $"{target.Type}: the listed modules are the plugin modules of the build: {string.Join(", ", carried)}");
            Require(target.Type == TargetType.Editor || set.EnabledPlugins.Count == 0, $"{target.Type}: carrying plugins enables none");
            Require(contents.EnginePlugins!.SelectMany(plugin => plugin.Excluded).Single().Reason == VendorReason, "the reason of an excluded plugin module");
        }

        // Game과 Server 변형에는 구성이 Debug여도 Developer 모듈이 없다. Editor 변형에는 SDK에서 뺀 것 말고는 모두 있다.
        Expect(new Target(TargetType.Game), "Foliage: Foliage; Phone: ; Tools: ; Vendor:  -Vendor; Wind: Wind WindServer WindView");
        Expect(new Target(TargetType.Server), "Foliage: Foliage; Phone: ; Tools: ; Vendor:  -Vendor; Wind: Wind WindServer");
        Expect(new Target(TargetType.Editor) { All = false, Defaults = true },
            "Foliage: Foliage; Phone: ; Tools: Importer ToolPanel; Vendor:  -Vendor; Wind: Wind WindGraph WindServer WindTools WindView");
        Require(Export(repository, new Target(TargetType.Game) { All = false, Carry = false }).Contents.EnginePlugins is null,
            "a target that does not carry engine plugins has no list");

        string enabled = Failure(() => Export(repository, new Target(TargetType.Game) { All = false, Carry = false, Enabled = [new("Wind", true)] }));
        Require(enabled.Contains("the export target enables Foliage, Wind.", StringComparison.Ordinal), "an export target that enables plugins: " + enabled);
        string editor = Failure(() => Export(repository, new Target(TargetType.Editor) { All = false, Carry = false }));
        Require(editor.Contains("must set CarryAllEnginePlugins", StringComparison.Ordinal), "an Editor variant target without the property: " + editor);
        foreach ((TargetType type, bool fails) in new[] { (TargetType.Game, true), (TargetType.Editor, false) })
        {
            // Editor 변형은 빌드 출력의 bin을 그대로 실으므로 실행 파일 옆의 파일도 나른다.
            bool failed = false;
            try
            {
                Export(repository, new Target(type) { All = type == TargetType.Game }, Rules("vendor.dll"));
            }
            catch (NotSupportedException error) when (error.Message.Contains("'Foliage' puts 1 files next to the executable", StringComparison.Ordinal))
            {
                failed = true;
            }

            Require(failed == fails, $"{type} variant with a module that needs a file next to the executable");
        }

        string excluded = Failure(() => Export(repository, new Target(TargetType.Editor) { All = false, Enabled = [new("Vendor", true)] }));
        Require(excluded.StartsWith("Module Vendor of plugin Vendor declares SdkExclusionReason, but target Export enables the plugin", StringComparison.Ordinal),
            "a target that enables an excluded plugin: " + excluded);
    }

    // 플러그인 모듈의 스키마는 엔진 모듈과 다른 폴더에 실리고 목록에 적힌다.
    private static void Schemas(string repository, string stage)
    {
        Write(repository, "Engine/Source/Runtime/Core/Core.sparkbind.json5", "{}");
        Write(repository, "Engine/Plugins/Runtime/Wind/Source/WindServer/WindServer.sparkbind.json5", "{}");
        string manifest = Write(repository, "Engine/Plugins/Runtime/Wind/Source/Wind/Wind.rocksids.json", "{}");
        string descriptor = Write(repository, "out/Metadata/Wind.rocksmeta.json", "{}");
        Write(repository, "out/Metadata/Wind.sparkbind.json", "{}");
        (_, SdkContents contents) = Export(repository, new Target(TargetType.Server));
        SdkServerVariant server = InstalledSdk.StageServerVariant(repository, stage, "EngineServer", contents, [new("Wind", manifest, [], "", "", "", descriptor)], new NativeBuildResult
        {
            Succeeded = true,
            ExecutedActions = 0,
            SkippedActions = 0,
            ModuleOutputs = new Dictionary<string, string>(),
            Actions = [],
            CompilationDatabasePath = ""
        });
        Require(server.EnginePlugins!.Single(plugin => plugin.Name == "Wind").Schemas.SequenceEqual(
                ["Server/Sparks/Plugins/Wind.sparkbind.json", "Server/Sparks/Plugins/WindServer.sparkbind.json5"]) &&
            server.EnginePlugins!.Single(plugin => plugin.Name == "Foliage").Schemas.Length == 0, "the schema files of a carried plugin");
        string[] staged = [.. Directory.GetFiles(Path.Combine(stage, "Server", "Sparks"), "*", SearchOption.AllDirectories)
            .Select(file => Path.GetRelativePath(stage, file).Replace('\\', '/')).Order(StringComparer.Ordinal)];
        Require(staged.SequenceEqual(["Server/Sparks/Plugins/Wind.sparkbind.json", "Server/Sparks/Plugins/WindServer.sparkbind.json5",
                "Server/Sparks/Schema/Core.sparkbind.json5"]),
            "staged schema files: " + string.Join(", ", staged));
    }

    // 짓지 않은 모듈까지 모든 플러그인의 기술자, 데이터 폴더, 타입 id 파일을 싣는다(BD60).
    private static void EngineData(string repository, string stage)
    {
        string[] expected =
        [
            "Engine/Config/Engine.json5", "Engine/Content/Logo.svg", "Engine/Shaders/Shared/Common.hlsl",
            .. EngineThirdPartyShaderSources.Directories.Select(directory => $"Engine/{directory}/Upscaler.hlsl"),
            "Engine/Plugins/Runtime/Wind/Content/Leaf.asset", "Engine/Plugins/Runtime/Wind/Config/Wind.json5", "Engine/Plugins/Runtime/Wind/Shaders/Wind.hlsl",
            "Engine/Plugins/Runtime/Wind/Source/WindGraph/WindGraph.rocksids.json", "Engine/Plugins/Runtime/Vendor/Source/Vendor/Vendor.rocksids.json"
        ];
        foreach (string file in expected)
        {
            Write(repository, file, file);
        }

        Write(repository, "Engine/Plugins/Runtime/Wind/Source/WindGraph/Private/WindGraph.cpp", "");
        string[] libraries = InstalledSdk.StageEngineData(repository, stage);
        string[] staged = [.. Directory.GetFiles(stage, "*", SearchOption.AllDirectories).Select(file => Path.GetRelativePath(stage, file).Replace('\\', '/'))];
        // Wind.rocksids.json은 앞의 스키마 시험이 만들었다.
        string[] all = [.. expected, "Engine/Plugins/Runtime/Wind/Source/Wind/Wind.rocksids.json", .. Plugins.Select(plugin => $"Engine/Plugins/Runtime/{plugin.Name}/{plugin.Name}.rocksplugin")];
        Require(staged.Order(StringComparer.Ordinal).SequenceEqual(all.Order(StringComparer.Ordinal)), "engine data of the SDK: " + string.Join(", ", staged.Except(all)
            .Concat(all.Except(staged))));
        Require(libraries.SequenceEqual(["FidelityFX", "FidelityFXFrameGeneration"]), "third-party libraries in the engine data: " + string.Join(", ", libraries));
    }

    private static SdkModule Shipped(string name, params string[] dependencies) => new(name, [], [], dependencies, [], [], [], [], null, null, false, false, false, null, [],
        name == "Foliage" ? "PostDefault" : "Default", false, false, "Runtime");

    private static void ManifestList()
    {
        SdkModule[] modules = [Shipped("Core"), Shipped("Wind"), Shipped("Foliage")];
        var files = new HashSet<string>(StringComparer.Ordinal) { "Configurations/Debug/Sparks/Plugins/Wind.sparkbind.json" };
        var wind = new SdkPlugin("Wind", ["Wind"], [.. files], [new("WindVendor", "why")]);
        var foliage = new SdkPlugin("Foliage", ["Foliage"], [], []);
        InstalledSdk.VerifyEnginePlugins(null, modules, files, "test");
        InstalledSdk.VerifyEnginePlugins([foliage, wind], modules, files, "test");
        SdkPlugin[][] broken =
        [
            [foliage, foliage with { Modules = [] }], [foliage with { Name = "" }], [foliage with { Modules = ["Missing"] }], [foliage with { Modules = null! }],
            [foliage with { Excluded = null! }], [foliage with { Schemas = null! }], [foliage, wind with { Modules = ["Foliage"] }],
            [foliage with { Schemas = ["Configurations/Debug/other.json"] }], [wind with { Excluded = [new("WindVendor", "")] }],
            [wind with { Excluded = [new("Foliage", "carried as well")] }], [wind, foliage with { Excluded = [new("WindVendor", "twice")] }]
        ];
        for (int index = 0; index < broken.Length; ++index)
        {
            try
            {
                InstalledSdk.VerifyEnginePlugins(broken[index], modules, files, "test");
            }
            catch (InvalidDataException error) when (error.Message.StartsWith("test has an incomplete, duplicate or unverified engine plugin", StringComparison.Ordinal))
            {
                continue;
            }

            throw new InvalidOperationException($"broken engine plugin list {index} was accepted");
        }
    }

    private static async Task Games(string root, string sdk)
    {
        SdkConfiguration Shipping(string prefix, params string[] server)
        {
            string schema = $"Configurations/Debug/{prefix}Sparks/Plugins/";
            SdkPlugin[] plugins =
            [
                new("Foliage", ["Foliage"], [schema + "Foliage.sparkbind.json"], []), new("Phone", [], [], []), new("Tools", [], [], []),
                new("Vendor", [], [], [new("Vendor", VendorReason)]),
                new("Wind", ["Wind", .. server], [schema + "Wind.sparkbind.json", schema + "Wind.sparkbind.json5"], [])
            ];
            SdkModule[] modules = [Shipped("Core"), Shipped("Foliage", "Core"), Shipped("Wind", "Foliage"), .. server.Select(name => Shipped(name, "Wind"))];
            return new(modules, [], null, new SdkServerVariant("EngineServer", modules, [], plugins), [], plugins);
        }

        const string Fingerprint = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
        int games = 0;
        GameLayout Layout(TargetRules target, string plugins, SdkConfiguration configuration, params string[] dependencies)
        {
            string project = Path.Combine(root, "game" + games++);
            string file = Write(project, "Game.rocksproject", $$"""
                { "fileVersion": 1, "engineVersion": "0.1", "modules": [ { "name": "Game", "type": "Runtime" } ], "plugins": [ {{plugins}} ],
                  "targetPlatforms": ["Windows"] }
                """);
            var context = new BuildContext(project, Path.Combine(project, "out"), NativePlatform.Windows, NativeArchitecture.X64, NativeConfiguration.Debug, sdk);
            NativeModuleInput game = new()
            {
                Name = "Game",
                Kind = target.Type == TargetType.Editor ? NativeModuleKind.StaticLibrary : NativeModuleKind.Executable,
                Sources = [],
                ModuleDirectory = "Source/Game",
                PublicDependencies = ["Core", .. dependencies]
            };
            return GamePlanning.Layout(new LoadedRules([game], target), DescriptorReader.ReadProject(file), [], context, Toolchain, NativeConfiguration.Debug, sdk, configuration,
                createDirectories: false);
        }

        SdkConfiguration shipped = Shipping("", "WindServer", "WindView");
        string[] Linked(GameLayout layout) => [.. layout.Metadata.Modules.Single(module => module.Name == "Game").PluginModules];
        string[] Schemas(GameLayout layout) => [.. layout.Metadata.Modules.SelectMany(module => module.PrebuiltBindingSchemas).Select(path => Path.GetFileName(path))];

        // 기본으로 켜지는 것만 링크한다. 끈 플러그인의 모듈은 빌드가 모른다. Developer만 있는 Tools가 켜져 있어도 멈추지 않는다.
        var plain = new Target(TargetType.Game) { All = false, Carry = false, Selected = ["Game"], Defaults = true };
        GameLayout defaults = Layout(plain, "", shipped);
        Require(Linked(defaults).SequenceEqual(["Foliage"]) && Schemas(defaults).SequenceEqual(["Foliage.sparkbind.json"]) && defaults.EnginePluginNotice is null &&
            defaults.Metadata.Modules.All(module => module.Name is "Game" or "Core" or "Foliage"), "the default plugins of a game");
        Require(defaults.Metadata.Modules.Single(module => module.Name == "Foliage").LoadingPhase == LoadingPhase.PostDefault, "the loading phase of a carried module");

        // 꺼진 플러그인을 켜면 의존 플러그인과 함께 링크한다. requiresEditorData인 WindGraph와 Developer인 WindTools는 없는 것이 맞다.
        GameLayout wind = Layout(plain, """{ "name": "Wind", "enabled": true }""", shipped, "Wind");
        Require(Linked(wind).SequenceEqual(["Foliage", "Wind", "WindServer", "WindView"]) &&
            Schemas(wind).Order(StringComparer.Ordinal).SequenceEqual(["Foliage.sparkbind.json", "Wind.sparkbind.json", "Wind.sparkbind.json5"]), "an enabled plugin: " +
            string.Join(", ", Linked(wind)));
        Require(Linked(Layout(plain, """{ "name": "Foliage", "enabled": false }""", shipped)).Length == 0, "a disabled default plugin is not linked");

        // Server 변형에는 ClientOnly 모듈이 없고, 그것은 오류가 아니다.
        GameLayout server = Layout(new Target(TargetType.Server) { All = false, Carry = false, Selected = ["Game"], Defaults = true },
            """{ "name": "Wind", "enabled": true }""", Shipping("Server/", "WindServer"));
        Require(Linked(server).SequenceEqual(["Foliage", "Wind", "WindServer"]) && server.Variant == SdkVariant.Server, "an enabled plugin of a dedicated server");

        // Editor 타깃은 모듈을 링크하지 않고 manifest 항목으로 싣는다. 실행 파일이 참조하지 않는 모듈의 스키마도 출력에 있어야 스크립트가 쓴다.
        SdkConfiguration full = Shipping("Editor/", "WindServer", "WindView", "WindGraph", "WindTools");
        SdkModule[] editorModules = [.. full.Modules, Shipped("Importer", "Core"), Shipped("ToolPanel", "Importer")];
        full = full with
        {
            Editor = new SdkEditorVariant("RocksStrata", "Editor/bin/RocksStrata.exe", "Editor/bin/RocksStrata.modules.json", "00112233445566778899aabbccddeeff", "0.1.0",
                Fingerprint, 20, editorModules, [.. new[] { "Foliage", "Tools", "Wind" }.Select(name => new SdkEditorPlugin(name, $"../Plugins/{name}.json"))], full.EnginePlugins!)
        };
        foreach (string schema in full.EnginePlugins!.SelectMany(plugin => plugin.Schemas))
        {
            Write(sdk, schema, schema);
        }

        string editorOutput = Path.Combine(root, "editor-output");
        foreach (bool enabled in new[] { true, false, true })
        {
            var editorTarget = new Target(TargetType.Editor) { Named = "GameEditor", All = false, Carry = false, Selected = ["Game"], Defaults = true };
            GameLayout editor = Layout(editorTarget, enabled ? """{ "name": "Wind", "enabled": true }""" : "", full);
            Require(editor.Variant == SdkVariant.Editor && editor.Metadata.Modules.All(module => module.PluginModules.Count == 0) &&
                editor.Editor!.Base.EnginePlugins.Select(plugin => plugin.Name).SequenceEqual(enabled ? ["Foliage", "Tools", "Wind"] : ["Foliage", "Tools"]),
                $"an Editor target with the plugin {(enabled ? "on" : "off")}");
            var context = new BuildContext(root, editorOutput, NativePlatform.Windows, NativeArchitecture.X64, NativeConfiguration.Debug, sdk);
            Require(await MetadataRunner.GenerateAsync(context, Toolchain, editor.Metadata, editorTarget, "", CancellationToken.None, editor.Targets) == 0, "metadata of the Editor target");
            string[] published = [.. Directory.GetFiles(Path.Combine(editorOutput, "Metadata")).Select(file => Path.GetFileName(file)).Order(StringComparer.Ordinal)];
            Require(published.SequenceEqual(enabled ? ["Foliage.sparkbind.json", "Wind.sparkbind.json", "Wind.sparkbind.json5"] : ["Foliage.sparkbind.json"]),
                "script schemas in the game output: " + string.Join(", ", published));
        }

        // Program 타깃은 기본으로 켜지는 플러그인을 받지 않는다.
        var program = new Target(TargetType.Program) { All = false, Carry = false, Selected = ["Game"], Defaults = true };
        var listing = new Target(TargetType.Program) { All = false, Carry = false, Selected = ["Game"], Enabled = [new("Foliage", true)] };
        Require(Linked(Layout(program, "", shipped)).Length == 0 && Linked(Layout(listing, "", shipped)).SequenceEqual(["Foliage"]),
            "a Program target takes only the plugins it lists");

        string Message(TargetRules target, string plugins, SdkConfiguration configuration, params string[] dependencies) =>
            Failure<Exception>(() => Layout(target, plugins, configuration, dependencies));
        string carry = Message(new Target(TargetType.Editor) { Named = "GameEditor", All = false, Selected = ["Game"] }, "", full);
        Require(carry.Contains("CarryAllEnginePlugins is for the engine targets", StringComparison.Ordinal), "a game target that carries every plugin: " + carry);
        string unused = Message(plain, "", shipped, "Wind");
        Require(unused.Contains("module 'Game' uses module 'Wind', which is excluded: plugin 'Wind' is not enabled", StringComparison.Ordinal), "a module of a disabled plugin: " + unused);
        string developer = Message(plain, "", shipped, "Importer");
        Require(developer.Contains(DescriptorModuleSet.NoDeveloperModulesReason, StringComparison.Ordinal), "a Developer module of an enabled plugin: " + developer);
        string vendor = Message(plain, """{ "name": "Vendor", "enabled": true }""", shipped);
        Require(vendor.StartsWith("Target Export: engine plugin Vendor is enabled, but the Game variant of the installed SDK does not carry its module Vendor: " + VendorReason,
            StringComparison.Ordinal), "a plugin that the SDK leaves out: " + vendor);
        string old = Message(plain, "", shipped with { Modules = [Shipped("Core")], EnginePlugins = [] });
        Require(old.Contains("does not carry its module Foliage: export the SDK again", StringComparison.Ordinal), "a plugin module missing from the SDK: " + old);

        // 플러그인을 싣지 않은 SDK: 기본 활성은 꺼지고 알림이 있으며, 이름을 적어 켜면 멈춘다. 모듈이 필요 없는 플러그인은 된다.
        SdkConfiguration small = new([Shipped("Core")], [], null, null, [], null);
        GameLayout bare = Layout(plain, """{ "name": "Tools", "enabled": true }""", small);
        Require(Linked(bare).Length == 0 && bare.EnginePluginNotice!.EndsWith("stay off: Foliage, Tools.", StringComparison.Ordinal), "an SDK without engine plugins: " + bare.EnginePluginNotice);
        string listed = Message(plain, """{ "name": "Wind", "enabled": true }""", small);
        Require(listed.Contains("carries no engine plugins", StringComparison.Ordinal), "a plugin enabled with an SDK without engine plugins: " + listed);

        Directory.Delete(Path.Combine(sdk, "Engine", "Plugins"), recursive: true);
        string missing = Message(plain, "", shipped);
        Require(missing.Contains("has no engine plugin folder", StringComparison.Ordinal), "an SDK without the plugin folder: " + missing);
    }

    private static string Failure(Action action) => Failure<ArgumentException>(action);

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

    private static string Write(string directory, string relative, string text)
    {
        string path = Path.Combine(directory, relative);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, text);
        return path;
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }

    // 내보내는 타깃이나 게임 타깃이다. All은 BuildAllRuntimeModules, Carry는 CarryAllEnginePlugins다.
    private sealed class Target(TargetType type) : TargetRules
    {
        public bool All { get; init; } = true;

        public bool Carry { get; init; } = true;

        public bool Defaults { get; init; }

        public PluginReference[] Enabled { get; init; } = [];

        public string[] Selected { get; init; } = ["Core"];

        public string Named { get; init; } = "Export";

        public override string Name => Named;

        public override TargetType Type => type;

        public override IReadOnlyList<string> Modules => Selected;

        public override IReadOnlyList<PluginReference> Plugins => Enabled;

        public override bool AllowEnginePluginsEnabledByDefault => Defaults;

        public override bool BuildAllRuntimeModules => All;

        public override bool CarryAllEnginePlugins => Carry;
    }
}
