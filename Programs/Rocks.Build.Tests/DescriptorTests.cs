using System.Text.Json;
using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// .rocksproject·.rocksplugin 읽기·검증과 플러그인 활성화 해석을 시험한다.
internal static class DescriptorTests
{
    public static void Run(string root, string? repository)
    {
        string directory = Path.Combine(root, "descriptors");
        Directory.CreateDirectory(directory);

        ReadsValidDescriptors(directory);
        RejectsMalformedDescriptors(directory);
        ResolvesEnabledPlugins(directory);
        DiscoversPluginFolders(directory);
        SelectsModulesForBuild(directory);
        SelectsModulesByTargetKind(directory);
        ResolvesPluginConditions(directory);
        ResolvesSharedFixture(repository);

        // 저장소의 게임 템플릿 기술자도 형식에 맞아야 한다.
        if (repository is not null)
        {
            ProjectDescriptor template = DescriptorReader.ReadProject(
                Path.Combine(repository, "Templates", "Game", "Foundation", "FoundationTemplate.rocksproject"));
            Check(template.Modules.Select(module => module.Name).SequenceEqual(["FoundationTemplate", "FoundationTemplateLaunch", "FoundationTemplateServerLaunch"]) &&
                template.Modules[2].Type == ModuleType.ServerOnly,
                "template project must declare the FoundationTemplate game module and the Game and Server executable modules");
        }
    }

    private static void ReadsValidDescriptors(string directory)
    {
        string project = Write(directory, "MyGame/MyGame.rocksproject", """
            {
              "fileVersion": 1,
              "engineVersion": "0.1",
              "description": "예제",
              "modules": [
                { "name": "MyGame", "type": "Runtime" },
                { "name": "MyGameEditor", "type": "Editor", "loadingPhase": "PostDefault", "platforms": ["Windows", "MacOS"], "requiresEditorData": true }
              ],
              "plugins": [ { "name": "Water", "enabled": true }, { "name": "Debug", "enabled": false } ],
              "targetPlatforms": ["Windows", "Android"]
            }
            """);
        ProjectDescriptor read = DescriptorReader.ReadProject(project);
        Check(read.Name == "MyGame" && read.FileVersion == 1 && read.EngineVersion == new ProjectEngineVersion(0, 1) &&
              read.EngineVersion.ToString() == "0.1", "project header");
        Check(read.Modules.Count == 2 && read.Modules[0].LoadingPhase == LoadingPhase.Default &&
              read.Modules[0].Platforms is null, "default module fields");
        Check(read.Modules[1].Type == ModuleType.Editor && read.Modules[1].LoadingPhase == LoadingPhase.PostDefault &&
              read.Modules[1].SupportsPlatform(NativePlatform.MacOS) &&
              !read.Modules[1].SupportsPlatform(NativePlatform.Android), "module platforms");
        ModuleDescriptor importer = read.Modules[1] with { Type = ModuleType.Developer };
        string? ImporterExclusion(TargetKind target) => DescriptorModuleSet.ExclusionReason(importer, NativePlatform.Windows, NativeConfiguration.Debug, target);
        Check(!read.Modules[0].RequiresEditorData && importer.RequiresEditorData &&
              ImporterExclusion(new(TargetType.Game)) == "the module requires editor data" &&
              ImporterExclusion(new(TargetType.Program, WithEditorData: true)) is null &&
              ImporterExclusion(new(TargetType.Editor)) is null, "enabled importer modules follow editor data availability");
        // UncookedOnly는 requiresEditorData를 적지 않아도 에디터 데이터가 있는 타깃에만 든다.
        ModuleDescriptor nodes = read.Modules[0] with { Type = ModuleType.UncookedOnly };
        Check(DescriptorModuleSet.ExclusionReason(nodes, NativePlatform.Windows, NativeConfiguration.Debug, new(TargetType.Game)) ==
              "UncookedOnly modules are built only in targets with editor data" &&
              DescriptorModuleSet.ExclusionReason(nodes, NativePlatform.Windows, NativeConfiguration.Debug,
                  new(TargetType.Program, WithEditorData: true)) is null, "uncooked-only modules follow editor data availability");
        Check(read.Plugins.Count == 2 && !read.Plugins[1].Enabled, "project plugin references");
        Check(read.TargetPlatforms.SequenceEqual([NativePlatform.Windows, NativePlatform.Android]), "target platforms");
        Check(read.RootDirectory == Path.GetDirectoryName(Path.GetFullPath(project)), "project root directory");

        // 생략한 targetPlatforms는 모든 플랫폼이다.
        string minimal = Write(directory, "Minimal/Minimal.rocksproject", """{ "fileVersion": 1, "engineVersion": "1.2" }""");
        Check(DescriptorReader.ReadProject(minimal).TargetPlatforms.Count == Enum.GetValues<NativePlatform>().Length,
            "omitted target platforms must mean every platform");
        Check(DescriptorReader.ReadProject(minimal).EngineAssociation is null, "omitted engineAssociation must be null");

        // engineAssociation은 SDK 경로 또는 등록 ID를 그대로 싣는다(해석은 게임 도구가 한다).
        string associated = Write(directory, "Associated/Associated.rocksproject",
            """{ "fileVersion": 1, "engineVersion": "0.1", "engineAssociation": "../Sdks/Rocks-0.1" }""");
        Check(DescriptorReader.ReadProject(associated).EngineAssociation == "../Sdks/Rocks-0.1", "engineAssociation path");

        // engineVersion 경계: 0과 65535는 받는다.
        string largest = Write(directory, "Largest/Largest.rocksproject", """{ "fileVersion": 1, "engineVersion": "65535.0" }""");
        Check(DescriptorReader.ReadProject(largest).EngineVersion == new ProjectEngineVersion(ushort.MaxValue, 0), "engineVersion 65535.0");

        string plugin = Write(directory, "Plugins/Water/Water.rocksplugin", """
            {
              "fileVersion": 1, "version": 3, "versionName": "1.2", "friendlyName": "Water",
              "category": "Rendering", "enabledByDefault": true,
              "modules": [ { "name": "Water", "type": "Runtime" } ],
              "plugins": [ { "name": "Physics", "enabled": true } ]
            }
            """);
        PluginDescriptor water = DescriptorReader.ReadPlugin(plugin);
        Check(water.Name == "Water" && water.Version == 3 && water.EnabledByDefault && water.Plugins.Count == 1,
            "plugin fields");
        Check(water.RootDirectory.EndsWith("Water", StringComparison.Ordinal), "plugin root directory");

        // 게임 기능(Docs/Design/ModularGameplay 5.1절): 네 상태를 읽고, 없으면 게임 기능이 아니다.
        Check(water.GameFeature is null, "a plugin without gameFeature is not a game feature");
        foreach (GameFeatureState state in Enum.GetValues<GameFeatureState>())
        {
            Check(DescriptorReader.ReadPlugin(WriteFeature(directory, $$"""{ "initialState": "{{state}}" }""")).GameFeature == state, $"game feature state {state}");
        }
    }

    // gameFeature 값이 feature인 플러그인 기술자를 쓴다.
    private static string WriteFeature(string directory, string feature) => Write(directory, "Plugins/Fishing/Fishing.rocksplugin",
        "{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"Fishing\", \"gameFeature\": " + feature + " }");

