using System.Collections.Concurrent;
using System.Globalization;
using System.Text;
using System.Text.Json;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>모듈 리플렉션 헤더 하나다. Path는 정규 절대 경로, Include는 include 디렉터리 기준 철자다.</summary>
public sealed record MetadataHeader(string Path, string Include, bool Private);

/// <summary>
/// 메타데이터를 생성하는 모듈 하나의 배치다. 생성 헤더는 GeneratedPublic·GeneratedPrivate 아래 원본 철자를 따르고,
/// descriptor는 생성 include 디렉터리 밖(&lt;out&gt;/Metadata)에 둔다. GeneratedSource는 생성 소스 디렉터리
/// (&lt;out&gt;/Generated/&lt;모듈&gt;/Source — include 루트가 아니다)다. 그 아래에 리플렉션 헤더마다 타입별 생성 소스(본문 — TypeSource)가
/// Public·Private로 나뉘어 있고, 바로 아래에 모듈 생성 소스(등록 함수 정의 — ModuleSource)가 있다
/// (Docs/Design/ReflectionGeneratedSources.ko.md 6.1절).
/// </summary>
public sealed record MetadataModule(string Name, string Manifest, IReadOnlyList<MetadataHeader> Headers,
    string GeneratedPublic, string GeneratedPrivate, string GeneratedSource, string Descriptor)
{
    /// <summary>생성 소스 디렉터리의 이름이다(생성 루트 &lt;out&gt;/Generated/&lt;모듈&gt; 바로 아래, MetaCompiler 출력 루트의 Source).</summary>
    public const string SourceDirectoryName = "Source";

    /// <summary>descriptor 파일 이름의 끝이다.</summary>
    public const string DescriptorSuffix = ".rocksmeta.json";

    /// <summary>Sparks binding schema 파일 이름의 끝이다(Docs/Design/SparksBinding.ko.md B2).</summary>
    public const string BindingSchemaSuffix = ".sparkbind.json";

    /// <summary>
    /// Sparks binding schema(&lt;out&gt;/Metadata/&lt;모듈&gt;.sparkbind.json)의 절대 경로다. descriptor 옆에 있고 메타 생성이 함께 게시한다
    /// (Docs/Design/SparksBinding.ko.md B2 — 노출 타입이 없는 모듈도 빈 types로 쓴다).
    /// </summary>
    public string BindingSchema => Descriptor[..^DescriptorSuffix.Length] + BindingSchemaSuffix;

    /// <summary>identity inventory 파일 이름의 끝이다.</summary>
    public const string InventorySuffix = ".inventory.json";

    /// <summary>
    /// identity inventory(&lt;out&gt;/Metadata/&lt;모듈&gt;.inventory.json)의 절대 경로다. descriptor 옆에 있고 메타 생성이 함께 게시한다
    /// (Docs/Design/BuildReuse 2.2절 — 메타 action의 출력이다).
    /// </summary>
    public string Inventory => Descriptor[..^DescriptorSuffix.Length] + InventorySuffix;

    /// <summary>모듈 생성 소스의 파일 이름이다(MetaCompiler의 CompilerOptions.ModuleSourceName과 같다).</summary>
    public static string ModuleSourceName(string module) => module + ".module.generated.cpp";

    /// <summary>모듈 생성 소스의 절대 경로다. 메타 생성이 게시한 뒤에 있고 이 모듈의 번역 단위로 컴파일된다.</summary>
    public string ModuleSource => Path.Combine(GeneratedSource, ModuleSourceName(Name));

    /// <summary>
    /// 타입별 생성 소스의 생성 소스 디렉터리 기준 상대 경로다(MetaCompiler의 CompilerOptions.SourcePath와 같은 규칙): 원본 철자의 ".h"를
    /// ".generated.cpp"로 바꾸고 public 헤더는 Public, private 헤더는 Private 아래에 둔다(두 쪽의 철자가 같을 수 있다).
    /// </summary>
    public static string TypeSourceRelative(MetadataHeader header) =>
        Path.Combine(header.Private ? "Private" : "Public", header.Include[..^HeaderExtension.Length] + ".generated.cpp");

    /// <summary>타입별 생성 소스(그 헤더의 타입 본문)의 절대 경로다. 메타 생성이 게시한 뒤에 있다.</summary>
    public string TypeSource(MetadataHeader header) => DirectoryPath.Full(Path.Combine(GeneratedSource, TypeSourceRelative(header)));

    /// <summary>이 모듈의 리플렉션 생성 소스 전부다: 리플렉션 헤더 순서의 타입별 생성 소스, 그다음 모듈 생성 소스.</summary>
    public IEnumerable<string> ReflectionSources => Headers.Select(TypeSource).Append(ModuleSource);

    // 리플렉션 헤더 철자의 확장자다(MetadataLayout.ValidateSpelling이 이 확장자만 받는다).
    private const string HeaderExtension = ".h";
}

/// <summary>
/// 생성 include 디렉터리와 리플렉션 생성 소스를 더한 모듈 목록, 메타데이터 생성 모듈 목록, 그리고 Metadata가 없는 도달 모듈의
/// 은퇴 항목만 남은 명세(ID 예약 — 명세 집합 검증에 넣는다)다.
/// </summary>
public sealed record MetadataPlan(IReadOnlyList<NativeModuleInput> Modules, IReadOnlyList<MetadataModule> Generated,
    IReadOnlyList<string> ReservedManifests)
{
    /// <summary>셰이더 파라미터 구조체를 생성하는 모듈이다(Docs/Design/ShaderSystem 16.2절 SSD49 — 리플렉션 메타 단계와 따로 돈다).</summary>
    public IReadOnlyList<ShaderParameterModule> ShaderParameters { get; init; } = [];
}

