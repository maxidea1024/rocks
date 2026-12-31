using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>
/// 다중 구성 설치 SDK를 조립한다(Docs/Design/ProjectFiles.ko.md 10.3절). 구성마다 엔진을 빌드한 뒤 <see cref="AddConfigurationAsync"/>로 그 구성의
/// 파일을 stage에 더하고, <see cref="Publish"/>가 manifest를 쓰고 대상 디렉터리로 옮긴다.
/// <list type="bullet">
/// <item>구성과 무관한 부분(공개 헤더, <c>Tools/</c>, <c>Licenses/</c>, 스크립트 등)은 한 벌이다. 구성마다 내용이 다르거나 한 구성에만 있으면
/// 내보내기 오류다(내용 해시로 비교).</item>
/// <item>구성마다 다른 부분(<c>Libraries/</c>, <c>Metadata/</c>)은 <c>Configurations/&lt;구성&gt;/</c> 아래에 둔다. 모듈 선언도 구성마다 따로
/// 싣는다(정의·의존이 구성에 따라 다를 수 있다).</item>
/// </list>
/// 실패하면 stage를 지우고 대상은 만들지 않는다(대상은 처음부터 없어야 한다).
/// </summary>
internal sealed class SdkAssembly : IDisposable
{
    /// <summary>구성마다 다른 파일을 담는 최상위 디렉터리다.</summary>
    internal const string ConfigurationsDirectory = "Configurations";

    // 구성마다 다른 부분의 최상위 디렉터리다(라이브러리, 리플렉션 descriptor·identity 명세 사본, Editor 변형의 빌드 출력·메타데이터 —
    // Docs/Design/RocksStrata 30.4절 1, Server 변형 전부 — Docs/Design/BuildTargets 3.7절). Editor 변형의 공개 헤더(Editor/Headers)는 한 벌이고,
    // Server 변형의 공개 헤더는 Game 변형의 것(Headers/)이다.
    private static readonly string[] PerConfigurationRoots =
    [
        "Libraries", "Metadata", InstalledSdk.SparksDirectory, .. InstalledSdk.EditorOutputDirectories.Select(directory => $"{InstalledSdk.EditorDirectory}/{directory}"),
        $"{InstalledSdk.EditorDirectory}/Metadata", $"{InstalledSdk.EditorDirectory}/{InstalledSdk.SparksDirectory}", InstalledSdk.ServerDirectory
    ];

    private readonly string stage;
    // 한 벌 파일 → (내용 해시, 처음 더한 빌드의 이름)이다.
    private readonly Dictionary<string, (string Hash, string Build)> shared = new(StringComparer.Ordinal);
    // 변형마다 그 변형을 실은 구성이 낸 한 벌 파일이다. 같은 변형의 구성끼리만 비교한다(Release에는 Editor 변형이 없다).
    private readonly SortedDictionary<SdkVariant, SortedDictionary<NativeConfiguration, HashSet<string>>> sharedByVariant = [];
    private readonly SortedDictionary<NativeConfiguration, SdkConfiguration> configurations = [];
    private NativeToolchain? toolchain;
    private EngineVersion? engineVersion;
    // 첫 구성 빌드가 시작할 때의 엔진 입력(규칙·소스) snapshot이다. 모든 구성이 같은 입력으로 빌드됐어야 게시한다.
    private SourceSnapshot? source;
    private NativeConfiguration firstConfiguration;

    /// <summary>
    /// 대상 디렉터리 옆에 stage를 만든다. 대상은 새 경로여야 하고 파일시스템 루트가 아니어야 한다.
    /// </summary>
    public SdkAssembly(string destination)
    {
        // 끝 구분자를 떼야 stage가 destination 옆(같은 부모 아래)에 생긴다. TrimEndingDirectorySeparator는 루트를 그대로 두므로 루트는 따로 거부한다.
        Destination = PathSpelling.OnDisk(Path.TrimEndingDirectorySeparator(Path.GetFullPath(destination)));
        if (Path.GetDirectoryName(Destination) is null)
        {
            throw new IOException("SDK destination must not be a filesystem root. Use a new versioned directory.");
        }

        if (Directory.Exists(Destination) || File.Exists(Destination))
        {
            throw new IOException("SDK destination already exists. Use a new versioned directory.");
        }

        stage = Destination + ".staging-" + Guid.NewGuid().ToString("N");
        Directory.CreateDirectory(stage);
    }

