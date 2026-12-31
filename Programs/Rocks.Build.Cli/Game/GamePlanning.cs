using System.Security;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>
/// 게임 타깃 하나의 계획 입력이다. Metadata는 메타 배치를 거친 모듈, Targets는 빌드 근이다. Editor는 게임 Editor 타깃이면 확장 빌드 바탕
/// (Docs/Design/RocksStrata 30.4절 4)이고 그 밖에는 null이다. Variant는 타깃이 링크하는 SDK 변형이다. EnginePluginNotice는 기본으로 켜지는 엔진 플러그인을
/// 이 SDK가 싣지 않아 켜지 않았다는 안내다(없으면 null).
/// </summary>
internal sealed record GameLayout(DescriptorModuleSet ModuleSet, MetadataPlan Metadata, string[] Targets, GameEditorLink? Editor, SdkVariant Variant,
    string? EnginePluginNotice = null);

/// <summary>
/// 게임 Editor 타깃이 SDK Editor 변형에 모듈을 더하는 Modular 확장 빌드의 값이다. HostTarget은 SDK Editor 변형 타깃 이름(<c>RocksStrata</c> —
/// 공유 라이브러리·manifest 이름 접두)이고 Base는 그 변형 manifest 머리와 첫 order다.
/// </summary>
internal sealed record GameEditorLink(string HostTarget, ModularBase Base);

/// <summary>
/// 설치 SDK 게임의 부작용 없는 계획 함수다(Docs/Design/ProjectFiles.ko.md 8.1·10.4절). 게임 빌드(<c>game</c>)와 게임 프로젝트 파일 생성
/// (<c>projectfiles --project</c>)가 같은 함수로 기술자·규칙·SDK 모듈을 해석하고 요청을 만든다 — 둘이 갈라지면 IDE가 빌드와 다른 명령을
/// 본다. <see cref="CompileRulesAsync"/>는 받은 규칙 디렉터리에만 쓰고, <see cref="Layout"/>은 createDirectories가 false면 아무것도 쓰지 않는다.
/// </summary>
internal static class GamePlanning
{
    /// <summary>
    /// 게임 루트의 <c>.rocksproject</c>(정확히 하나)를 읽고 engineVersion이 SDK 엔진의 주·부와 같은지 본다.
    /// </summary>
    public static ProjectDescriptor Descriptor(string project, EngineVersion engine)
    {
        string[] files = Directory.GetFiles(project, "*" + DescriptorReader.ProjectExtension, SearchOption.TopDirectoryOnly);
        if (files.Length != 1)
        {
            throw new ArgumentException($"The game project root must contain exactly one {DescriptorReader.ProjectExtension} file (found {files.Length}).");
        }

        ProjectDescriptor descriptor = DescriptorReader.ReadProject(files[0]);
        // 게임은 SDK manifest의 엔진 버전만 쓴다(저장소 Build/Build.version을 읽지 않는다). 프로젝트 연결은 주·부가 같아야 한다.
        ProjectEngineVersion projectEngine = descriptor.EngineVersion;
        if (!engine.CanLinkProject(projectEngine.Major, projectEngine.Minor))
        {
            throw new DescriptorException(descriptor.FilePath,
                $"engineVersion {projectEngine} does not match the installed SDK engine {engine}; " +
                $"set engineVersion to {engine.Major}.{engine.Minor} to upgrade the project.");
        }

        return descriptor;
    }