/// <summary>
/// 셰이더 파라미터 구조체 헤더를 가진 모듈 하나다. OutputRoot(&lt;out&gt;/Generated/&lt;모듈&gt;/ShaderParameters)의 Include가 생성 C++
/// 헤더의 include 루트이고 Shaders가 생성 HLSL 사본이다(16.2절 SSD51).
/// </summary>
public sealed record ShaderParameterModule(string Name, IReadOnlyList<MetadataHeader> Headers, string OutputRoot)
{
    /// <summary>생성 C++ 헤더의 include 루트다.</summary>
    public string Include => Path.Combine(OutputRoot, "Include");
}

/// <summary>
/// 모듈 소유 메타데이터의 배치를 정하는 단일 지점이다(Docs/Design/ReflectionFoundations.ko.md 1.1–1.2절). RuleLoader
/// 뒤, ActionGraph 앞에서 한 번 부르고 Program·InstalledSdk·GameInputSnapshot이 모두 이 결과를 쓴다. 검증과 생성
/// 배치는 roots(native 빌드의 root 모듈 — 게임은 켠 플러그인 모듈 포함)에서 도달하는 모듈에만 적용한다. 규칙 로더가
/// 읽은 나머지 모듈은 그대로 둔다.
/// </summary>
public static class MetadataLayout
{
    private static readonly StringComparer PathComparer =
        OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;

    // ActionGraph와 같이 모듈 이름은 대소문자를 무시해 비교한다.
    private static readonly StringComparer NameComparer = StringComparer.OrdinalIgnoreCase;