    /// <summary>SDK를 게시할 대상 디렉터리다(디스크 철자, 끝 구분자 없음).</summary>
    public string Destination { get; }

    // 네이티브 도구 bin에서 실행 파일과 함께 싣는 확장자다: 공유 라이브러리와 Windows 디버그 기호(도구가 죽었을 때 — Editor/bin과 같다). import
    // 라이브러리는 싣지 않는다.
    private static readonly string[] ToolFileExtensions = [".dll", ".dylib", ".so", ".pdb"];

    // Linux의 버전 붙은 공유 라이브러리 이름에 들어가는 조각이다(libX.so.1).
    private const string VersionedSharedLibrary = ".so.";

    /// <summary>
    /// 빌드한 네이티브 도구(<paramref name="name"/> 실행 파일과 같은 폴더의 공유 라이브러리·디버그 기호)를 한 벌 <c>Tools/&lt;name&gt;/</c>에 싣는다(Docs/
    /// Design/ScriptRuntime/33-EI6d.ko.md 32.89절 f3-D3, 32.91절 f3r-D3). 실행 파일이 없으면 예외다. 한 번만 부른다.
    /// </summary>
    public void AddTool(string name, string binaries)
    {
        string executable = Path.Combine(binaries, OperatingSystem.IsWindows() ? name + ".exe" : name);
        if (!File.Exists(executable))
        {
            throw new InvalidOperationException($"The SDK tool {name} has no executable at {executable}.");
        }

        string destination = Path.Combine(stage, "Tools", name);
        if (Directory.Exists(destination))
        {
            throw new InvalidOperationException($"The SDK already has the tool {name}.");
        }

        Directory.CreateDirectory(destination);
        foreach (string file in Directory.GetFiles(binaries).Order(StringComparer.Ordinal))
        {
            if (file == executable || ToolFileExtensions.Contains(Path.GetExtension(file), StringComparer.OrdinalIgnoreCase) ||
                Path.GetFileName(file).Contains(VersionedSharedLibrary, StringComparison.Ordinal))
            {
                File.Copy(file, Path.Combine(destination, Path.GetFileName(file)));
            }
        }
    }

    /// <summary>
    /// 빌드한 구성 하나를 더한다. 모든 구성은 같은 도구 모음(플랫폼·ABI)과 엔진 버전이어야 하고, 같은 엔진 입력으로 빌드됐어야 한다
    /// (configurationSource는 그 구성 빌드가 시작할 때의 저장소 snapshot — build-evidence의 sourceBefore).
    /// </summary>
    public async Task AddConfigurationAsync(string root, NativeConfiguration configuration, NativeToolchain configurationToolchain,
        EngineVersion configurationEngine, SourceSnapshot configurationSource, SdkContents contents,
        IReadOnlyList<MetadataModule> metadata, NativeBuildResult build, CancellationToken cancellationToken)
    {
        if (source is not null && source != configurationSource)
        {
            throw new InvalidOperationException($"The engine sources or rules changed between the {firstConfiguration} and {configuration} SDK builds; " +
                "export the SDK again from an unchanged working copy.");
        }

        if (configurationEngine.IsEmpty)
        {
            throw new ArgumentException("SDK export requires the engine version (0.0.x is the empty value).", nameof(configurationEngine));
        }

        if (configurations.ContainsKey(configuration))
        {
            throw new InvalidOperationException($"The SDK already has the {configuration} configuration.");
        }

        if (toolchain is not null && (toolchain.Platform != configurationToolchain.Platform || toolchain.AbiIdentity != configurationToolchain.AbiIdentity))
        {
            throw new InvalidOperationException($"The {configuration} configuration was built with another toolchain than the other SDK configurations.");
        }

        if (engineVersion is not null && engineVersion != configurationEngine)
        {
            throw new InvalidOperationException($"The {configuration} configuration has engine {configurationEngine}, the other SDK configurations {engineVersion}.");
        }

        string configurationStage = stage + "-" + configuration.ToString().ToLowerInvariant();
        Directory.CreateDirectory(configurationStage);
        try
        {
            (SdkModule[] staged, SdkPlugin[]? plugins) = InstalledSdk.StageConfiguration(root, configurationStage, contents, metadata, build);
            string[] files = Merge(configuration, configurationStage);
            configurations[configuration] = new SdkConfiguration([.. staged.Select(module => InConfiguration(configuration, module))], files, null, null,
                contents.Excluded, InConfiguration(configuration, plugins));
        }
        finally
        {
            if (Directory.Exists(configurationStage))
            {
                Directory.Delete(configurationStage, recursive: true);
            }
        }

        if (source is null)
        {
            firstConfiguration = configuration;
        }

        toolchain ??= configurationToolchain;
        engineVersion ??= configurationEngine;
        source ??= configurationSource;
        cancellationToken.ThrowIfCancellationRequested();
        await Task.CompletedTask;
    }