    private static void RejectsMalformedDescriptors(string directory)
    {
        // 프로젝트 오류: 모르는 필드, 버전, 형식, 이름, 중복, JSON 문법.
        string[] badProjects =
        [
            """{ "fileVersion": 1, "engineVersion": "0.1", "Modules": [] }""",
            """{ "fileVersion": 2, "engineVersion": "0.1" }""",
            """{ "fileVersion": "1", "engineVersion": "0.1" }""",
            """{ "fileVersion": 1, "engineVersion": "latest" }""",
            """{ "fileVersion": 1 }""",
            """{ "fileVersion": 1, "engineVersion": "0.1", "modules": [ { "name": "9Bad", "type": "Runtime" } ] }""",
            """{ "fileVersion": 1, "engineVersion": "0.1", "modules": [ { "name": "A", "type": "runtime" } ] }""",
            """{ "fileVersion": 1, "engineVersion": "0.1", "modules": [ { "name": "A", "type": "Runtime" }, { "name": "a", "type": "Runtime" } ] }""",
            """{ "fileVersion": 1, "engineVersion": "0.1", "modules": [ { "name": "A", "type": "Runtime", "loadingPhase": "1" } ] }""",
            """{ "fileVersion": 1, "engineVersion": "0.1", "targetPlatforms": ["Linux"] }""",
            """{ "fileVersion": 1, "engineVersion": "0.1", "targetPlatforms": [] }""",
            """{ "fileVersion": 1, "engineVersion": "0.1", "targetPlatforms": ["Windows", "Windows"] }""",
            """{ "fileVersion": 1, "engineVersion": "0.1", "plugins": [ { "name": "X" } ] }""",
            """{ "fileVersion": 1, "engineVersion": "0.1", "plugins": [ { "name": "X", "enabled": true }, { "name": "X", "enabled": false } ] }""",
            """{ "fileVersion": 1, "engineVersion": "0.1", }""",
            """{ "fileVersion": 1, "engineVersion": "0.1" /* 주석 */ }""",
            """{ "fileVersion": 1, "engineVersion": "0.1", "fileVersion": 1 }""",
            """{ "fileVersion": 1, "engineVersion": "0.1", "engineAssociation": "" }""",
            """{ "fileVersion": 1, "engineVersion": "0.1", "engineAssociation": "  " }""",
            """{ "fileVersion": 1, "engineVersion": "0.1", "engineAssociation": 1 }""",
            """[ ]""",
        ];
        for (int index = 0; index < badProjects.Length; ++index)
        {
            ExpectFailure(() => DescriptorReader.ReadProject(Write(directory, $"Bad{index}/Bad{index}.rocksproject",
                badProjects[index])), "bad project " + index);
        }

        // engineVersion은 앞자리 0 없는 10진 "주.부"이고 각 값은 0–65535다(패치·공백·끝 줄바꿈·부호·전각 숫자·빈 칸은 받지 않는다).
        // 배열 값은 JSON 문자열 안에 그대로 넣으므로 "\\n"은 JSON escape 줄바꿈이다.
        string[] badEngineVersions = ["01.1", "0.01", "00.1", "65536.0", "0.65536", "0.1.0", "0", " 0.1", "0.1 ", "0.1\\n", "+0.1", "-0.1",
            "0.", ".1", "0x1.0", "1,0", "０.１", "1e1.0", ""];
        for (int index = 0; index < badEngineVersions.Length; ++index)
        {
            string text = badEngineVersions[index];
            ExpectFailure(() => DescriptorReader.ReadProject(Write(directory, $"BadEngine{index}/BadEngine{index}.rocksproject",
                $"{{ \"fileVersion\": 1, \"engineVersion\": \"{text}\" }}")), "bad engineVersion '" + text + "'",
                text.Length == 0 ? "'engineVersion' is required" : "must be '<major>.<minor>' in decimal without leading zeros");
        }

        ExpectFailure(() => DescriptorReader.ReadProject(Write(directory, "Bad-Name/Bad-Name.rocksproject",
            """{ "fileVersion": 1, "engineVersion": "0.1" }""")), "non-identifier project name");
        ExpectFailure(() => DescriptorReader.ReadProject(Path.Combine(directory, "Missing.rocksproject")), "missing file");
        ExpectFailure(() => DescriptorReader.ReadProject(Write(directory, "Wrong/Wrong.json",
            """{ "fileVersion": 1, "engineVersion": "0.1" }""")), "wrong extension");

        // 플러그인 오류: 폴더 이름 불일치, 필수 필드, 의존을 끄는 표기, version 0.
        ExpectFailure(() => DescriptorReader.ReadPlugin(Write(directory, "Plugins/Folder/Other.rocksplugin",
            """{ "fileVersion": 1, "version": 1, "versionName": "1", "friendlyName": "X" }""")), "plugin folder mismatch");
        ExpectFailure(() => DescriptorReader.ReadPlugin(Write(directory, "Plugins/NoName/NoName.rocksplugin",
            """{ "fileVersion": 1, "version": 1, "versionName": "1" }""")), "plugin without friendlyName");
        ExpectFailure(() => DescriptorReader.ReadPlugin(Write(directory, "Plugins/Off/Off.rocksplugin",
            """{ "fileVersion": 1, "version": 1, "versionName": "1", "friendlyName": "Off", "plugins": [ { "name": "A", "enabled": false } ] }""")),
            "disabled plugin dependency");
        ExpectFailure(() => DescriptorReader.ReadPlugin(Write(directory, "Plugins/Zero/Zero.rocksplugin",
            """{ "fileVersion": 1, "version": 0, "versionName": "0", "friendlyName": "Zero" }""")), "plugin version 0");

        // 게임 기능 오류(문장은 C++ PluginDescriptor_GameFeature와 같다).
        foreach ((string feature, string expected) in new[]
                 {
                     ("true", "gameFeature must be a JSON object."),
                     ("{}", "'initialState' is required and must be a non-empty string."),
                     ("{ \"initialState\": \"active\" }", "'initialState' value 'active' is not one of: Installed, Registered, Loaded, Active."),
                     ("{ \"initialState\": \"Active\", \"autoLoad\": true }", "unknown gameFeature field 'autoLoad'.")
                 })
        {
            ExpectFailure(() => DescriptorReader.ReadPlugin(WriteFeature(directory, feature)), "game feature " + feature, expected);
        }

        // 콘텐츠 마운트와 원본 루트의 이름은 플러그인 이름이 될 수 없다(문장은 C++ PluginCatalog_ReservedNames와 같다).
        foreach ((string name, string use, string folder) in new[]
                 {
                     ("Game", "the '/Game' content mount", "Upper"),
                     ("Engine", "the '/Engine' content mount", "Engine"),
                     ("gAME", "the '/Game' content mount", "Mixed"),
                     ("project", "the 'Project' asset source root", "Project")
                 })
        {
            string root = Path.Combine(directory, "Reserved" + folder);
            Write(root, $"{name}/{name}.rocksplugin", $"{{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"{name}\" }}");
            ExpectFailure(() => PluginCatalog.Discover([root]), "reserved plugin name " + name,
                $"plugin name '{name}' is reserved for {use}.");
        }
    }