    /// <summary>
    /// allModules는 다른 모듈 폴더를 알아보는 데 쓰는 전체 규칙 모듈이다(1.10절 — 탐색은 다른 모듈 폴더 안을 훑지 않는다). 엔진 계획은
    /// modules를 타깃에서 닿는 모듈로 줄여 넘기므로(DescriptorModuleSet.Apply) 줄이기 전 목록을 따로 준다. 생략하면 modules다.
    /// </summary>
    public static MetadataPlan Apply(BuildContext context, IReadOnlyList<NativeModuleInput> modules, IEnumerable<string> roots,
        bool createDirectories = true, IReadOnlyList<NativeModuleInput>? allModules = null)
    {
        var byName = new Dictionary<string, NativeModuleInput>(NameComparer);
        foreach (NativeModuleInput module in modules)
        {
            if (!byName.TryAdd(module.Name, module))
            {
                throw new ArgumentException($"Duplicate module name '{module.Name}'.");
            }
        }

        HashSet<string> reachable = Reachable(roots, byName);
        // 여러 계획이 함께 쓰는 기억이 없으면 이 배치 계산만의 것을 만든다(같은 헤더를 종류마다 다시 읽지 않는다).
        SourceTreeSnapshot tree = context.Snapshot ?? new();
        // 경로 해소 기억이다(Canonical). 계산 동안 파일 시스템은 그대로라고 본다(빌드 입력 안정 검사가 따로 본다).
        ConcurrentDictionary<string, string> resolved = tree.ResolvedPaths;
        // 모듈 폴더 전체를 훑을 때 그 안에 든 다른 모듈의 폴더는 그 모듈 몫이다(1.10절).
        string[] moduleDirectories = [.. (allModules ?? modules).Where(module => !string.IsNullOrWhiteSpace(module.ModuleDirectory))
            .Select(module => context.PathInRoot(module.ModuleDirectory!)).Distinct(PathComparer)];
        ReflectionHeaderScan.ReadAhead(modules.Where(module => reachable.Contains(module.Name) && module.ImportedMetadata is null && !module.ThirdParty &&
            !string.IsNullOrWhiteSpace(module.ModuleDirectory)).Select(module => context.PathInRoot(module.ModuleDirectory!)), moduleDirectories, tree);
        var owners = new Dictionary<string, string>(PathComparer);
        var generated = new List<MetadataModule>();
        var reserved = new List<string>();
        var updated = new List<NativeModuleInput>();
        foreach (NativeModuleInput module in modules)
        {
            if (!reachable.Contains(module.Name))
            {
                updated.Add(module);
                continue;
            }

            if (module.Metadata.Count != 0)
            {
                throw new ArgumentException($"Module '{module.Name}': module rules do not declare Metadata; the build discovers reflection headers " +
                    "by their ROCKS_CLASS/ROCKS_STRUCT/ROCKS_ENUM markup (Docs/Design/ReflectionFoundations.ko.md section 1.10). Remove the list.");
            }

            IReadOnlyList<ReflectionHeader> discovered = Discover(context, module, moduleDirectories, tree);
            if (discovered.Count == 0)
            {
                if (CheckOrphanManifest(context, module) is string reservation)
                {
                    reserved.Add(reservation);
                }

                updated.Add(module);
                continue;
            }

            string directory = InsideRoot(context, module.ModuleDirectory!, $"Module '{module.Name}' ModuleDirectory");
            string manifest = Path.Combine(directory, module.Name + ".rocksids.json");
            ValidateManifest(context, manifest, module.Name, resolved);
            var headers = new List<MetadataHeader>();
            foreach (ReflectionHeader found in discovered)
            {
                ValidateSpelling(module.Name, found.Include);
                MetadataHeader header = ResolveHeader(context, module, found, resolved);
                if (!owners.TryAdd(header.Path, module.Name))
                {
                    // 같은 모듈이 같은 물리 헤더를 다른 철자로 다시 찾으면(겹친 include 디렉터리) 처음 것만 쓴다.
                    if (NameComparer.Equals(owners[header.Path], module.Name))
                    {
                        continue;
                    }

                    throw new ArgumentException($"Metadata '{found.Include}': duplicate input ownership; modules '{owners[header.Path]}' and '{module.Name}' resolve to '{header.Path}'.");
                }

                headers.Add(header);
            }

            string generatedRoot = Path.Combine(context.OutputDirectory, "Generated", module.Name);
            string generatedPublic = Path.Combine(generatedRoot, "Public");
            string generatedPrivate = Path.Combine(generatedRoot, "Private");
            // IDE 계획(Docs/Design/ProjectFiles.ko.md 8.1절)은 출력에 쓰지 않는다. 경로만 정한다.
            if (createDirectories)
            {
                PathProbe.EnsureDirectory(generatedPublic);
                PathProbe.EnsureDirectory(generatedPrivate);
            }

            string descriptor = Path.Combine(context.OutputDirectory, "Metadata", module.Name + MetadataModule.DescriptorSuffix);
            var layout = new MetadataModule(module.Name, manifest, headers, generatedPublic, generatedPrivate,
                Path.Combine(generatedRoot, MetadataModule.SourceDirectoryName), descriptor);
            generated.Add(layout);
            // 타입별 생성 소스(본문)와 모듈 생성 소스(등록 함수 정의)를 이 모듈의 리플렉션 생성 소스로 더한다. 경로는 모듈 이름과 헤더
            // 철자로 정해지므로 생성 전에 넣을 수 있고, 파일은 메타 생성이 게시한 뒤에 있다(액션 그래프가 그때 존재를 확인한다). 손으로 쓴
            // Sources와 섞지 않는다 — 이 목록이 진입점의 자기 타입 표지(ROCKS_MODULE_TYPES)를 정한다
            // (Docs/Design/ReflectionGeneratedSources.ko.md 6.3절, Docs/Design/ModuleLoader 3.10절). 이 소스의 컴파일이 실패하면 빌드가
            // 컴파일러 출력 뒤에 붙일 안내문도 함께 넣는다(7절 — 본문 계약 위반은 빌드의 compile action이 잡는다).
            updated.Add(module with
            {
                PublicIncludeDirectories = headers.Any(header => !header.Private)
                    ? [.. module.PublicIncludeDirectories, generatedPublic]
                    : module.PublicIncludeDirectories,
                PrivateIncludeDirectories = headers.Any(header => header.Private)
                    ? [.. module.PrivateIncludeDirectories, generatedPrivate]
                    : module.PrivateIncludeDirectories,
                ReflectionSources = [.. module.ReflectionSources, .. layout.ReflectionSources],
                ReflectionSourceFailureNote = ReflectionSourceFailureNote(module.Name),
                Metadata = [.. headers.Select(header => header.Include)]
            });
        }

        List<ShaderParameterModule> shaderParameters = AddShaderParameterModules(context, updated, reachable, createDirectories, tree);
        CheckGeneratedSpellings(generated);
        AddModuleEntrySources(updated, generated);
        var plan = new MetadataPlan(updated, generated, reserved) { ShaderParameters = shaderParameters };
        CheckShadowing(plan, reachable, resolved, tree);
        return plan;
    }

    // 도달 모듈 가운데 셰이더 파라미터 구조체 헤더(ROCKS_SHADER_PARAMETERS 표지)를 가진 모듈을 찾고, 그 생성 C++ 헤더의 include 루트를 모듈
    // include 디렉터리에 더한다(원본이 public이면 public — Docs/Design/ShaderSystem 16.2절 SSD51).
    private static List<ShaderParameterModule> AddShaderParameterModules(BuildContext context, List<NativeModuleInput> updated,
        HashSet<string> reachable, bool createDirectories, SourceTreeSnapshot tree)
    {
        var found = new List<ShaderParameterModule>();
        for (int index = 0; index < updated.Count; ++index)
        {
            NativeModuleInput module = updated[index];
            // 서드파티 모듈에는 표지가 없다(Discover와 같다). 그 헤더 수천 개는 미리 읽지도 않는다.
            if (!reachable.Contains(module.Name) || module.ThirdParty || string.IsNullOrWhiteSpace(module.ModuleDirectory))
            {
                continue;
            }

            string directory = context.PathInRoot(module.ModuleDirectory!);
            IReadOnlyList<ReflectionHeader> headers = ReflectionHeaderScan.DiscoverShaderParameters(directory, module.PublicIncludeDirectories,
                module.PrivateIncludeDirectories, tree);
            if (headers.Count == 0)
            {
                continue;
            }

            var layout = new ShaderParameterModule(module.Name,
                [.. headers.Select(header => new MetadataHeader(DirectoryPath.Full(header.Path), header.Include, header.Private))],
                Path.Combine(context.OutputDirectory, "Generated", module.Name, "ShaderParameters"));
            if (createDirectories)
            {
                PathProbe.EnsureDirectory(layout.Include);
            }

            found.Add(layout);
            updated[index] = module with
            {
                PublicIncludeDirectories = headers.Any(header => !header.Private)
                    ? [.. module.PublicIncludeDirectories, layout.Include]
                    : module.PublicIncludeDirectories,
                PrivateIncludeDirectories = headers.Any(header => header.Private)
                    ? [.. module.PrivateIncludeDirectories, layout.Include]
                    : module.PrivateIncludeDirectories
            };
        }

        return found;
    }