    /// <summary>
    /// 빌드한 Editor 타깃(Modular, Editor 매크로 조합)을 그 구성의 Editor 변형으로 더한다(Docs/Design/RocksStrata 30.4절 1). 그 구성의 Game 변형이
    /// 먼저 있어야 하고(도구·템플릿·라이선스는 Game 변형이 싣는다), 도구 모음·엔진 버전·엔진 입력 snapshot이 같아야 한다. companionBinaries는
    /// 실행 파일 옆에 둘 선행 타깃 파일(ShaderCompileWorker)이다.
    /// </summary>
    public async Task AddEditorVariantAsync(string root, NativeConfiguration configuration, NativeToolchain configurationToolchain,
        EngineVersion configurationEngine, SourceSnapshot configurationSource, string target, string output, IReadOnlyList<string> companionBinaries,
        SdkContents contents, IReadOnlyList<MetadataModule> metadata, NativeBuildResult build, CancellationToken cancellationToken)
    {
        SdkConfiguration game = RequireGameVariant(SdkVariant.Editor, configuration, configurationToolchain, configurationEngine, configurationSource);
        if (game.Editor is not null)
        {
            throw new InvalidOperationException($"The SDK already has the {configuration} Editor variant.");
        }

        string configurationStage = stage + "-" + configuration.ToString().ToLowerInvariant() + "-editor";
        Directory.CreateDirectory(configurationStage);
        try
        {
            SdkEditorVariant staged = InstalledSdk.StageEditorVariant(root, configurationStage, target, output, companionBinaries, contents, metadata, build,
                configurationToolchain.Platform, configuration);
            string[] files = Merge(configuration, configurationStage, SdkVariant.Editor);
            configurations[configuration] = game with
            {
                Files = [.. game.Files, .. files],
                Editor = staged with
                {
                    Executable = Target(configuration, staged.Executable),
                    ModuleManifest = Target(configuration, staged.ModuleManifest),
                    Modules = [.. staged.Modules.Select(module => InConfiguration(configuration, module))],
                    EnginePlugins = InConfiguration(configuration, staged.EnginePlugins)!
                }
            };
        }
        finally
        {
            if (Directory.Exists(configurationStage))
            {
                Directory.Delete(configurationStage, recursive: true);
            }
        }

        cancellationToken.ThrowIfCancellationRequested();
        await Task.CompletedTask;
    }

    /// <summary>
    /// 빌드한 Server 타깃(Monolithic, 클라이언트 코드 없음)을 그 구성의 Server 변형으로 더한다(Docs/Design/BuildTargets 3.7절 BS7b). 그 구성의 Game
    /// 변형이 먼저 있어야 하고, 도구 모음·엔진 버전·엔진 입력 snapshot이 같아야 한다. 공개 헤더가 Game 변형과 다르면 예외다.
    /// </summary>
    public void AddServerVariant(string root, NativeConfiguration configuration, NativeToolchain configurationToolchain, EngineVersion configurationEngine,
        SourceSnapshot configurationSource, string target, SdkContents contents, IReadOnlyList<MetadataModule> metadata, NativeBuildResult build)
    {
        SdkConfiguration game = RequireGameVariant(SdkVariant.Server, configuration, configurationToolchain, configurationEngine, configurationSource);
        if (game.Server is not null)
        {
            throw new InvalidOperationException($"The SDK already has the {configuration} Server variant.");
        }

        string configurationStage = stage + "-" + configuration.ToString().ToLowerInvariant() + "-server";
        Directory.CreateDirectory(configurationStage);
        try
        {
            SdkServerVariant staged = InstalledSdk.StageServerVariant(root, configurationStage, target, contents, metadata, build);
            string[] files = Merge(configuration, configurationStage, SdkVariant.Server);
            configurations[configuration] = game with
            {
                Files = [.. game.Files, .. files],
                Server = staged with
                {
                    Modules = [.. staged.Modules.Select(module => InConfiguration(configuration, module))],
                    EnginePlugins = InConfiguration(configuration, staged.EnginePlugins)
                }
            };
        }
        finally
        {
            if (Directory.Exists(configurationStage))
            {
                Directory.Delete(configurationStage, recursive: true);
            }
        }
    }