    private static void ResolvesEnabledPlugins(string directory)
    {
        string root = Path.Combine(directory, "resolve");
        PluginDescriptor Plugin(string name, bool byDefault, params string[] dependencies)
        {
            string references = string.Join(", ", dependencies.Select(d => $"{{ \"name\": \"{d}\", \"enabled\": true }}"));
            string path = Write(root, $"{name}/{name}.rocksplugin",
                $"{{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"{name}\", " +
                $"\"enabledByDefault\": {(byDefault ? "true" : "false")}, \"plugins\": [ {references} ] }}");
            return DescriptorReader.ReadPlugin(path);
        }

        ProjectDescriptor Project(string name, string plugins)
        {
            string path = Write(root, $"Projects/{name}/{name}.rocksproject",
                $"{{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ {plugins} ] }}");
            return DescriptorReader.ReadProject(path);
        }

        PluginDescriptor core = Plugin("CoreTools", true);
        PluginDescriptor physics = Plugin("Physics", false);
        PluginDescriptor water = Plugin("Water", false, "Physics");
        PluginDescriptor ocean = Plugin("Ocean", false, "Water");
        PluginDescriptor debug = Plugin("DebugDraw", true);
        PluginDescriptor[] all = [core, physics, water, ocean, debug];

        // 기본 활성 + 명시 활성 + 의존 전이. 의존이 앞에 온다.
        var enabled = ResolveProject(Project("Game1",
            "{ \"name\": \"Ocean\", \"enabled\": true }, { \"name\": \"DebugDraw\", \"enabled\": false }"), all);
        string[] names = enabled.Select(plugin => plugin.Name).ToArray();
        Check(names.SequenceEqual(["CoreTools", "Physics", "Water", "Ocean"]), "resolve order: " + string.Join(",", names));

        // 프로젝트가 끈 플러그인을 켠 플러그인이 요구하면 오류다.
        ExpectFailure(() => ResolveProject(Project("Game2",
            "{ \"name\": \"Water\", \"enabled\": true }, { \"name\": \"Physics\", \"enabled\": false }"), all),
            "disabled dependency");

        // 없는 플러그인 참조(프로젝트·플러그인), 순환, 중복 이름은 오류다.
        ExpectFailure(() => ResolveProject(Project("Game3", "{ \"name\": \"Nope\", \"enabled\": true }"), all),
            "unknown project plugin");
        PluginDescriptor broken = Plugin("Broken", true, "Ghost");
        ExpectFailure(() => ResolveProject(Project("Game4", ""), [.. all, broken]), "unknown dependency");
        PluginDescriptor left = Plugin("Left", true, "Right");
        PluginDescriptor right = Plugin("Right", false, "Left");
        ExpectFailure(() => ResolveProject(Project("Game5", ""), [.. all, left, right]), "cycle");
        ExpectFailure(() => ResolveProject(Project("Game6", ""), [.. all, core]), "duplicate plugin");

        // 타깃 규칙 참조(엔진 저장소 타깃, Docs/Design/BuildTargets 3.9절). Program은 enabledByDefault를 적용하지 않고 명시한 것과
        // 그 의존만 켠다(BD34). Game은 기본 활성도 켠다.
        string[] Names(IEnumerable<PluginDescriptor> plugins) => plugins.Select(plugin => plugin.Name).ToArray();
        PluginReferrer commandlet = PluginReferrer.OfTarget("Commandlet");
        Check(Names(PluginCatalog.ResolveEnabled([new("Water", true)], commandlet, all, applyDefaults: false, Debug(TargetType.Program)))
            .SequenceEqual(["Physics", "Water"]), "a Program target enables only the referenced plugin and its dependencies");
        Check(PluginCatalog.ResolveEnabled([], commandlet, all, applyDefaults: false, Debug(TargetType.Program)).Count == 0,
            "a Program target without references enables no plugin");
        Check(Names(PluginCatalog.ResolveEnabled([new("CoreTools", false)], commandlet, all, applyDefaults: true, Debug(TargetType.Game)))
            .SequenceEqual(["DebugDraw"]), "a Game target enables default plugins unless it disables them");
        ExpectFailure(() => PluginCatalog.ResolveEnabled([new("Nope", true)], commandlet, all, applyDefaults: false, Debug(TargetType.Program)),
            "unknown target plugin", "target 'Commandlet' references unknown plugin 'Nope'");
        ExpectFailure(() => PluginCatalog.ResolveEnabled([new("Water", true), new("Physics", false)], commandlet, all, applyDefaults: false, Debug(TargetType.Program)),
            "target disabled a required plugin", "requires 'Physics', but the target 'Commandlet' disables it");
        ExpectFailure(() => PluginCatalog.ResolveEnabled([new("Water", true), new("Water", false)], commandlet, all, applyDefaults: false, Debug(TargetType.Program)),
            "duplicate reference", "more than once");
        ExpectFailure(() => TargetPluginReferences.Validate("Commandlet", [new("Water", true), new("water", true)]),
            "target reference differing in case", "more than once");
        ExpectFailure(() => TargetPluginReferences.Validate("Commandlet", [new("Bad-Name", true)]), "target reference name",
            "is not a valid name");

        // 타깃 참조가 같은 이름의 프로젝트 참조를 이긴다(BD33). 순서는 타깃 참조, 그 뒤 남은 프로젝트 참조다.
        IReadOnlyList<PluginReference> combined = TargetPluginReferences.Combine([new("Water", false)],
            [new("Water", true), new("Ocean", true)]);
        Check(combined.SequenceEqual([new PluginReference("Water", false), new PluginReference("Ocean", true)]),
            "target references win over project references");

        IReadOnlyList<PluginDescriptor> ResolveProject(ProjectDescriptor project, IReadOnlyList<PluginDescriptor> available) =>
            PluginCatalog.ResolveEnabled(project.Plugins, PluginReferrer.Of(project), available, applyDefaults: true, Debug(TargetType.Game));
    }

    private static void DiscoversPluginFolders(string directory)
    {
        string engine = Path.Combine(directory, "discover", "Engine", "Plugins");
        string project = Path.Combine(directory, "discover", "Game", "Plugins");
        string Descriptor(string name) =>
            $"{{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"{name}\" }}";

        Write(engine, "Rendering/Water/Water.rocksplugin", Descriptor("Water"));
        Write(engine, "Rendering/Water/Source/Water/Water.Build.cs", "// 플러그인 안의 다른 파일");
        Write(engine, "Audio/Mixer/Mixer.rocksplugin", Descriptor("Mixer"));
        Write(project, "Gameplay/Abilities/Abilities.rocksplugin", Descriptor("Abilities"));
        var found = PluginCatalog.Discover([engine, project, Path.Combine(directory, "discover", "Missing")]);
        Check(found.Select(plugin => plugin.Name).SequenceEqual(["Abilities", "Mixer", "Water"]), "discovered plugins");

        // 엔진과 프로젝트에 같은 이름의 플러그인이 있으면 오류다.
        Write(project, "Rendering/Water/Water.rocksplugin", Descriptor("Water"));
        ExpectFailure(() => PluginCatalog.Discover([engine, project]), "duplicate plugin across roots");
    }