    /// <summary>build·test·sdk·game 명령의 옵션 이름이다: on이면 MetaCompiler가 게시 전에 생성 소스도 컴파일한다(--verify-sources).</summary>
    public const string VerifySourcesOption = "verify-metadata-sources";

    /// <summary>
    /// 리플렉션 생성 소스의 compile action이 실패했을 때 컴파일러 출력 뒤에 붙는 안내문이다(Docs/Design/ReflectionGeneratedSources.ko.md 7절).
    /// 빌드는 스키마 모델이 없어 원본 위치 안내를 만들지 못하므로 생성 소스의 위치 주석을 가리키고, 게시 전에 생성 소스까지 검증해
    /// 원본 위치를 알려 주는 재실행 방법을 적는다.
    /// </summary>
    public static string ReflectionSourceFailureNote(string module) =>
        $"note: RMC3000: generated metadata contract rejected by Clang (reflection generated source of module '{module}').\n" +
        "note: The failing code was generated by Rocks.MetaCompiler; the '// <header>:<line> <Type>::<member>' comment above the reported line names the reflected declaration.\n" +
        "hint: Fix constructor/destructor noexcept, CLASS/PROPERTY access and GENERATED_BODY friendship there. " +
        $"Rerun the same command with --{VerifySourcesOption} on to have Rocks.MetaCompiler compile the generated sources before publishing (--verify-sources) and report the original source locations.";

    /// <summary>진입점 생성 TU의 파일 이름 접미사다(<c>&lt;모듈&gt;.ModuleEntry.cpp</c>).</summary>
    public const string ModuleEntrySuffix = ".ModuleEntry.cpp";

    /// <summary>
    /// 손으로 쓴 소스와 규칙 생성 소스가 없는 메타데이터 모듈(CoreTypeBindings 등)에 진입점 TU를 더한다(Docs/Design/ModuleLoader
    /// 3.10절). 리플렉션 생성 소스가 있으므로 진입점 모듈(<see cref="ModuleTables.EntryModules"/>)이고, 모듈 로더가 그 타입을 등록하려면
    /// 진입 기술이 필요하다. 진입점이 없어도 되는 모듈(서드파티, 모듈 표 제공 모듈에 닿지 않는 모듈)에는 더하지 않는다 — 빌드가
    /// ROCKS_MODULE_NAME을 정의하지 않아 진입점 매크로가 컴파일되지 않는다.
    /// </summary>
    private static void AddModuleEntrySources(List<NativeModuleInput> updated, IReadOnlyList<MetadataModule> generated)
    {
        var byName = new Dictionary<string, NativeModuleInput>(NameComparer);
        foreach (NativeModuleInput module in updated)
        {
            byName.TryAdd(module.Name, module);
        }

        HashSet<string> entries = ModuleTables.EntryModules(byName);
        var metadataModules = new HashSet<string>(generated.Select(module => module.Name), NameComparer);
        for (int index = 0; index < updated.Count; ++index)
        {
            NativeModuleInput module = updated[index];
            if (!metadataModules.Contains(module.Name) || !entries.Contains(module.Name) ||
                module.Sources.Count != 0 || module.GeneratedSources.Count != 0)
            {
                continue;
            }

            updated[index] = module with { GeneratedSources = [ModuleEntrySource(module.Name)] };
        }
    }

    /// <summary>진입점 생성 TU 하나다. 기본 모듈 구현으로 진입점을 정의하고, 빌드가 정의한 ROCKS_MODULE_TYPES=1이 자기 타입 함수를 싣는다.</summary>
    internal static NativeGeneratedSource ModuleEntrySource(string module)
    {
        var text = new StringBuilder();
        text.Append("// Generated by Rocks.Build. Do not edit.\n");
        text.Append(CultureInfo.InvariantCulture,
            $"// Module entry point of metadata module {module}, which has no hand-written sources (Docs/Design/ModuleLoader section 3.10).\n");
        text.Append("#include <Core/Module/ModuleEntry.h>\n\n");
        text.Append(CultureInfo.InvariantCulture, $"ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, {module})\n");
        return new NativeGeneratedSource(module + ModuleEntrySuffix, text.ToString());
    }

    /// <summary>roots에서 의존 관계(링크 의존과 DynamicModules)로 도달하는 모듈 이름이다. 없는 모듈은 이름과 함께 거부한다.</summary>
    public static HashSet<string> Reachable(IEnumerable<string> roots, IReadOnlyDictionary<string, NativeModuleInput> byName) =>
        // 실행 중 적재 모듈(DynamicModules)도 빌드하므로 메타데이터 대상이다(Docs/Design/ModuleLoader 3.8절).
        LinkClosure.Reachable(roots, byName, (name, from) =>
            throw new ArgumentException($"Module '{from ?? "target"}' depends on unknown module '{name}'."));