    // 변형을 더할 구성의 Game 변형을 돌려준다. 없거나 변형 빌드의 엔진 입력·도구 모음·엔진 버전이 Game 변형과 다르면 예외다.
    private SdkConfiguration RequireGameVariant(SdkVariant variant, NativeConfiguration configuration, NativeToolchain configurationToolchain,
        EngineVersion configurationEngine, SourceSnapshot configurationSource)
    {
        if (!configurations.TryGetValue(configuration, out SdkConfiguration? game))
        {
            throw new InvalidOperationException($"The {configuration} {variant} variant needs the Game variant of that configuration first.");
        }

        if (source != configurationSource)
        {
            throw new InvalidOperationException($"The engine sources or rules changed between the {firstConfiguration} SDK build and the " +
                $"{configuration} {variant} variant build; export the SDK again from an unchanged working copy.");
        }

        if (toolchain!.Platform != configurationToolchain.Platform || toolchain.AbiIdentity != configurationToolchain.AbiIdentity)
        {
            throw new InvalidOperationException($"The {configuration} {variant} variant was built with another toolchain than the Game variant.");
        }

        if (engineVersion != configurationEngine)
        {
            throw new InvalidOperationException($"The {configuration} {variant} variant has engine {configurationEngine}, the Game variant {engineVersion}.");
        }

        return game;
    }

    /// <summary>
    /// 구성 stage의 파일을 SDK stage로 옮긴다. 구성마다 다른 파일은 <c>Configurations/&lt;구성&gt;/</c> 아래로 가고(돌려주는 목록), 한 벌 파일은 처음 본
    /// 구성의 것을 두고 다음 구성은 내용 해시가 같아야 한다.
    /// </summary>
    internal string[] Merge(NativeConfiguration configuration, string configurationStage, SdkVariant variant = SdkVariant.Game)
    {
        string build = variant == SdkVariant.Game ? configuration.ToString() : $"{configuration} {variant}";
        foreach (string directory in Directory.GetDirectories(configurationStage, "*", SearchOption.AllDirectories))
        {
            Directory.CreateDirectory(Path.Combine(stage, Target(configuration, Relative(configurationStage, directory))));
        }

        var own = new List<string>();
        var sharedFiles = new HashSet<string>(StringComparer.Ordinal);
        foreach (string file in Directory.GetFiles(configurationStage, "*", SearchOption.AllDirectories).Order(StringComparer.Ordinal))
        {
            string relative = Relative(configurationStage, file);
            string target = Target(configuration, relative);
            if (target != relative)
            {
                File.Move(file, Path.Combine(stage, target));
                own.Add(target);
                continue;
            }

            sharedFiles.Add(relative);
            string hash = Hashing.Sha256File(file);
            if (shared.TryGetValue(relative, out var first))
            {
                if (first.Hash != hash)
                {
                    throw new InvalidOperationException($"SDK file {relative} differs between the {first.Build} and {build} builds; " +
                        "configuration-independent files (headers, tools, licenses, scripts) must be identical in every configuration and variant.");
                }

                continue;
            }

            shared[relative] = (hash, build);
            File.Move(file, Path.Combine(stage, relative));
        }

        if (!sharedByVariant.TryGetValue(variant, out SortedDictionary<NativeConfiguration, HashSet<string>>? byConfiguration))
        {
            byConfiguration = [];
            sharedByVariant[variant] = byConfiguration;
        }

        byConfiguration[configuration] = sharedFiles;
        return [.. own];
    }