    // 기술자로 빌드할 모듈을 고르고 규칙과 대조한다(DescriptorModuleSet).
    private static void SelectsModulesForBuild(string directory)
    {
        string root = Path.Combine(directory, "select");
        string projectFile = Write(root, "Game/Game.rocksproject", """
            {
              "fileVersion": 1, "engineVersion": "0.1",
              "modules": [
                { "name": "Game", "type": "Runtime" },
                { "name": "GameTools", "type": "Developer" },
                { "name": "GameEditor", "type": "Editor" },
                { "name": "GameMobile", "type": "Runtime", "platforms": ["Android"] }
              ],
              "plugins": [ { "name": "Water", "enabled": true } ],
              "targetPlatforms": ["Windows", "MacOS", "Android"]
            }
            """);
        string plugins = Path.Combine(root, "Game", "Plugins");
        Write(plugins, "Water/Water.rocksplugin", """
            { "fileVersion": 1, "version": 1, "versionName": "1.0", "friendlyName": "Water",
              "modules": [ { "name": "Water", "type": "Runtime", "loadingPhase": "PostConfigInit" } ] }
            """);
        Write(plugins, "Weather/Weather.rocksplugin", """
            { "fileVersion": 1, "version": 1, "versionName": "1.0", "friendlyName": "Weather",
              "modules": [ { "name": "Weather", "type": "Runtime" } ] }
            """);
        ProjectDescriptor project = DescriptorReader.ReadProject(projectFile);
        IReadOnlyList<PluginDescriptor> available = PluginCatalog.Discover([plugins]);

        NativeModuleInput Rule(string name, params string[] dependencies) => new() { Name = name, PublicDependencies = dependencies };
        NativeModuleInput[] rules =
        [
            Rule("Game", "Water", "ObjectRuntime"), Rule("GameTools", "Game"), Rule("GameEditor", "GameTools"),
            Rule("GameMobile", "Game"), Rule("Water"), Rule("Weather")
        ];
        string[] Names(IEnumerable<NativeModuleInput> modules) => modules.Select(module => module.Name).ToArray();

        // Windows Development: Developer는 들어가고 Editor·Android 전용·켜지지 않은 플러그인 모듈은 빠진다.
        var development = GameSet(project, available, NativePlatform.Windows, NativeConfiguration.Development);
        Check(Names(development.Apply(rules, ["Game", "GameTools"])).SequenceEqual(["Game", "GameTools", "Water"]),
            "Windows Development module selection");
        Check(development.EnabledPlugins.Select(plugin => plugin.Name).SequenceEqual(["Water"]), "enabled plugins");
        // 기술자의 loadingPhase가 모듈 표 행의 단계로 넘어간다(Docs/Design/ModuleLoader 3.2절). 적지 않으면 Default다.
        Check(development.Apply(rules, ["Game"]).Select(module => module.LoadingPhase)
            .SequenceEqual([LoadingPhase.Default, LoadingPhase.Default, LoadingPhase.PostConfigInit]), "descriptor loading phases");
        // 켠 플러그인의 모듈은 타깃이 참조하지 않아도 빌드 대상에 더한다. 프로젝트 모듈은 더하지 않는다.
        Check(development.IncludedPluginModules.SequenceEqual(["Water"]), "included plugin modules");
        Check(development.Modules.Single(module => module.Name == "Weather").ExcludedReason!.Contains("not enabled", StringComparison.Ordinal),
            "disabled plugin reason");

        // Release는 Developer 모듈을 뺀다. 타깃이 쓰면 이유와 함께 거부한다.
        var release = GameSet(project, available, NativePlatform.Windows, NativeConfiguration.Release);
        Check(Names(release.Apply(rules, ["Game"])).SequenceEqual(["Game", "Water"]), "Release excludes Developer modules");
        ExpectFailure(() => release.Apply(rules, ["GameTools"]), "Release target used a Developer module",
            "Developer modules are not built in Release");

        // Android는 Android 전용 모듈을 넣는다.
        var android = GameSet(project, available, NativePlatform.Android, NativeConfiguration.Debug);
        Check(Names(android.Apply(rules, ["GameMobile"])).SequenceEqual(["Game", "GameTools", "GameMobile", "Water"]),
            "Android includes platform-specific module");

        // 빠진 모듈 참조: 타깃(Editor·플랫폼 미지원·켜지지 않은 플러그인)과 남은 모듈의 의존.
        ExpectFailure(() => development.Apply(rules, ["GameEditor"]), "target used an Editor module", "Editor modules are not built");
        ExpectFailure(() => development.Apply(rules, ["GameMobile"]), "target used a module unsupported on Windows",
            "does not support Windows");
        ExpectFailure(() => development.Apply(rules, ["Weather"]), "target used a disabled plugin module", "plugin 'Weather' is not enabled");
        NativeModuleInput[] usesWeather = [.. rules.Where(rule => rule.Name != "Game"), Rule("Game", "Weather")];
        ExpectFailure(() => development.Apply(usesWeather, ["Game"]), "included module depended on a disabled plugin module",
            "module 'Game' uses module 'Weather'");
        // 실행 중 적재 관계(DynamicModules — Docs/Design/ModuleLoader 3.8절)도 같은 type 검사를 받는다(Monolithic이 링크한다):
        // Runtime 모듈이 Editor 모듈을, Release에서 Developer 모듈을 적재 목록에 두면 거부한다. 들어가는 모듈을 두면 그대로 통과한다.
        NativeModuleInput[] WithGameDynamic(string dynamic) =>
            [.. rules.Where(rule => rule.Name != "Game"), Rule("Game", "Water", "ObjectRuntime") with { DynamicModules = [dynamic] }];
        ExpectFailure(() => development.Apply(WithGameDynamic("GameEditor"), ["Game"]), "a run-time loaded Editor module",
            "module 'Game' uses module 'GameEditor'");
        ExpectFailure(() => release.Apply(WithGameDynamic("GameTools"), ["Game"]), "a run-time loaded Developer module in Release",
            "Developer modules are not built in Release");
        Check(Names(development.Apply(WithGameDynamic("GameTools"), ["Game"])).Contains("GameTools"),
            "a run-time loaded module that the target may include is accepted");

        // 규칙과 기술자 불일치: 선언 없는 규칙, 규칙 없는 선언, 대소문자 차이.
        ExpectFailure(() => development.Apply([.. rules, Rule("Stray")], ["Game"]), "rules without a descriptor",
            "has rules but no descriptor declares it");
        ExpectFailure(() => development.Apply(rules.Where(rule => rule.Name != "Weather").ToArray(), ["Game"]),
            "descriptor module without rules", "has no rules");
        ExpectFailure(() => development.Apply([.. rules.Where(rule => rule.Name != "Water"), Rule("water")], ["Game"]),
            "module name differs in case", "differs in case");

        // 프로젝트가 대상으로 하지 않는 플랫폼, 여러 기술자에 같은 모듈 이름.
        string windowsOnly = Write(root, "WindowsOnly/WindowsOnly.rocksproject",
            """{ "fileVersion": 1, "engineVersion": "0.1", "targetPlatforms": ["Windows"] }""");
        ExpectFailure(() => GameSet(DescriptorReader.ReadProject(windowsOnly), [], NativePlatform.MacOS,
            NativeConfiguration.Debug), "platform outside targetPlatforms", "does not target MacOS");
        Write(plugins, "Ocean/Ocean.rocksplugin", """
            { "fileVersion": 1, "version": 1, "versionName": "1.0", "friendlyName": "Ocean",
              "modules": [ { "name": "Water", "type": "Runtime" } ] }
            """);
        ExpectFailure(() => GameSet(project, PluginCatalog.Discover([plugins]), NativePlatform.Windows,
            NativeConfiguration.Debug), "module declared by two descriptors", "is also declared by");
        File.Delete(Path.Combine(plugins, "Ocean", "Ocean.rocksplugin"));

        // Program 타깃(명령행 도구·시험)은 Release에서도 Developer 모듈을 넣는다(BD35 — UE DeveloperTool). Game Release만 뺀다.
        var programRelease = DescriptorModuleSet.Resolve(DescriptorOwner.ForProject(project, "Tool", []), available, NativePlatform.Windows,
            NativeConfiguration.Release, new TargetKind(TargetType.Program));
        Check(Names(programRelease.Apply(rules, ["GameTools"])).SequenceEqual(["Game", "GameTools", "Water"]),
            "a Program target keeps Developer modules in Release");

        // 타깃 규칙의 참조가 프로젝트 참조를 이긴다: 프로젝트가 켠 Water를 타깃이 끄면 Water 모듈이 빠진다.
        var targetDisables = DescriptorModuleSet.Resolve(DescriptorOwner.ForProject(project, "Game", [new("Water", false)]), available,
            NativePlatform.Windows, NativeConfiguration.Development, new TargetKind(TargetType.Game));
        Check(targetDisables.EnabledPlugins.Count == 0, "a target reference overrides the project reference");

        CheckTargetOnlyPlugins(root);

        // 미리 빌드한 플러그인(게임 Editor 빌드의 SDK 엔진 플러그인 — Docs/Design/RocksStrata 30.4절 4): 기본 활성으로 켜지고, 그 모듈은 규칙
        // 없이 대조를 지나며 빌드 대상(IncludedPluginModules)이 아니라 IncludedPrebuiltModules로 나온다. 끈 엔진 플러그인 모듈을 쓰면 "켜지지
        // 않음"이고, 그 모듈 이름의 프로젝트 규칙은 오류다.
        string sdkPlugins = Path.Combine(root, "Sdk", "Engine", "Plugins");
        Write(sdkPlugins, "Gltf/Gltf.rocksplugin", """
            { "fileVersion": 1, "version": 1, "versionName": "1.0", "friendlyName": "Gltf", "enabledByDefault": true,
              "modules": [ { "name": "GltfImporter", "type": "Developer" } ] }
            """);
        Write(sdkPlugins, "Usd/Usd.rocksplugin", """
            { "fileVersion": 1, "version": 1, "versionName": "1.0", "friendlyName": "Usd", "enabledByDefault": false,
              "modules": [ { "name": "UsdImporter", "type": "Developer" } ] }
            """);
        var sdkAvailable = PluginCatalog.Discover([sdkPlugins]);
        var prebuiltSet = DescriptorModuleSet.Resolve(
            DescriptorOwner.ForProject(project, "GameEditor", []) with
            {
                PrebuiltPlugins = sdkAvailable.Select(plugin => plugin.Name).ToHashSet(StringComparer.Ordinal)
            },
            [.. sdkAvailable, .. available], NativePlatform.Windows, NativeConfiguration.Development, new TargetKind(TargetType.Editor));
        Check(prebuiltSet.EnabledPlugins.Any(plugin => plugin.Name == "Gltf") && prebuiltSet.EnabledPlugins.All(plugin => plugin.Name != "Usd"),
            "an enabled-by-default prebuilt engine plugin is enabled");
        Check(prebuiltSet.IncludedPrebuiltModules.Select(module => module.Name).SequenceEqual(["GltfImporter"]) &&
            !prebuiltSet.IncludedPluginModules.Contains("GltfImporter"), "prebuilt plugin modules are not build targets");
        Check(!Names(prebuiltSet.Apply(rules, ["Game"])).Contains("GltfImporter"), "prebuilt plugin modules need no rules");
        ExpectFailure(() => prebuiltSet.Apply([.. rules.Where(rule => rule.Name != "Game"), Rule("Game", "Water", "ObjectRuntime", "UsdImporter")], ["Game"]),
            "a project module used a disabled prebuilt plugin module", "plugin 'Usd' is not enabled");
        ExpectFailure(() => prebuiltSet.Apply([.. rules, Rule("GltfImporter")], ["Game"]), "project rules named like a prebuilt plugin module",
            "prebuilt engine plugin 'Gltf'");

        // 엔진 저장소 타깃(프로젝트 없음): 기술자가 없는 엔진 모듈은 대조 없이 통과하고, 켠 플러그인 모듈만 더해진다. 플랫폼 검사는 없다.
        string engineRoot = Path.Combine(root, "Game");
        NativeModuleInput EngineRule(string name, string directory, params string[] dependencies) =>
            Rule(name, dependencies) with { ModuleDirectory = directory };
        NativeModuleInput[] engineRules =
        [
            EngineRule("Core", "Core/Source/Runtime/Core"), EngineRule("Engine", "Engine/Source/Runtime/Engine", "Core"),
            EngineRule("Water", "Plugins/Water/Source/Water", "Engine"), EngineRule("Weather", "Plugins/Weather/Source/Weather", "Engine")
        ];
        var engine = DescriptorModuleSet.Resolve(DescriptorOwner.ForEngine("EngineTests", [new("Water", true)], engineRoot), available,
            NativePlatform.Android, NativeConfiguration.Release, new TargetKind(TargetType.Program));
        Check(Names(engine.Apply(engineRules, ["Engine"])).SequenceEqual(["Core", "Engine", "Water"]),
            "an engine target keeps engine modules and adds enabled plugin modules");
        Check(engine.IncludedPluginModules.SequenceEqual(["Water"]), "engine target plugin modules");
        ExpectFailure(() => engine.Apply([.. engineRules, Rule("Tool", "Weather")], ["Tool"]),
            "an engine module used a disabled plugin module", "plugin 'Weather' is not enabled");
        var engineNone = DescriptorModuleSet.Resolve(DescriptorOwner.ForEngine("Foundation", [], engineRoot), available, NativePlatform.Windows,
            NativeConfiguration.Debug, new TargetKind(TargetType.Program));
        Check(engineNone.EnabledPlugins.Count == 0 && Names(engineNone.Apply(engineRules, ["Engine"])).SequenceEqual(["Core", "Engine"]),
            "an engine target without plugin references builds no plugin module");

        // 계층(BD37·BD39): 플러그인 모듈의 폴더는 <플러그인>/Source/<모듈>, 엔진 계층 모듈은 플러그인 모듈에 링크·적재 의존하지 않는다,
        // 프로그램 모듈은 켠 플러그인 모듈을 쓸 수 있다, 플러그인 사이 의존은 .rocksplugin plugins에 적어야 한다.
        NativeModuleInput[] Replace(NativeModuleInput replacement) =>
            [.. engineRules.Where(rule => rule.Name != replacement.Name), replacement];
        ExpectFailure(() => engine.Apply(Replace(EngineRule("Water", "Engine/Source/Developer/Water", "Engine")), ["Engine"]),
            "plugin module outside its plugin folder", "must live in Plugins/Water/Source/Water");
        ExpectFailure(() => engine.Apply(Replace(EngineRule("Engine", "Engine/Source/Runtime/Engine", "Core", "Water")), ["Engine"]),
            "engine module linked to a plugin module", "engine module 'Engine' must not depend on plugin module 'Water'");
        ExpectFailure(() => engine.Apply(Replace(EngineRule("Core", "Core/Source/Runtime/Core") with { DynamicModules = ["Water"] }), ["Engine"]),
            "engine module loading a plugin module at run time", "engine module 'Core' must not depend on plugin module 'Water'");
        Check(Names(engine.Apply([.. engineRules, Rule("Tool", "Water")], ["Tool"])).Contains("Tool"),
            "a program module may use an enabled plugin module");
        // 엔진 저장소 규칙 어셈블리는 모든 타깃의 모듈을 담는다. 이 타깃에서 닿지 않는 모듈은 결과에서 빠지고, 끈 플러그인을 쓰더라도
        // 이 타깃을 막지 않는다(다른 타깃이 그 플러그인을 켠다).
        Check(Names(engine.Apply([.. engineRules, Rule("Other", "Weather")], ["Engine"])).SequenceEqual(["Core", "Engine", "Water"]),
            "an engine target ignores modules it does not reach");
        ExpectFailure(() => engine.Apply(Replace(EngineRule("Water", "Plugins/Water/Source/Water", "Weather")), ["Engine"]),
            "plugin module used another plugin without declaring it", "add { \"name\": \"Weather\", \"enabled\": true } to \"plugins\" of Water.rocksplugin");
        Write(plugins, "Storm/Storm.rocksplugin", """
            { "fileVersion": 1, "version": 1, "versionName": "1.0", "friendlyName": "Storm",
              "modules": [ { "name": "Storm", "type": "Developer" } ], "plugins": [ { "name": "Weather", "enabled": true } ] }
            """);
        var storm = DescriptorModuleSet.Resolve(DescriptorOwner.ForEngine("Commandlet", [new("Storm", true)], engineRoot),
            PluginCatalog.Discover([plugins]), NativePlatform.Windows, NativeConfiguration.Release, new TargetKind(TargetType.Program));
        Check(Names(storm.Apply([.. engineRules, EngineRule("Storm", "Plugins/Storm/Source/Storm", "Weather")], ["Engine"]))
            .SequenceEqual(["Core", "Engine", "Weather", "Storm"]), "a plugin module may use a declared dependency plugin");
        File.Delete(Path.Combine(plugins, "Storm", "Storm.rocksplugin"));
    }