    /// <summary>
    /// ActionGraph와 같은 include 검색 순서다: 자기 public, 자기 private, 컴파일 환경에 보이는 의존 모듈 public(후위 순서 —
    /// ModuleVisibility, Docs/Design/BuildTargets 3.5절).
    /// </summary>
    public static IReadOnlyList<string> IncludeOrder(NativeModuleInput module, IReadOnlyDictionary<string, NativeModuleInput> byName)
    {
        List<NativeModuleInput> dependencies = ModuleVisibility.Of(module, byName, (name, from) =>
            throw new ArgumentException($"Module '{from}' depends on unknown module '{name}'."));
        return module.PublicIncludeDirectories.Concat(module.PrivateIncludeDirectories)
            .Concat(dependencies.SelectMany(dependency => dependency.PublicIncludeDirectories))
            .Select(path => DirectoryPath.Full(path)).Distinct(PathComparer).ToArray();
    }

    /// <summary>
    /// 중간 디렉터리의 symlink도 해소한다. 별칭으로 같은 헤더를 두 번 등록하는 실수를 감지한다. resolved를 주면 이미 해소한 앞부분
    /// (해소된 디렉터리 + 구성 요소 철자 → 해소 결과)을 다시 묻지 않는다 — 배치 계산 한 번 안에서 헤더마다 같은 디렉터리 사슬을
    /// 구성 요소마다 Exists·ResolveLinkTarget으로 다시 풀던 비용이다(Docs/Design/BuildReuse 9.2절). 키는 철자 그대로(Ordinal)다 — 결과가
    /// 입력 철자의 대소문자를 지키므로.
    /// </summary>
    public static string Canonical(string path, ConcurrentDictionary<string, string>? resolved = null, int depth = 0)
    {
        if (depth > 40)
        {
            throw new IOException("Too many symbolic links: " + path);
        }

        string full = DirectoryPath.Full(path);
        if (resolved is not null && resolved.TryGetValue(full, out string? whole))
        {
            return whole;
        }

        string root = Path.GetPathRoot(full) ?? throw new IOException("Input path has no filesystem root: " + full);
        string current = root;
        foreach (string component in full[root.Length..].Split(
            [Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar], StringSplitOptions.RemoveEmptyEntries))
        {
            string candidate = Path.Combine(current, component);
            if (resolved is not null && resolved.TryGetValue(candidate, out string? known))
            {
                current = known;
                continue;
            }

            // 링크를 푸는 것은 구성 요소마다 부모 폴더를 연다. 링크가 아님을 이름으로 알 수 있으면 묻지 않는다.
            FileSystemInfo? entry = PathProbe.IsPlainEntry(candidate) ? null
                : PathProbe.IsDirectory(candidate) ? new DirectoryInfo(candidate)
                : PathProbe.IsFile(candidate) ? new FileInfo(candidate) : null;
            FileSystemInfo? target = entry?.ResolveLinkTarget(returnFinalTarget: true);
            string next = target is null ? candidate : Canonical(target.FullName, resolved, depth + 1);
            if (resolved is not null)
            {
                resolved[candidate] = next;
            }

            current = next;
        }

        current = DirectoryPath.Full(current);
        if (resolved is not null)
        {
            resolved[full] = current;
        }

        return current;
    }

    private static string InsideRoot(BuildContext context, string relative, string what)
    {
        string full = context.PathInRoot(relative);
        string fromRoot = Path.GetRelativePath(context.RootDirectory, full);
        if (Path.IsPathRooted(fromRoot) || fromRoot.Split('/', '\\').Any(part => part == ".."))
        {
            throw new ArgumentException($"{what} must be inside the project root: {relative}");
        }

        return full;
    }

    private static void ValidateSpelling(string module, string include)
    {
        if (string.IsNullOrWhiteSpace(include) || Path.IsPathRooted(include) || include.IndexOfAny(['"', '\r', '\n', '<', '>', '\\', ':']) >= 0 ||
            include.Split('/').Any(part => part.Length == 0 || part is "." or "..") || !include.EndsWith(".h", StringComparison.Ordinal))
        {
            throw new ArgumentException($"Module '{module}' Metadata '{include}': include must be a relative forward-slash .h spelling.");
        }

        if (include.EndsWith(".module.h", StringComparison.OrdinalIgnoreCase) || include.EndsWith(".generated.h", StringComparison.OrdinalIgnoreCase))
        {
            throw new ArgumentException($"RMC2005: Module '{module}' Metadata '{include}': the .module.h and .generated.h suffixes are reserved for generated headers.");
        }
    }