    /// <summary>
    /// 게임 규칙 파일을 규칙 어셈블리로 컴파일한다(SDK의 빌드 어셈블리를 참조). 성공하면 어셈블리 경로, 실패하면 null이다(컴파일러 출력은
    /// 화면으로 낸다).
    /// </summary>
    public static async Task<string?> CompileRulesAsync(string rulesDirectory, IReadOnlyList<string> ruleFiles, string sdk, NativeToolchain toolchain,
        CancellationToken cancellationToken)
    {
        if (ruleFiles.Count == 0)
        {
            throw new ArgumentException("No *.Build.cs or *.Target.cs rules found in the game project.");
        }

        string projectFile = Path.Combine(rulesDirectory, "Rocks.Game.Rules.csproj");
        static string Escape(string value) => SecurityElement.Escape(value)!;
        var references = new[] { "Rocks.Build.Abstractions", "Rocks.Build", "Rocks.Tooling.Common" }.Select(name =>
            $"<Reference Include=\"{name}\"><HintPath>{Escape(Path.Combine(sdk, "Tools/Rocks.Build.Cli", name + ".dll"))}</HintPath></Reference>");
        // 사용자 게임 디렉터리의 Directory.Build.props가 호스트 bootstrap을 바꾸지 못하게 입력을 고정한다.
        string projectXml = "<Project Sdk=\"Microsoft.NET.Sdk\"><PropertyGroup>" +
            "<TargetFramework>net10.0</TargetFramework><Nullable>enable</Nullable><ImplicitUsings>enable</ImplicitUsings>" +
            "<TreatWarningsAsErrors>true</TreatWarningsAsErrors><EnableDefaultCompileItems>false</EnableDefaultCompileItems>" +
            "<AssemblyName>Rocks.Game.Rules</AssemblyName><Deterministic>true</Deterministic>" +
            "</PropertyGroup><ItemGroup>" + string.Join("", ruleFiles.Select(file => $"<Compile Include=\"{Escape(file)}\" />")) +
            string.Join("", references) + "</ItemGroup></Project>\n";
        AtomicFile.WriteIfChanged(projectFile, projectXml);
        var compiled = await ProcessRunner.RunAsync(new("dotnet", ["build", projectFile, "--nologo", "-warnaserror",
            "-p:ImportDirectoryBuildProps=false", "-p:ImportDirectoryBuildTargets=false"], sdk, toolchain.Environment), cancellationToken);
        Console.Write(compiled.StdOut);
        Console.Error.Write(compiled.StdErr);
        return compiled.ExitCode == 0 ? Path.Combine(rulesDirectory, "bin/Debug/net10.0/Rocks.Game.Rules.dll") : null;
    }

    /// <summary>프로젝트의 Editor 타깃 이름이다(<c>&lt;프로젝트&gt;Editor</c> — Docs/Design/RocksStrata STD121, UE 관례).</summary>
    public static string EditorTargetName(ProjectDescriptor descriptor) => Path.GetFileNameWithoutExtension(descriptor.FilePath) + EditorTargetSuffix;

    // Editor 타깃 이름 접미사다.
    private const string EditorTargetSuffix = "Editor";

    /// <summary>
    /// 타깃을 이 SDK 구성으로 빌드할 수 있는가다(IDE 계획이 구성을 거른다). 링크 방식이 그 구성을 지원해야 하고, Editor·Server 타깃이면 그 구성에
    /// 그 SDK 변형이 있어야 한다.
    /// </summary>
    public static bool Builds(TargetRules target, NativeConfiguration configuration, SdkConfiguration sdkConfiguration) =>
        LinkTypes.SupportsConfiguration(target.LinkType, configuration) && target.Type switch
        {
            TargetType.Editor => sdkConfiguration.Editor is not null,
            TargetType.Server => sdkConfiguration.Server is not null,
            _ => true
        };