    // 타깃 종류별 기술자 모듈 거르기다(Docs/Design/BuildTargets 3.3절 BS2b): ServerOnly·ClientOnly 읽기, Client·Server에서 빠지는 모듈과 이유,
    // CompileWithEditor Program의 Editor 모듈, Program이 아닌 타깃의 enabledByDefault, 기술자 type이 모듈 입력에 실림.
    private static void SelectsModulesByTargetKind(string directory)
    {
        string root = Path.Combine(directory, "kinds");
        string projectFile = Write(root, "Game/Game.rocksproject", """
            {
              "fileVersion": 1, "engineVersion": "0.1",
              "modules": [
                { "name": "Game", "type": "Runtime" },
                { "name": "GameServer", "type": "ServerOnly" },
                { "name": "GameClient", "type": "ClientOnly" },
                { "name": "GameEditor", "type": "Editor" }
              ],
              "targetPlatforms": ["Windows", "MacOS", "Android"]
            }
            """);
        string plugins = Path.Combine(root, "Game", "Plugins");
        Write(plugins, "Common/Common.rocksplugin", """
            { "fileVersion": 1, "version": 1, "versionName": "1.0", "friendlyName": "Common", "enabledByDefault": true,
              "modules": [ { "name": "Common", "type": "Runtime" } ] }
            """);
        ProjectDescriptor project = DescriptorReader.ReadProject(projectFile);
        IReadOnlyList<PluginDescriptor> available = PluginCatalog.Discover([plugins]);
        Check(project.Modules.Select(module => module.Type).SequenceEqual([ModuleType.Runtime, ModuleType.ServerOnly, ModuleType.ClientOnly,
            ModuleType.Editor]), "descriptor ServerOnly and ClientOnly types");

        NativeModuleInput Rule(string name, params string[] dependencies) => new() { Name = name, PublicDependencies = dependencies };
        NativeModuleInput[] rules = [Rule("Game"), Rule("GameServer", "Game"), Rule("GameClient", "Game"), Rule("GameEditor", "GameServer", "GameClient"),
            Rule("Common")];
        DescriptorModuleSet Set(TargetKind kind) => DescriptorModuleSet.Resolve(DescriptorOwner.ForProject(project, "Target", []), available,
            NativePlatform.Windows, NativeConfiguration.Development, kind);
        string[] Names(IEnumerable<NativeModuleInput> modules) => modules.Select(module => module.Name).ToArray();

        DescriptorModuleSet server = Set(new(TargetType.Server));
        Check(Names(server.Apply(rules, ["GameServer"])).SequenceEqual(["Game", "GameServer", "Common"]), "a Server target includes ServerOnly modules");
        ExpectFailure(() => server.Apply(rules, ["GameClient"]), "a Server target used a ClientOnly module", "ClientOnly modules are not built in Server targets");
        DescriptorModuleSet client = Set(new(TargetType.Client));
        Check(Names(client.Apply(rules, ["GameClient"])).SequenceEqual(["Game", "GameClient", "Common"]), "a Client target includes ClientOnly modules");
        ExpectFailure(() => client.Apply(rules, ["GameServer"]), "a Client target used a ServerOnly module", "ServerOnly modules are not built in Client targets");
        // 엔진 타깃의 AllowEnginePluginsEnabledByDefault(BuildTargets 3.9절 개정 42): 기본값이면 enabledByDefault 플러그인을 켜고, false면 적은
        // 플러그인만 켠다(UE bAllowEnginePluginsEnabledByDefault — 설치 SDK 타깃 Engine).
        DescriptorModuleSet Engine(bool allowDefaults, IReadOnlyList<PluginReference> references) => DescriptorModuleSet.Resolve(
            DescriptorOwner.ForEngine("Engine", references, root) with { AllowEnginePluginsEnabledByDefault = allowDefaults }, available,
            NativePlatform.Windows, NativeConfiguration.Development, new(TargetType.Game));
        Check(Engine(true, []).EnabledPlugins.Select(plugin => plugin.Name).SequenceEqual(["Common"]), "an engine Game target enables default plugins");
        Check(Engine(false, []).EnabledPlugins.Count == 0, "an engine target without engine plugin defaults enables none");
        Check(Engine(false, [new("Common", true)]).EnabledPlugins.Select(plugin => plugin.Name).SequenceEqual(["Common"]),
            "an engine target without engine plugin defaults still enables listed plugins");
        // Editor 모듈은 Editor 타깃과 CompileWithEditor Program에만 든다.
        Check(Names(Set(new(TargetType.Program, CompileWithEditor: true)).Apply(rules, ["GameEditor"])).Contains("GameEditor"),
            "a CompileWithEditor Program includes Editor modules");
        ExpectFailure(() => Set(new(TargetType.Program)).Apply(rules, ["GameEditor"]), "a Program used an Editor module",
            "Editor modules are not built in Program targets without CompileWithEditor");
        Check(Names(Set(new(TargetType.Editor)).Apply(rules, ["GameEditor"])).SequenceEqual(["Game", "GameServer", "GameClient", "GameEditor", "Common"]),
            "an Editor target includes every type");
        // enabledByDefault는 Program이 아닌 모든 타깃에 켠다(BD34 — UE와 같다).
        foreach (TargetType type in new[] { TargetType.Game, TargetType.Client, TargetType.Server, TargetType.Editor })
        {
            Check(Set(new(type)).EnabledPlugins.Select(plugin => plugin.Name).SequenceEqual(["Common"]), $"{type} enables enabledByDefault plugins");
        }

        Check(Set(new(TargetType.Program)).EnabledPlugins.Count == 0, "a Program target does not enable enabledByDefault plugins");
        // 기술자 type이 모듈 입력에 실린다(Apply는 고른 모듈, WithDescriptorTypes는 거르기 전 모든 규칙 모듈).
        Check(server.Apply(rules, ["GameServer"]).Single(module => module.Name == "GameServer").Type == ModuleType.ServerOnly &&
            server.WithDescriptorTypes(rules).Select(module => module.Type).SequenceEqual([ModuleType.Runtime, ModuleType.ServerOnly, ModuleType.ClientOnly,
                ModuleType.Editor, ModuleType.Runtime]), "descriptor types reach the module inputs");
    }