    // 모듈의 리플렉션 헤더를 표지로 찾는다(Docs/Design/ReflectionFoundations.ko.md 1.10절). SDK 모듈(ImportedMetadata — 미리 생성된
    // descriptor)과 서드파티 모듈은 찾지 않는다. 표지 헤더가 빌드가 찾지 않는 자리에 있으면 그 타입이 조용히 빠지므로 거부한다:
    // - ModuleDirectory가 있으면 모듈 폴더 전체(시험·빌드 출력·서드파티 폴더와 그 안의 다른 모듈 폴더 제외)에서 include 디렉터리 밖의 표지
    //   헤더 — 생성 헤더가 원본을 포함할 철자가 없다(RMC2003 — 리플렉션 선언이 모듈 입력에 없다).
    // - ModuleDirectory가 없으면 프로젝트 루트 안 include 디렉터리의 표지 헤더 — 명세 위치를 정할 수 없다(RMC2100).
    private static IReadOnlyList<ReflectionHeader> Discover(BuildContext context, NativeModuleInput module, IReadOnlyList<string> moduleDirectories,
        SourceTreeSnapshot tree)
    {
        if (module.ImportedMetadata is not null || module.ThirdParty)
        {
            return [];
        }

        IReadOnlyList<string> includes = [.. module.PublicIncludeDirectories, .. module.PrivateIncludeDirectories];
        if (string.IsNullOrWhiteSpace(module.ModuleDirectory))
        {
            // 루트 안이지만 빌드 출력(생성 헤더)과 서드파티(외부 라이브러리 헤더 — 표지가 없고 크다)는 훑지 않는다.
            string root = DirectoryPath.Full(context.RootDirectory);
            string output = DirectoryPath.Full(context.OutputDirectory);
            foreach (string include in includes.Select(Path.GetFullPath).Where(include => IsUnder(include, root) && !IsUnder(include, output) &&
                !include.Split(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar).Contains("ThirdParty", StringComparer.OrdinalIgnoreCase)))
            {
                // 다른 모듈 폴더 안의 헤더는 그 모듈 몫이다(시험 실행 파일 모듈이 Core/Source/Runtime 같은 상위 폴더를 include로 둔다).
                if (ReflectionHeaderScan.MarkedOutside(include, [], moduleDirectories, tree) is { Count: > 0 } stray)
                {
                    throw new ArgumentException($"RMC2100: Module '{module.Name}' has reflection header '{stray[0]}' but no ModuleDirectory " +
                        "(the identity manifest location); set ModuleDirectory in its rules (Docs/Design/ReflectionFoundations.ko.md section 1.10).");
                }
            }

            return [];
        }

        string directory = InsideRoot(context, module.ModuleDirectory, $"Module '{module.Name}' ModuleDirectory");
        IReadOnlyList<string> nested = [.. moduleDirectories.Where(other => !PathComparer.Equals(other, directory) && IsUnder(other, directory))];
        IReadOnlyList<string> outside = ReflectionHeaderScan.MarkedOutside(directory, includes, nested, tree);
        if (outside.Count != 0)
        {
            throw new ArgumentException($"RMC2003: Module '{module.Name}': reflection header '{outside[0]}' is not under the module's include " +
                "directories, so the build does not scan it and its generated header could not include it; move it to Public/ " +
                "(Docs/Design/ReflectionFoundations.ko.md section 1.10).");
        }

        return ReflectionHeaderScan.Discover(directory, module.PublicIncludeDirectories, module.PrivateIncludeDirectories, tree);
    }

    // path가 directory 자신이거나 그 아래인가다.
    private static bool IsUnder(string path, string directory)
    {
        string prefix = directory.EndsWith(Path.DirectorySeparatorChar) ? directory : directory + Path.DirectorySeparatorChar;
        return PathComparer.Equals(path, directory) || path.StartsWith(prefix, OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal);
    }

    // 찾은 헤더의 정규 경로(symlink 해석)가 프로젝트 루트 안인지 확인한다.
    private static MetadataHeader ResolveHeader(BuildContext context, NativeModuleInput module, ReflectionHeader found,
        ConcurrentDictionary<string, string> resolved)
    {
        string canonical = Canonical(found.Path, resolved);
        string fromRoot = Path.GetRelativePath(Canonical(context.RootDirectory, resolved), canonical);
        if (Path.IsPathRooted(fromRoot) || fromRoot.Split('/', '\\').Any(part => part == ".."))
        {
            throw new ArgumentException($"Module '{module.Name}' Metadata '{found.Include}': source must resolve inside the project root.");
        }

        return new(canonical, found.Include, found.Private);
    }

    // 명세 경로 규칙: 루트 안, 제외 디렉터리 밖, symlink 아님, 출력 디렉터리 밖. history 검사는 접미사로 찾는다.
    private static void ValidateManifest(BuildContext context, string manifest, string module, ConcurrentDictionary<string, string> resolved)
    {
        if (!PathProbe.IsFile(manifest))
        {
            throw new ArgumentException($"RMC2100: Module '{module}' has Metadata but no identity manifest at '{manifest}'. Create it with the identity authoring tool (Rocks.MetaCompiler ids add).");
        }

        string relative = Path.GetRelativePath(context.RootDirectory, manifest);
        string[] parts = relative.Replace('\\', '/').Split('/');
        var excluded = new HashSet<string>([".git", "out", "bin", "obj", "__pycache__"], PathComparer);
        if (parts.Any(excluded.Contains) || (parts.Length >= 2 && PathComparer.Equals(parts[0], "Build") &&
            (PathComparer.Equals(parts[1], "Artifacts") || PathComparer.Equals(parts[1], "Cache"))))
        {
            throw new ArgumentException($"Identity manifest '{relative}' must not be inside a generated or excluded directory.");
        }

        string canonical = Canonical(manifest, resolved);
        if (!PathComparer.Equals(DirectoryPath.Full(relative, Canonical(context.RootDirectory, resolved)), canonical))
        {
            throw new ArgumentException($"Identity manifest '{relative}' cannot use symbolic link paths.");
        }

        string fromOutput = Path.GetRelativePath(DirectoryPath.Full(context.OutputDirectory), manifest);
        if (!Path.IsPathRooted(fromOutput) && !fromOutput.Split('/', '\\').Any(part => part == ".."))
        {
            throw new ArgumentException($"Identity manifest '{relative}' must be outside the output directory.");
        }
    }