    /// <summary>
    /// 규칙 모듈을 기술자와 대조하고(켜지지 않은 플러그인·Editor·플랫폼 미지원 모듈 제외) SDK 모듈과 합친 뒤 메타데이터를 배치한다. SDK 모듈은
    /// 타깃 종류로 고른다: Editor 타깃은 그 구성의 SDK Editor 변형 모듈(미리 빌드한 공유 라이브러리 — Modular 확장 빌드, Docs/Design/RocksStrata
    /// 30.4절 4), Server 타깃은 Server 변형 모듈(클라이언트 코드를 뺀 정적 라이브러리 — Docs/Design/BuildTargets 3.7절), 그 밖은 Game
    /// 모듈이다. createDirectories가 false면 생성 include 디렉터리를 만들지 않는다(IDE 계획).
    /// </summary>
    public static GameLayout Layout(LoadedRules rules, ProjectDescriptor descriptor, IReadOnlyList<PluginDescriptor> availablePlugins, BuildContext context,
        NativeToolchain toolchain, NativeConfiguration configuration, string sdk, SdkConfiguration sdkConfiguration, bool createDirectories)
    {
        bool editor = rules.Target.Type == TargetType.Editor;
        IReadOnlyList<SdkModule> sdkModules = sdkConfiguration.Modules;
        SdkExcludedModule[] excluded = editor ? [] : sdkConfiguration.Excluded;
        SdkPlugin[]? carriedPlugins = sdkConfiguration.EnginePlugins;
        GameEditorLink? editorLink = null;
        SdkVariant variant = SdkVariant.Game;
        if (editor)
        {
            editorLink = EditorLink(rules.Target, descriptor, context.Platform, configuration, sdkConfiguration);
            sdkModules = sdkConfiguration.Editor!.Modules;
            carriedPlugins = sdkConfiguration.Editor.EnginePlugins;
            variant = SdkVariant.Editor;
        }
        else if (rules.Target.Type == TargetType.Server)
        {
            sdkModules = ServerModules(rules.Target, configuration, sdkConfiguration);
            excluded = sdkConfiguration.Server!.Excluded;
            carriedPlugins = sdkConfiguration.Server.EnginePlugins;
            variant = SdkVariant.Server;
        }
        else if (!rules.Target.Kind.Defines.SequenceEqual(new TargetKind(TargetType.Game).Defines))
        {
            // 나머지 조합(Client, CompileWithEditor·WithEditorData를 켠 Program)은 그 조합의 SDK 변형이 없다(Docs/Design/BuildTargets 3.2절 BD5·BS2a).
            throw new ArgumentException($"Target {rules.Target.Name}: the installed SDK holds the Game macro combination and the Editor and Server " +
                $"variants; this {rules.Target.Type} target needs an SDK variant that is not shipped.");
        }

        // SDK 엔진 라이브러리는 구성 기본 로그 하한으로 미리 빌드됐다. 게임 타깃만 다른 값을 쓰면 Log.h inline 본문이 갈려 ODR 위반이다.
        if (rules.Target.LogCompiledMinimum is not null)
        {
            throw new ArgumentException($"Target {rules.Target.Name}: LogCompiledMinimum cannot be overridden in an installed SDK game build " +
                "(the prebuilt engine libraries use the configuration default).");
        }

        if (rules.Target.CarryAllEnginePlugins)
        {
            throw new ArgumentException($"Target {rules.Target.Name}: CarryAllEnginePlugins is for the engine targets that the installed SDK exports. A game lists the " +
                "engine plugins it uses in its .rocksproject file or in Plugins (Docs/Design/BuildTargets section 3.14).");
        }

        // SDK의 엔진 플러그인을 미리 빌드한 플러그인으로 함께 푼다(Docs/Design/BuildTargets 3.14절 BD58, Docs/Design/RocksStrata 30.4절 4).
        IReadOnlyList<PluginDescriptor> enginePlugins = EnginePluginDescriptors(sdk);
        string? pluginNotice = null;
        if (carriedPlugins is null)
        {
            // 엔진 플러그인을 싣지 않는 타깃으로 만든 SDK다. 기본으로 켜면 모든 게임이 멈추므로 켜지 않는다. 이름을 적어 켠 플러그인은 아래 대조가 본다.
            string[] defaults = [.. enginePlugins.Where(plugin => plugin.EnabledByDefault).Select(plugin => plugin.Name)];
            pluginNotice = defaults.Length == 0 || rules.Target.Type == TargetType.Program ? null
                : $"This SDK was exported without engine plugins, so the plugins that are on by default stay off: {string.Join(", ", defaults)}.";
            enginePlugins = [.. enginePlugins.Select(plugin => plugin with { EnabledByDefault = false })];
        }

        HashSet<string> prebuilt = enginePlugins.Select(plugin => plugin.Name).ToHashSet(StringComparer.Ordinal);
        var moduleSet = DescriptorModuleSet.Resolve(
            DescriptorOwner.ForProject(descriptor, rules.Target.Name, rules.Target.Plugins) with { PrebuiltPlugins = prebuilt },
            [.. enginePlugins, .. availablePlugins], toolchain.Platform, configuration, rules.Target.Kind);
        RequireCarried(rules.Target, variant, moduleSet.IncludedPrebuiltModules, sdkModules, carriedPlugins);
        if (editorLink is not null)
        {
            editorLink = editorLink with
            {
                Base = editorLink.Base with { EnginePlugins = EnginePlugins(rules.Target, moduleSet, sdkConfiguration.Editor!) }
            };
        }

        var projectModules = moduleSet.Apply(rules.Modules, rules.Target.Modules);
        RequireShipped(rules.Target, projectModules, excluded);
        // 켜지 않은 엔진 플러그인의 모듈은 빌드가 모르게 한다. 프로젝트가 쓰면 위의 Apply가 까닭을 말한다. 켠 것의 스크립트 schema는 메타 단계가 게임 출력으로 옮긴다.
        HashSet<string> disabled = [.. moduleSet.Modules.Where(module => module.Prebuilt && !module.Included).Select(module => module.Name)];
        ILookup<string, string> schemas = EnabledSchemas(moduleSet, carriedPlugins).ToLookup(schema => schema.Module, schema => InstalledSdk.SafePath(sdk, schema.Path),
            StringComparer.Ordinal);
        // SDK 모듈은 다시 생성하지 않는다. 리플렉션 모듈이면 descriptor·명세를 ImportedMetadata로 넘긴다. 타입별 본문·등록 함수 등 생성
        // 소스의 object는 SDK 라이브러리(PrebuiltLibraries)에 들어 있으므로 ReflectionSources는 비어 있다 — 게임 소유 모듈만 자기 생성
        // 소스를 낸다.
        NativeModuleInput[] modules = [.. sdkModules.Where(module => !disabled.Contains(module.Name)).Select(module => new NativeModuleInput
        {
            Name = module.Name,
            PublicIncludeDirectories = [.. module.Includes.Select(path => InstalledSdk.SafePath(sdk, path))],
            PublicDefines = module.Defines,
            PublicDependencies = module.PublicDependencies,
            PrivateDependencies = module.PrivateDependencies,
            PrebuiltLibraries = [.. module.Libraries.Select(path => InstalledSdk.SafePath(sdk, path))],
            // Editor 변형의 라이브러리 모듈은 미리 빌드한 공유 라이브러리다(서드파티는 정적 라이브러리로 남는다).
            PrebuiltShared = editor && !module.ThirdParty && module.Libraries.Length != 0,
            SystemLibraries = module.SystemLibraries,
            Frameworks = module.Frameworks,
            ImportedMetadata = module.Descriptor is null
                ? null
                : new ImportedMetadata(InstalledSdk.SafePath(sdk, module.Descriptor), InstalledSdk.SafePath(sdk, module.IdentityManifest!)),
            ProvidesBuildInfo = module.ProvidesBuildInfo,
            ProvidesModuleTable = module.ProvidesModuleTable,
            ThirdParty = module.ThirdParty,
            SharedPchHeader = module.SharedPchHeader,
            DynamicModules = module.DynamicModules,
            // Verify가 이름을 확인했다.
            LoadingPhase = Enum.Parse<LoadingPhase>(module.LoadingPhase!),
            Type = Enum.Parse<ModuleType>(module.Type!),
            ProvidesLaunch = module.ProvidesLaunch,
            HasGlobalState = module.HasGlobalState,
            PrebuiltBindingSchemas = [.. schemas[module.Name]]
        }), .. projectModules];
        // 켠 플러그인의 모듈은 타깃이 직접 참조하지 않아도 빌드하고 주 실행 파일에 링크한다(Docs/Design/BuildTargets 3.9절 BD36, UE와
        // 같다). 메타데이터 생성도 같은 root 집합이다.
        // 정책이 넣은 Sparks 기능의 모듈도 같다(Docs/Design/SparksRelease.ko.md 6절).
        (IReadOnlyList<NativeModuleInput> linkedModules, IReadOnlyList<string> featureModules) = rules.Target.ScriptPolicies.LinkFeatures(
            rules.Target.Kind, configuration, moduleSet.LinkIntoPrimary(modules, rules.Target.Modules, linkPrebuilt: !editor), rules.Target.Modules);
        modules = [.. linkedModules];
        string[] targets = [.. rules.Target.Modules.Concat(moduleSet.IncludedPluginModules).Concat(featureModules)
            .Distinct(StringComparer.OrdinalIgnoreCase)];
        // type 사이 의존 규칙(BD25)은 타깃과 무관하게 모든 프로젝트 모듈(기술자 type, 거르기 전)과 SDK 모듈로 본다. 도달 검사는 메타 생성보다
        // 먼저 한다(Docs/Design/BuildTargets 3.3절).
        var projectNames = rules.Modules.Select(module => module.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        ModuleTypeRules.ValidateDependencies([.. modules.Where(module => !projectNames.Contains(module.Name)), .. moduleSet.WithDescriptorTypes(rules.Modules)]);
        ModuleTypeRules.ValidateReach(rules.Target.Kind, configuration, modules, targets);
        rules.Target.ScriptPolicies.ValidateReach(rules.Target.Kind, configuration, modules, targets);
        ReleaseModuleRules.ValidateReach(rules.Target.Kind, configuration, toolchain.Platform, modules, targets);
        return new(moduleSet, MetadataLayout.Apply(context, modules, targets, createDirectories), targets, editorLink, variant, pluginNotice);
    }

    // SDK가 싣는 엔진 플러그인의 기술자다. 폴더가 없으면 기본으로 켜지는 플러그인이 알림 없이 빠지므로 멈춘다(Docs/Design/BuildTargets 3.14절).
    private static IReadOnlyList<PluginDescriptor> EnginePluginDescriptors(string sdk)
    {
        string folder = Path.Combine(sdk, "Engine", "Plugins");
        return Directory.Exists(folder)
            ? PluginCatalog.Discover([folder])
            : throw new ArgumentException($"The installed SDK has no engine plugin folder {folder}; export the SDK again.");
    }

    /// <summary>
    /// 켠 엔진 플러그인의 모듈(included)을 SDK 변형이 싣는지 본다(Docs/Design/BuildTargets 3.14절 BD58). 종류와 플랫폼이 이번 타깃에 맞지 않는 모듈은 included에
    /// 없으므로 묻지 않는다. plugins는 그 변형의 엔진 플러그인 목록이고, 싣지 않는 SDK면 null이다.
    /// </summary>
    /// <exception cref="ArgumentException">싣지 않는다. SDK에서 뺀 모듈이면 그 까닭을, 아니면 할 일을 말한다.</exception>
    internal static void RequireCarried(TargetRules target, SdkVariant variant, IReadOnlyList<DescribedModule> included, IReadOnlyList<SdkModule> sdkModules,
        IReadOnlyList<SdkPlugin>? plugins)
    {
        var carried = sdkModules.Select(module => module.Name).ToHashSet(StringComparer.Ordinal);
        if (included.FirstOrDefault(module => !carried.Contains(module.Name)) is not { } missing)
        {
            return;
        }

        string? reason = plugins?.FirstOrDefault(plugin => plugin.Name == missing.OwnerName)?.Excluded.FirstOrDefault(module => module.Name == missing.Name)?.Reason;
        throw new ArgumentException($"Target {target.Name}: engine plugin {missing.OwnerName} is enabled, but the {variant} variant of the installed SDK does not carry " +
            $"its module {missing.Name}: " + (reason is not null ? $"{reason}. Disable the plugin for this target or platform."
                : plugins is null ? "this SDK was exported from a target that carries no engine plugins. Export the SDK from a target with CarryAllEnginePlugins, or " +
                    "disable the plugin."
                : "export the SDK again with the current engine, or disable the plugin."));
    }

    // 이번 타깃이 켠 엔진 플러그인 모듈의 스크립트 schema(모듈 이름과 SDK 상대 경로)다. 이름은 <모듈>.sparkbind.json이나 <모듈>.sparkbind.json5다.
    private static IEnumerable<(string Module, string Path)> EnabledSchemas(DescriptorModuleSet moduleSet, IReadOnlyList<SdkPlugin>? plugins)
    {
        var included = moduleSet.IncludedPrebuiltModules.Select(module => module.Name).ToHashSet(StringComparer.Ordinal);
        return (plugins ?? []).SelectMany(plugin => plugin.Schemas).Select(path => (Module: Path.GetFileName(path).Split('.')[0], Path: path))
            .Where(schema => included.Contains(schema.Module));
    }

    /// <summary>
    /// 타깃과 프로젝트 모듈이 SDK가 싣지 않은 엔진 모듈(<see cref="SdkConfiguration.Excluded"/>)을 쓰는지 본다. 그대로 두면 "모르는 모듈"이라는 오류만 나므로 까닭을
    /// 말한다(Docs/Design/BuildTargets 3.14절 BD54).
    /// </summary>
    /// <exception cref="ArgumentException">쓴다.</exception>
    internal static void RequireShipped(TargetRules target, IReadOnlyList<NativeModuleInput> projectModules, IReadOnlyList<SdkExcludedModule> excluded)
    {
        var reasons = excluded.ToDictionary(module => module.Name, module => module.Reason, StringComparer.OrdinalIgnoreCase);
        IEnumerable<(string User, string Name)> uses = target.Modules.Select(name => ($"Target {target.Name}", name))
            .Concat(projectModules.SelectMany(module => module.AllDependencies.Concat(module.DynamicModules).Select(name => ($"Module {module.Name}", name))));
        foreach ((string user, string name) in uses)
        {
            if (reasons.TryGetValue(name, out string? reason))
            {
                throw new ArgumentException($"{user} uses the engine module {name}, which the installed SDK leaves out: {reason}.");
            }
        }
    }

    // 게임 Server 타깃이 링크할 SDK 모듈이다(Docs/Design/BuildTargets 3.7절 BS7b). 그 구성에 Server 변형이 있어야 하고 링크 방식은 변형과 같은
    // Monolithic이다.
    private static SdkModule[] ServerModules(TargetRules target, NativeConfiguration configuration, SdkConfiguration sdkConfiguration)
    {
        SdkServerVariant variant = sdkConfiguration.Server ?? throw new ArgumentException($"Target {target.Name}: the installed SDK has no Server " +
            $"variant for the {configuration} configuration; export it with 'sdk --variants Game+Server'.");
        return target.LinkType == NativeLinkType.Monolithic
            ? variant.Modules
            : throw new ArgumentException($"Target {target.Name}: a Server target links Monolithic against the SDK Server variant; remove the LinkType " +
                "override.");
    }

    // 게임 Editor 타깃의 확장 바탕이다(Docs/Design/RocksStrata 30.4절 4). 이름은 <프로젝트>Editor, 그 구성에 SDK Editor 변형이 있어야 하고,
    // 매크로 조합은 변형과 같으며(공유 빌드 환경 — CompileWithEditor·WithEditorData는 Editor 타깃 조합을 바꾸지 않는다), 링크 방식은 Modular다.
    // LogCompiledMinimum은 Layout이 모든 게임 타깃에서 거부한다.
    private static GameEditorLink EditorLink(TargetRules target, ProjectDescriptor descriptor, NativePlatform platform,
        NativeConfiguration configuration, SdkConfiguration sdkConfiguration)
    {
        string expected = EditorTargetName(descriptor);
        if (!string.Equals(target.Name, expected, StringComparison.Ordinal))
        {
            throw new ArgumentException($"Target {target.Name}: the Editor target of this project must be named {expected} (Rocks Strata finds the " +
                "project module manifest by that name, Docs/Design/RocksStrata STD121).");
        }

        SdkEditorVariant variant = sdkConfiguration.Editor ?? throw new ArgumentException($"Target {target.Name}: the installed SDK has no Editor " +
            $"variant for the {configuration} configuration; export it with 'sdk --variants Game+Editor' (Debug and Development only).");
        if (!target.Kind.Defines.SequenceEqual(new TargetKind(TargetType.Editor).Defines))
        {
            throw new ArgumentException($"Target {target.Name}: an Editor target must keep the Editor macro combination of the SDK Editor variant.");
        }

        // 빌드 정보는 SDK Editor 변형의 Core 공유 라이브러리에 있어 게임 Editor 타깃의 정책은 아무것도 바꾸지 못한다. 조용히 버리지 않고 거부한다.
        if (target.ScriptPolicies != ScriptPolicies.Default)
        {
            throw new ArgumentException($"Target {target.Name}: an Editor target uses the ScriptEval and ExternalModules policies of the SDK Editor " +
                "variant; set them on the Game, Client or Server target instead.");
        }

        if (target.LinkType != NativeLinkType.Modular)
        {
            throw new ArgumentException($"Target {target.Name}: an Editor target links Modular against the SDK Editor variant; remove the LinkType " +
                "override.");
        }

        // manifest는 이 (Editor, 플랫폼, 구성) 빌드이고 Rocks Strata는 { name, enabled }만 읽으므로 조건을 평가한 값을 싣는다(30.4절 5).
        var context = new PluginContext(TargetType.Editor, platform, configuration);
        ModularTargetPlugin[] plugins = [.. target.Plugins.Select(plugin => new ModularTargetPlugin(plugin.Name, plugin.Enabled && plugin.Matches(context)))];
        return new(variant.Target, new ModularBase(variant.BuildId, variant.EngineVersion, variant.ToolchainFingerprint, variant.MaxOrder + 1, plugins,
            []));
    }

    // 프로젝트가 켠 엔진 플러그인 가운데 이번 문맥에 들어가는 모듈이 있는 것의 프로젝트 manifest 엔진 항목이다(이름 순, Docs/Design/RocksStrata
    // 30.4절 4). 모듈이 변형에 있는지는 RequireCarried가 봤다. 여기서는 SDK Editor 변형 실행 파일 manifest의 항목 경로를 그대로 쓴다.
    private static IReadOnlyList<ModularEnginePlugin> EnginePlugins(TargetRules target, DescriptorModuleSet moduleSet, SdkEditorVariant variant) =>
    [
        .. moduleSet.IncludedPrebuiltModules.Select(module => module.OwnerName).Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal).Select(name =>
            variant.Plugins.FirstOrDefault(entry => string.Equals(entry.Name, name, StringComparison.Ordinal)) is { } carried
                ? new ModularEnginePlugin(carried.Name, carried.Manifest)
                : throw new ArgumentException($"Target {target.Name}: engine plugin {name} is enabled for this project, but the module manifest of the installed SDK " +
                    $"Editor variant ({variant.Target}) does not list it; export the SDK again."))
    ];