    // 플러그인 활성 조건이다(Docs/Design/BuildTargets 3.6절 BS4): 값 검사, 타깃·플랫폼·구성 조건 해석(UE 의미론 — 조건이 맞지 않으면 끈 것과
    // 같고 이름을 차지한다), Asan·Coverage는 Debug, 플러그인 지원 플랫폼(기본 활성은 조용히 빼고 명시·의존은 오류), 조건으로 꺼진 의존 요구.
    private static void ResolvesPluginConditions(string directory)
    {
        string root = Path.Combine(directory, "conditions");
        PluginDescriptor Plugin(string name, bool byDefault, string extra = "", params string[] dependencies)
        {
            string references = string.Join(", ", dependencies.Select(d => $"{{ \"name\": \"{d}\", \"enabled\": true }}"));
            string path = Write(root, $"{name}/{name}.rocksplugin",
                $"{{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"{name}\", " +
                $"\"enabledByDefault\": {(byDefault ? "true" : "false")}{extra}, \"plugins\": [ {references} ] }}");
            return DescriptorReader.ReadPlugin(path);
        }

        int projects = 0;
        ProjectDescriptor Project(string plugins)
        {
            string name = "Conditions" + (++projects);
            string path = Write(root, $"Projects/{name}/{name}.rocksproject",
                $"{{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ {plugins} ], " +
                "\"targetPlatforms\": [\"Windows\", \"MacOS\", \"Android\"] }");
            return DescriptorReader.ReadProject(path);
        }

        PluginDescriptor tools = Plugin("Tools", true);
        PluginDescriptor steam = Plugin("Steam", false);
        PluginDescriptor net = Plugin("Net", false, "", "Steam");
        PluginDescriptor mobile = Plugin("Mobile", true, ", \"platforms\": [\"Android\"]");
        PluginDescriptor desktop = Plugin("Desktop", false, ", \"platforms\": [\"Windows\", \"MacOS\"]");
        PluginDescriptor wrapper = Plugin("Wrapper", false, "", "Desktop");
        PluginDescriptor[] all = [tools, steam, net, mobile, desktop, wrapper];
        Check(mobile.Platforms!.SequenceEqual([NativePlatform.Android]) && tools.Platforms is null, "plugin platforms");

        ProjectDescriptor conditioned = Project("{ \"name\": \"Tools\", \"enabled\": true, \"targets\": [\"Editor\"] }, " +
            "{ \"name\": \"Steam\", \"enabled\": true, \"platforms\": [\"Windows\"], \"configurations\": [\"Development\", \"Release\"] }");
        Check(conditioned.Plugins[0].Targets!.SequenceEqual([TargetType.Editor]) &&
            conditioned.Plugins[1].Configurations!.SequenceEqual([PluginConfiguration.Development, PluginConfiguration.Release]), "reference conditions read");
        string[] Names(ProjectDescriptor project, TargetType type, NativePlatform platform, NativeConfiguration configuration) =>
            [.. PluginCatalog.ResolveEnabled(project.Plugins, PluginReferrer.Of(project), all, type != TargetType.Program,
                new PluginContext(type, platform, configuration)).Select(plugin => plugin.Name)];

        // enabledByDefault 플러그인을 targets: [Editor]로 적으면 Editor에서만 켜진다. 지원하지 않는 플랫폼의 기본 활성(Mobile)은 조용히 빠진다.
        Check(Names(conditioned, TargetType.Editor, NativePlatform.Windows, NativeConfiguration.Debug).SequenceEqual(["Tools"]), "Editor Windows Debug");
        Check(Names(conditioned, TargetType.Game, NativePlatform.Windows, NativeConfiguration.Development).SequenceEqual(["Steam"]),
            "a Game target does not get an Editor-only enabledByDefault plugin");
        Check(Names(conditioned, TargetType.Game, NativePlatform.Windows, NativeConfiguration.Asan).Length == 0 &&
            Names(conditioned, TargetType.Game, NativePlatform.Windows, NativeConfiguration.Coverage).Length == 0, "Asan and Coverage count as Debug");
        Check(Names(conditioned, TargetType.Game, NativePlatform.MacOS, NativeConfiguration.Release).Length == 0, "a platform condition");
        // Asan·Coverage는 Debug 조건에 맞는다(양성).
        ProjectDescriptor debugOnly = Project("{ \"name\": \"Steam\", \"enabled\": true, \"configurations\": [\"Debug\"] }");
        foreach (NativeConfiguration configuration in new[] { NativeConfiguration.Debug, NativeConfiguration.Asan, NativeConfiguration.Coverage })
        {
            Check(Names(debugOnly, TargetType.Game, NativePlatform.Windows, configuration).Contains("Steam"), $"{configuration} matches a Debug condition");
        }

        Check(!Names(debugOnly, TargetType.Game, NativePlatform.Windows, NativeConfiguration.Development).Contains("Steam"), "Development is not Debug");
        // 세 조건의 곱: 셋 모두 맞을 때만 켜진다.
        ProjectDescriptor all3 = Project("{ \"name\": \"Steam\", \"enabled\": true, \"targets\": [\"Game\", \"Client\"], " +
            "\"platforms\": [\"Windows\", \"Android\"], \"configurations\": [\"Release\"] }");
        foreach (TargetType type in new[] { TargetType.Game, TargetType.Client, TargetType.Server })
        {
            foreach (NativePlatform platform in new[] { NativePlatform.Windows, NativePlatform.MacOS, NativePlatform.Android })
            {
                foreach (NativeConfiguration configuration in new[] { NativeConfiguration.Debug, NativeConfiguration.Release })
                {
                    bool expected = type != TargetType.Server && platform != NativePlatform.MacOS && configuration == NativeConfiguration.Release;
                    Check(Names(all3, type, platform, configuration).Contains("Steam") == expected, $"condition product {type} {platform} {configuration}");
                }
            }
        }

        Check(Names(conditioned, TargetType.Client, NativePlatform.Android, NativeConfiguration.Debug).SequenceEqual(["Mobile"]),
            "a default plugin on its supported platform");
        Check(Names(conditioned, TargetType.Program, NativePlatform.Android, NativeConfiguration.Debug).Length == 0,
            "Program targets get no enabledByDefault plugins");

        // 조건으로 꺼진 플러그인을 켜진 플러그인이 요구하면 조건을 안내하는 오류다.
        ProjectDescriptor requiring = Project("{ \"name\": \"Net\", \"enabled\": true }, " +
            "{ \"name\": \"Steam\", \"enabled\": true, \"platforms\": [\"Windows\"] }");
        Check(Names(requiring, TargetType.Game, NativePlatform.Windows, NativeConfiguration.Debug).SequenceEqual(["Steam", "Net", "Tools"]),
            "the dependency is on where its condition matches");
        ExpectFailure(() => Names(requiring, TargetType.Game, NativePlatform.MacOS, NativeConfiguration.Debug), "a conditioned-off dependency",
            "only for platforms [Windows]");
        // 지원하지 않는 플랫폼에서 명시해 켜거나 의존으로 요구하면 오류다.
        ExpectFailure(() => Names(Project("{ \"name\": \"Desktop\", \"enabled\": true }"), TargetType.Game, NativePlatform.Android,
            NativeConfiguration.Debug), "an explicitly enabled unsupported plugin", "does not support Android");
        ExpectFailure(() => Names(Project("{ \"name\": \"Wrapper\", \"enabled\": true }"), TargetType.Game, NativePlatform.Android,
            NativeConfiguration.Debug), "a dependency on an unsupported plugin", "which does not support Android");
        // 기본 활성 플러그인이 미지원 플러그인을 요구해도 오류다(UE도 의존의 지원 플랫폼을 예외로 본다).
        PluginDescriptor defaultWrapper = Plugin("DefaultWrapper", true, "", "Desktop");
        ExpectFailure(() => PluginCatalog.ResolveEnabled([], PluginReferrer.OfTarget("Game"), [.. all, defaultWrapper], true,
            new PluginContext(TargetType.Game, NativePlatform.Android, NativeConfiguration.Debug)), "a default plugin requiring an unsupported plugin",
            "which does not support Android");
        // 기본 활성 플러그인이 조건으로 꺼진 플러그인을 요구하면 그 플러그인에 같은 조건의 참조를 더하라고 안내한다.
        PluginDescriptor defaultNet = Plugin("DefaultNet", true, "", "Steam");
        ExpectFailure(() => PluginCatalog.ResolveEnabled([new PluginReference("Steam", true) { Platforms = [NativePlatform.Windows] }],
            PluginReferrer.OfTarget("Game"), [.. all, defaultNet], true, new PluginContext(TargetType.Game, NativePlatform.MacOS,
                NativeConfiguration.Debug)), "a default plugin requiring a conditioned-off plugin", "add a reference for it with the same conditions");

        // 값 검사(문맥 무관).
        foreach ((string reference, string expected) in new[]
                 {
                     ("{ \"name\": \"Steam\", \"enabled\": false, \"targets\": [\"Game\"] }", "conditions apply only to enabled references"),
                     ("{ \"name\": \"Steam\", \"enabled\": true, \"targets\": [] }", "must not be empty"),
                     ("{ \"name\": \"Steam\", \"enabled\": true, \"platforms\": [\"Windows\", \"Windows\"] }", "twice"),
                     ("{ \"name\": \"Steam\", \"enabled\": true, \"configurations\": [\"Shipping\"] }", "unknown value 'Shipping'"),
                     ("{ \"name\": \"Steam\", \"enabled\": true, \"targets\": [\"game\"] }", "unknown value 'game'"),
                     ("{ \"name\": \"Steam\", \"enabled\": true, \"platforms\": [\"Linux\"] }", "unknown value 'Linux'")
                 })
        {
            ExpectFailure(() => Project(reference), "reference condition " + expected, expected);
        }

        string narrow = Write(root, "Projects/Narrow/Narrow.rocksproject", "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", " +
            "\"plugins\": [ { \"name\": \"Steam\", \"enabled\": true, \"platforms\": [\"Android\"] } ], \"targetPlatforms\": [\"Windows\"] }");
        ExpectFailure(() => DescriptorReader.ReadProject(narrow), "a platform outside targetPlatforms", "outside targetPlatforms");
        string dependency = Write(root, "Dependent/Dependent.rocksplugin", "{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", " +
            "\"friendlyName\": \"Dependent\", \"plugins\": [ { \"name\": \"Steam\", \"enabled\": true, \"targets\": [\"Game\"] } ] }");
        ExpectFailure(() => DescriptorReader.ReadPlugin(dependency), "a condition on a plugin dependency", "targets");
        foreach ((string name, string platforms, string expected) in new[]
                 {
                     ("EmptyPlatforms", "[]", "must not be empty"), ("TwicePlatforms", "[\"Windows\", \"Windows\"]", "twice"),
                     ("UnknownPlatforms", "[\"windows\"]", "unknown value 'windows'")
                 })
        {
            string bad = Write(root, $"{name}/{name}.rocksplugin", "{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", " +
                $"\"friendlyName\": \"{name}\", \"platforms\": {platforms} }}");
            ExpectFailure(() => DescriptorReader.ReadPlugin(bad), "plugin platforms " + expected, expected);
        }

        // 타깃 규칙 참조(BD33)도 같은 조건 규칙이다.
        ExpectFailure(() => TargetPluginReferences.Validate("Tool", [new PluginReference("Steam", false) { Targets = [TargetType.Editor] }]),
            "a disabled target reference with conditions", "conditions apply only to enabled references");
        ExpectFailure(() => TargetPluginReferences.Validate("Tool", [new PluginReference("Steam", true) { Platforms = [] }]),
            "an empty target reference condition", "must not be empty");
        // 게임 타깃 규칙 참조의 플랫폼도 프로젝트 targetPlatforms 안이어야 한다.
        ProjectDescriptor windowsOnly = DescriptorReader.ReadProject(Write(root, "Projects/WindowsOnly/WindowsOnly.rocksproject",
            "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"targetPlatforms\": [\"Windows\"] }"));
        ExpectFailure(() => DescriptorOwner.ForProject(windowsOnly, "Game", [new PluginReference("Steam", true) { Platforms = [NativePlatform.Android] }]),
            "a target reference platform outside targetPlatforms", "outside targetPlatforms");
        // 조건이 맞지 않는 타깃 참조는 같은 이름의 프로젝트 참조(무조건 켬)까지 끈다(타깃 참조가 이긴다 — BD33).
        IReadOnlyList<PluginReference> overriding = TargetPluginReferences.Combine([new PluginReference("Steam", true) { Targets = [TargetType.Editor] }],
            [new PluginReference("Steam", true)]);
        Check(PluginCatalog.ResolveEnabled(overriding, PluginReferrer.OfTarget("Game"), all, false, new PluginContext(TargetType.Game,
            NativePlatform.Windows, NativeConfiguration.Debug)).Count == 0, "a conditioned target reference wins over an unconditional project reference");
        Check(PluginCatalog.ResolveEnabled(TargetPluginReferences.Combine([new PluginReference("Steam", true) { Targets = [TargetType.Editor] }], []),
            PluginReferrer.OfTarget("Tool"), all, applyDefaults: false, new PluginContext(TargetType.Program, NativePlatform.Windows,
                NativeConfiguration.Debug)).Count == 0, "a target rule reference condition");
    }