    // Metadata가 없는 모듈의 명세는 활성 항목이 없을 때만 허용한다(은퇴 항목만 남은 명세는 ID 예약이다). 허용한
    // 명세 경로를 돌려준다 — 명세 집합 검증(ids verify-set)에 넣어 예약된 ID의 재사용을 막는다.
    private static string? CheckOrphanManifest(BuildContext context, NativeModuleInput module)
    {
        if (string.IsNullOrWhiteSpace(module.ModuleDirectory) || module.ImportedMetadata is not null)
        {
            return null;
        }

        string manifest = Path.Combine(context.PathInRoot(module.ModuleDirectory), module.Name + ".rocksids.json");
        if (!PathProbe.IsFile(manifest))
        {
            return null;
        }

        using JsonDocument document = JsonDocument.Parse(File.ReadAllBytes(manifest));
        bool active = document.RootElement.TryGetProperty("entries", out JsonElement entries) && entries.EnumerateArray()
            .Any(entry => !entry.TryGetProperty("retired", out JsonElement retired) || retired.ValueKind != JsonValueKind.True);
        if (active)
        {
            throw new ArgumentException($"RMC2102: Module '{module.Name}' has no reflection headers (no ROCKS_CLASS/ROCKS_STRUCT/ROCKS_ENUM markup in its include directories) but its identity manifest '{manifest}' has active entries. Restore the reflected declarations or retire/move the entries (ids retire, ids move).");
        }

        return manifest;
    }

    // 생성 철자(원본 철자 + .generated.h)는 타깃 전체에서 대소문자 무시로 유일해야 한다.
    private static void CheckGeneratedSpellings(IReadOnlyList<MetadataModule> generated)
    {
        var seen = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (MetadataModule module in generated)
        {
            foreach (MetadataHeader header in module.Headers)
            {
                string spelling = (header.Private ? "private:" + module.Name + ":" : "") + header.Include;
                if (!seen.TryAdd(spelling, module.Name))
                {
                    throw new ArgumentException($"RMC2005: generated header spelling '{header.Include}' collides between modules '{seen[spelling]}' and '{module.Name}' (case-insensitive).");
                }
            }
        }
    }

    // 생성 헤더는 원본을 같은 철자로 포함한다. 그 철자를 쓰는 모든 모듈의 검색 순서에서 같은 파일이어야 한다.
    private static void CheckShadowing(MetadataPlan plan, HashSet<string> reachable, ConcurrentDictionary<string, string> resolved,
        SourceTreeSnapshot tree)
    {
        var byName = plan.Modules.ToDictionary(module => module.Name, NameComparer);
        // 생성 모듈 × 소비 모듈 × 헤더 × include 디렉터리(수백 개)를 하나씩 묻지 않는다. 철자마다 그 파일이 있는 디렉터리(보통 하나나 둘)를 한 번
        // 찾아 두고, 소비 모듈의 검색 순서에서 가장 앞선 것을 고른다(Docs/Design/ReflectionHeaderParser.ko.md HP7c). 파일이 있는지는 부모
        // 디렉터리의 이름 목록으로 본다.
        IncludeSearch[] consumers = [.. plan.Modules.Where(module => reachable.Contains(module.Name))
            .Select(module => new IncludeSearch(module, IncludeOrder(module, byName)))];
        string[] includes = [.. consumers.SelectMany(consumer => consumer.Order).Distinct(PathComparer)];
        // include 디렉터리의 목록을 나란히 읽어 둔다. 생성 루트는 하위 폴더까지 물으므로 그 아래도 읽는다.
        HashSet<string> generatedRoots = plan.Generated.SelectMany(owner => new[] { owner.GeneratedPublic, owner.GeneratedPrivate })
            .Select(path => DirectoryPath.Full(path)).ToHashSet(PathComparer);
        tree.ReadAhead(includes, (directory, _, _) => generatedRoots.Contains(directory));
        var holders = new IncludeHolders(includes, tree);
        var canonical = new Dictionary<string, string>(PathComparer);
        string CanonicalOf(string path)
        {
            if (!canonical.TryGetValue(path, out string? value))
            {
                value = Canonical(path, resolved);
                canonical[path] = value;
            }

            return value;
        }

        foreach (MetadataModule owner in plan.Generated)
        {
            foreach (IncludeSearch search in consumers)
            {
                NativeModuleInput consumer = search.Module;
                bool self = NameComparer.Equals(consumer.Name, owner.Name);
                if (!self && !DependsOn(consumer, owner.Name, byName))
                {
                    continue;
                }

                foreach (MetadataHeader header in owner.Headers.Where(header => self || !header.Private))
                {
                    string? found = search.First(holders.Of(header.Include)) is int first ? Path.Combine(search.Order[first], header.Include) : null;
                    if (found is null || !PathComparer.Equals(CanonicalOf(found), header.Path))
                    {
                        throw new ArgumentException($"RMC1001: module '{consumer.Name}' resolves '{header.Include}' to '{found ?? "<not found>"}' instead of the reflected header '{header.Path}' of module '{owner.Name}'. Remove or rename the shadowing header.");
                    }

                    CheckGeneratedShadow(search, owner, header.Include[..^2] + ".generated.h", header.Private ? owner.GeneratedPrivate : owner.GeneratedPublic, holders);
                }

                // 모듈 생성 헤더도 생성 루트보다 앞선 디렉터리의 같은 철자 파일에 가려지면 안 된다.
                if (owner.Headers.Any(header => !header.Private))
                {
                    CheckGeneratedShadow(search, owner, $"{owner.Name}/{owner.Name}.module.generated.h", owner.GeneratedPublic, holders);
                }

                if (self && owner.Headers.Any(header => header.Private))
                {
                    CheckGeneratedShadow(search, owner, $"{owner.Name}/{owner.Name}.private.module.generated.h", owner.GeneratedPrivate, holders);
                }
            }
        }
    }