    /// <summary>
    /// 게임 타깃의 빌드 요청이다. 빌드 방식(유니티·PCH·작업 파일 분리·시간 측정·계획 모드)은 호출자가 덧붙인다. target은 타깃 규칙의 종류다
    /// (타깃 매크로와 빌드 정보 <c>CurrentTargetType()</c> — Docs/Design/BuildTargets 3.2절). editor가 있으면 SDK Editor 변형에 모듈을 더하는
    /// Modular 확장 빌드다(<see cref="GameLayout.Editor"/>). policies는 타깃 규칙의
    /// Sparks 정책이다(Docs/Design/SparksRelease.ko.md 6절).
    /// </summary>
    public static NativeBuildRequest Request(NativeToolchain toolchain, NativeConfiguration configuration, string project, string output,
        IReadOnlyList<NativeModuleInput> modules, IReadOnlyList<string> targets, string sdk, EngineVersion engineVersion, int jobs, TargetKind target,
        ScriptPolicies policies, GameEditorLink? editor) => new()
        {
            Toolchain = toolchain,
            Target = target,
            ScriptPolicies = policies,
            Configuration = configuration,
            OutputDirectory = output,
            // Game 타깃은 정적 링크이므로 실행 파일에는 참조한 모듈만 들어간다.
            LinkType = editor is null ? NativeLinkType.Monolithic : NativeLinkType.Modular,
            TargetName = editor?.HostTarget,
            ModularBase = editor?.Base,
            RootDirectory = project,
            Modules = modules,
            Targets = targets,
            ContextFingerprint = "rocks-installed-sdk-v1",
            MaxParallelism = jobs,
            // 도구 빌드 ID의 sdk: 경로 키 기준이다(SDK 헤더·라이브러리가 설치 위치와 무관한 키를 갖는다).
            SdkDirectory = sdk,
            EngineVersion = engineVersion
        };
}