    // 실행 중에 보이지 않는 타깃 규칙만의 선택(Docs/Design/ModularGameplay 6.1절): 게임 기능, Content, Config가 있는 플러그인은 켜기도 끄기도
    // 오류이고, 코드만 있는 플러그인과 Program 타깃은 된다. 의존으로 딸려 켜진 것도 본다.
    private static void CheckTargetOnlyPlugins(string root)
    {
        string game = Path.Combine(root, "TargetOnly");
        string plugins = Path.Combine(game, "Plugins");
        ProjectDescriptor project = DescriptorReader.ReadProject(Write(game, "Shop.rocksproject", """
            { "fileVersion": 1, "engineVersion": "0.1", "targetPlatforms": ["Windows"],
              "plugins": [ { "name": "Settings", "enabled": true } ] }
            """));
        void Plugin(string name, string extra) => Write(plugins, $"{name}/{name}.rocksplugin",
            "{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"" + name + "\"" + extra + " }");
        Plugin("Settings", "");
        Directory.CreateDirectory(Path.Combine(plugins, "Settings", "Config"));
        Plugin("Art", "");
        Directory.CreateDirectory(Path.Combine(plugins, "Art", "Content"));
        Plugin("Fishing", ", \"gameFeature\": { \"initialState\": \"Registered\" }");
        Plugin("Code", "");
        Plugin("Bundle", ", \"plugins\": [ { \"name\": \"Art\", \"enabled\": true } ]");
        IReadOnlyList<PluginDescriptor> available = PluginCatalog.Discover([plugins]);
        DescriptorModuleSet Resolve(TargetType type, params PluginReference[] references) => DescriptorModuleSet.Resolve(
            DescriptorOwner.ForProject(project, "Shop", references), available, NativePlatform.Windows, NativeConfiguration.Development,
            new TargetKind(type));

        ExpectFailure(() => Resolve(TargetType.Game, new PluginReference("Fishing", true)), "a game feature enabled only by the target",
            "the target rules enable plugin 'Fishing', which is a game feature; enable it in \"plugins\" of Shop.rocksproject");
        ExpectFailure(() => Resolve(TargetType.Server, new PluginReference("Art", true)), "a content plugin enabled only by the target",
            "the target rules enable plugin 'Art', which has a Content folder");
        ExpectFailure(() => Resolve(TargetType.Game, new PluginReference("Settings", false)), "a config plugin disabled only by the target",
            "the target rules disable plugin 'Settings', which has a Config folder; disable it");
        ExpectFailure(() => Resolve(TargetType.Game, new PluginReference("Bundle", true)), "a content plugin enabled through a target reference",
            "enable plugin 'Art'");
        Check(Resolve(TargetType.Game, new PluginReference("Code", true)).EnabledPlugins.Count == 2, "a code plugin enabled only by the target");
        Check(Resolve(TargetType.Game, new PluginReference("Settings", true)).EnabledPlugins.Count == 1, "a target reference that changes nothing");
        Check(Resolve(TargetType.Program, new PluginReference("Art", true)).EnabledPlugins.Count == 2, "a Program target may choose any plugin");
    }