    /// <summary>모든 구성이 같은 한 벌 파일 집합을 냈는지 본다(한 구성에만 있는 한 벌 파일은 오류다).</summary>
    internal void RequireSameSharedFiles()
    {
        foreach (SortedDictionary<NativeConfiguration, HashSet<string>> byConfiguration in sharedByVariant.Values)
        {
            RequireSameSharedFiles(byConfiguration);
        }
    }

    private static void RequireSameSharedFiles(SortedDictionary<NativeConfiguration, HashSet<string>> byConfiguration)
    {
        foreach ((NativeConfiguration configuration, HashSet<string> files) in byConfiguration)
        {
            foreach ((NativeConfiguration other, HashSet<string> otherFiles) in byConfiguration)
            {
                if (files.FirstOrDefault(file => !otherFiles.Contains(file)) is string only)
                {
                    throw new InvalidOperationException($"SDK file {only} is in the {configuration} configuration but not in {other}; " +
                        "configuration-independent files must be identical in every configuration.");
                }
            }
        }
    }

    /// <summary>
    /// manifest를 쓰고 stage를 대상으로 옮긴다. root가 있으면 저장소의 엔진 입력이 첫 구성 빌드 시작 때와 같은지 먼저 본다(마지막 구성 빌드 중의
    /// 변경도 잡는다).
    /// </summary>
    public void Publish(string? root = null)
    {
        if (configurations.Count == 0 || toolchain is null || engineVersion is not EngineVersion version)
        {
            throw new InvalidOperationException("The SDK has no configuration to publish.");
        }

        if (root is not null && SourceSnapshot.Capture(root) != source)
        {
            throw new InvalidOperationException("The engine sources or rules changed during the SDK export; export the SDK again from an unchanged working copy.");
        }

        RequireSameSharedFiles();
        var hashes = Directory.GetFiles(stage, "*", SearchOption.AllDirectories).Order(StringComparer.Ordinal)
            .ToDictionary(file => Relative(stage, file), Hashing.Sha256File, StringComparer.Ordinal);
        var manifest = new SdkManifest(InstalledSdk.ManifestVersion, new SdkEngineVersion(version.Major, version.Minor, version.Patch),
            configurations.ToDictionary(pair => pair.Key.ToString(), pair => pair.Value, StringComparer.Ordinal), toolchain.Platform.ToString(),
            System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture.ToString(), toolchain.AbiIdentity, toolchain.AbiIdentity, hashes);
        AtomicFile.WriteIfChanged(Path.Combine(stage, SdkAssociation.ManifestName), JsonSerializer.Serialize(manifest, BuildCommand.JsonOptions));
        Directory.Move(stage, Destination);
    }

    public void Dispose()
    {
        // 삭제 대상은 이 조립이 만든 동일 부모의 임의 stage 하나로 제한한다(게시했으면 이미 없다).
        if (Directory.Exists(stage))
        {
            Directory.Delete(stage, recursive: true);
        }
    }

    // 구성마다 다른 파일이면 Configurations/<구성>/ 아래 경로, 한 벌 파일이면 그대로다.
    private static string Target(NativeConfiguration configuration, string relative) =>
        PerConfigurationRoots.Any(root => relative == root || relative.StartsWith(root + "/", StringComparison.Ordinal))
            ? $"{ConfigurationsDirectory}/{configuration}/{relative}"
            : relative;

    // stage 기준 모듈 선언의 구성마다 다른 경로(라이브러리·descriptor·명세)를 SDK 경로로 바꾼다.
    private static SdkModule InConfiguration(NativeConfiguration configuration, SdkModule module) => module with
    {
        Libraries = [.. module.Libraries.Select(path => Target(configuration, path))],
        Descriptor = module.Descriptor is null ? null : Target(configuration, module.Descriptor),
        IdentityManifest = module.IdentityManifest is null ? null : Target(configuration, module.IdentityManifest)
    };

    private static SdkPlugin[]? InConfiguration(NativeConfiguration configuration, SdkPlugin[]? plugins) =>
        plugins is null ? null : [.. plugins.Select(plugin => plugin with { Schemas = [.. plugin.Schemas.Select(path => Target(configuration, path))] })];

    private static string Relative(string root, string path) => Path.GetRelativePath(root, path).Replace('\\', '/');
}