    // 생성 철자는 검색 순서에서 그 생성 루트보다 앞선 디렉터리에 같은 철자 파일이 없어야 한다(작성자 디렉터리의 낡은
    // .generated.h가 생성 헤더를 가리지 않게).
    private static void CheckGeneratedShadow(IncludeSearch search, MetadataModule owner, string spelling, string root, IncludeHolders holders)
    {
        if (search.First(holders.Of(spelling)) is int first && !(search.IndexOf(DirectoryPath.Full(root)) <= first))
        {
            throw new ArgumentException($"RMC1001: module '{search.Module.Name}' resolves generated header '{spelling}' of module '{owner.Name}' to " +
                $"'{Path.Combine(search.Order[first], spelling)}' before the generated root. Remove the stale or shadowing file.");
        }
    }

    // 소비 모듈 하나의 include 검색 순서다.
    private sealed class IncludeSearch(NativeModuleInput module, IReadOnlyList<string> order)
    {
        // IncludeOrder는 같은 디렉터리를 두 번 넣지 않는다.
        private readonly Dictionary<string, int> indexes = order.Select((directory, index) => (directory, index))
            .ToDictionary(pair => pair.directory, pair => pair.index, PathComparer);

        public NativeModuleInput Module { get; } = module;

        public IReadOnlyList<string> Order { get; } = order;

        // 검색 순서에서 directory의 자리다. 순서에 없으면 null이다.
        public int? IndexOf(string directory) => indexes.TryGetValue(directory, out int index) ? index : null;

        // directories 가운데 검색 순서에서 가장 앞선 것의 자리다. 순서에 하나도 없으면 null이다.
        public int? First(IReadOnlyList<string> directories)
        {
            int? first = null;
            foreach (string directory in directories)
            {
                if (IndexOf(directory) is int index && !(first <= index))
                {
                    first = index;
                }
            }

            return first;
        }
    }

    // include 철자마다 그 파일이 있는 include 디렉터리를 찾는다. 찾은 것은 기억한다.
    private sealed class IncludeHolders(IEnumerable<string> directories, SourceTreeSnapshot tree)
    {
        private readonly string[] all = [.. directories];

        // 철자의 디렉터리 부분("Base/Private" 등) → 그 하위 디렉터리가 있는 include 디렉터리와 그 목록.
        private readonly Dictionary<string, (string Directory, SourceDirectory Listing)[]> parents = new(PathComparer);

        private readonly Dictionary<string, string[]> spellings = new(PathComparer);

        public IReadOnlyList<string> Of(string spelling)
        {
            if (spellings.TryGetValue(spelling, out string[]? found))
            {
                return found;
            }

            string parent = Path.GetDirectoryName(spelling) ?? "";
            if (!parents.TryGetValue(parent, out var listings))
            {
                string[] parts = parent.Split([Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar], StringSplitOptions.RemoveEmptyEntries);
                listings = [.. all.Select(directory => (directory, Listing: Listing(directory, parts)))
                    .Where(pair => pair.Listing is not null).Select(pair => (pair.directory, pair.Listing!))];
                parents.Add(parent, listings);
            }

            string name = Path.GetFileName(spelling);
            found = [.. listings.Where(pair => pair.Listing.HasFile(name)).Select(pair => pair.Directory)];
            spellings.Add(spelling, found);
            return found;
        }

        // directory에서 parts를 차례로 내려간 디렉터리의 목록이다. 대부분의 include 디렉터리에는 첫 부분부터 없으므로 부모 목록에 있는
        // 이름만 내려간다(조합마다 파일 시스템에 묻지 않는다).
        private SourceDirectory? Listing(string directory, string[] parts)
        {
            SourceDirectory? listing = Listing(directory);
            foreach (string part in parts)
            {
                if (listing is null || (part is not ("." or "..") && !listing.HasDirectory(part)))
                {
                    return null;
                }

                directory = Path.Combine(directory, part);
                listing = Listing(directory);
            }

            return listing;
        }

        // 없거나 읽을 수 없는 디렉터리는 null이다. File.Exists가 그 안의 파일을 없다고 보는 것과 같다.
        private SourceDirectory? Listing(string directory)
        {
            try
            {
                return tree.Directory(directory);
            }
            catch (Exception error) when (error is UnauthorizedAccessException or IOException)
            {
                return null;
            }
        }
    }

    // module의 컴파일 환경에 target 모듈이 보이는지다(생성 헤더 해석 — "도달"이 아니라 "보임", Docs/Design/BuildTargets 3.5절).
    private static bool DependsOn(NativeModuleInput module, string target, IReadOnlyDictionary<string, NativeModuleInput> byName) =>
        ModuleVisibility.Sees(module, target, byName);
}