    // C++ Projects 시험과 함께 읽는 플러그인 해석 fixture다(Docs/Design/RocksStrata 30.4절 5): 엔진 플러그인 묶음과 경우별 프로젝트를
    // 그 자리에서 읽어, 켠 플러그인(의존 순서)과 이번 문맥에 들어가는 모듈이 있는 플러그인(이름 순) 또는 오류 문장 일부를 단언한다. 타깃
    // 이름은 "Target"이다.
    private static void ResolvesSharedFixture(string? repository)
    {
        if (repository is null)
        {
            throw new InvalidOperationException("the plugin resolution fixture needs the repository root (run from it or pass --root)");
        }

        string data = Path.Combine(repository, "Programs", "Rocks.Build.Tests", "Data", "PluginResolution");
        using JsonDocument cases = JsonDocument.Parse(File.ReadAllText(Path.Combine(data, "Cases.json")));
        static string[] Names(JsonElement test, string key) => [.. test.GetProperty(key).EnumerateArray().Select(item => item.GetString()!)];
        int count = 0;
        foreach (JsonElement test in cases.RootElement.GetProperty("cases").EnumerateArray())
        {
            string name = test.GetProperty("name").GetString()!;
            string projectName = test.GetProperty("project").GetString()!;
            string projectDirectory = Path.Combine(data, "Projects", projectName);
            ProjectDescriptor project = DescriptorReader.ReadProject(Path.Combine(projectDirectory, projectName + DescriptorReader.ProjectExtension));
            IReadOnlyList<PluginDescriptor> available = PluginCatalog.Discover([Path.Combine(data, "Engine", "Plugins"),
                Path.Combine(projectDirectory, "Plugins")]);
            PluginReference[] targetPlugins = test.TryGetProperty("targetPlugins", out JsonElement references)
                ? [.. references.EnumerateArray().Select(reference => new PluginReference(reference.GetProperty("name").GetString()!,
                    reference.GetProperty("enabled").GetBoolean()))]
                : [];
            JsonElement context = test.GetProperty("context");
            var target = Enum.Parse<TargetType>(context.GetProperty("target").GetString()!);
            var platform = Enum.Parse<NativePlatform>(context.GetProperty("platform").GetString()!);
            var configuration = Enum.Parse<NativeConfiguration>(context.GetProperty("configuration").GetString()!);
            bool expectsError = test.TryGetProperty("error", out JsonElement expected);
            try
            {
                DescriptorModuleSet set = DescriptorModuleSet.Resolve(DescriptorOwner.ForProject(project, "Target", targetPlugins), available,
                    platform, configuration, new TargetKind(target));
                string[] enabled = [.. set.EnabledPlugins.Select(plugin => plugin.Name)];
                string[] built = [.. set.Modules.Where(module => module.FromPlugin && module.Included).Select(module => module.OwnerName)
                    .Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal)];
                Check(!expectsError, $"fixture case {name} resolved ({string.Join(", ", enabled)}) but expects an error");
                Check(enabled.SequenceEqual(Names(test, "enabled")), $"fixture case {name}: enabled {string.Join(", ", enabled)}");
                Check(built.SequenceEqual(Names(test, "built")), $"fixture case {name}: built {string.Join(", ", built)}");
            }
            catch (DescriptorException error) when (expectsError)
            {
                Check(error.Message.Contains(expected.GetString()!, StringComparison.Ordinal), $"fixture case {name}: {error.Message}");
            }

            ++count;
        }

        Check(count != 0, "the plugin resolution fixture has no cases");
    }

    // 조건 없는 해석 시험의 문맥이다(Windows Debug).
    private static PluginContext Debug(TargetType type) => new(type, NativePlatform.Windows, NativeConfiguration.Debug);

    // 설치 SDK 게임 빌드의 Game 타깃(타깃 참조 없음)이다.
    private static DescriptorModuleSet GameSet(ProjectDescriptor project, IReadOnlyList<PluginDescriptor> available, NativePlatform platform,
        NativeConfiguration configuration) =>
        DescriptorModuleSet.Resolve(DescriptorOwner.ForProject(project, "Game", []), available, platform, configuration, new TargetKind(TargetType.Game));

    private static string Write(string directory, string relative, string text)
    {
        string path = Path.Combine(directory, relative);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, text);
        return path;
    }

    // diagnostic을 주면 오류 메시지에 그 문구가 있어야 한다(다른 이유로 실패한 것을 통과로 보지 않는다).
    private static void ExpectFailure(Action action, string what, string? diagnostic = null)
    {
        try
        {
            action();
        }
        catch (DescriptorException error)
        {
            if (diagnostic != null && !error.Message.Contains(diagnostic, StringComparison.Ordinal))
            {
                throw new InvalidOperationException($"descriptor error for '{what}' had an unexpected message: {error.Message}");
            }

            return;
        }

        throw new InvalidOperationException("descriptor error was accepted: " + what);
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
