using System.Security;
using System.Text.Json;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

// SystemLibraries·Frameworks는 정적 라이브러리가 요구하는 플랫폼 링크 의존이다. 외부 게임의 최종 링크가 같은 선언을
// 받아야 하므로 SDK에 함께 담는다(NativeModuleInput과 같은 의미·검증). Descriptor·IdentityManifest는 리플렉션 헤더가
// 있는 모듈의 descriptor(<M>.rocksmeta.json)와 identity 명세의 SDK 상대 경로다(없으면 둘 다 null). 게임 빌드는 이 모듈을
// 다시 생성하지 않고 descriptor를 import하며 명세를 명세 집합 검증에 넣는다. ProvidesBuildInfo는 NativeModuleInput과 같은 표지다
// (엔진 Core — 게임 실행 파일이 이 모듈에 닿으면 빌드가 BuildInfo 정의 TU를 더한다). ProvidesModuleTable·ThirdParty도 NativeModuleInput과 같은
// 표지다(Docs/Design/ModuleLoader 3.9절 — 게임 실행 파일의 모듈 표가 SDK 모듈의 진입점을 참조하고 서드파티 모듈은 뺀다).
// 손으로 쓴 소스가 없던 메타데이터 모듈(CoreTypeBindings 등)의 라이브러리도 진입점 TU를 담으므로 다른 모듈과 같은 판정을 받는다
// (3.10절). SDK는 생성 소스 자체는 싣지 않는다(생성 헤더와 라이브러리만). DynamicModules는 NativeModuleInput과 같은 실행 중 적재 모듈
// 목록이다(3.8절 — 게임 실행 파일이 SDK 모듈을 링크하면 그 동적 모듈도 링크하고 모듈 표에 싣는다). LoadingPhase(단계 이름 —
// Descriptors.LoadingPhase)·ProvidesLaunch는 NativeModuleInput과 같은 칸이다(3.11절 — 게임 실행 파일의 모듈 표가 SDK 모듈의 단계로 단계
// 순서·부트 모듈 검사를 소스 빌드와 같게 한다). PublicDependencies·PrivateDependencies는 NativeModuleInput과 같은 두 의존 목록이다
// (Docs/Design/BuildTargets 3.5절 — 게임 빌드가 같은 공개 환경 규칙으로 컴파일 환경을 만든다). HasGlobalState는 NativeModuleInput과
// 같은 서드파티 표지다(3.8절 BD29 — 게임 모듈이 SDK의 전역 상태 서드파티를 직접 의존하면 소비 모듈이 둘이 되어 거부된다). Type은
// 모듈 type 이름(Descriptors.ModuleType)이다(3.3절 BS2b — 게임 빌드가 SDK 모듈도 타깃·구성의 type 검사를 받는다).
public sealed record SdkModule(string Name, string[] Includes, string[] Defines, string[] PublicDependencies, string[] PrivateDependencies,
    string[] Libraries,
    string[] SystemLibraries, string[] Frameworks, string? Descriptor, string? IdentityManifest, bool ProvidesBuildInfo,
    bool ProvidesModuleTable, bool ThirdParty, string? SharedPchHeader, string[] DynamicModules, string? LoadingPhase,
    bool ProvidesLaunch, bool HasGlobalState, string? Type);

// SDK를 만든 엔진 버전이다(Build/Build.version 값 — 그 파일은 SDK에 복사하지 않는다, Docs/Design/ReflectionFoundations.ko.md 8.2절).
// 게임 빌드는 저장소 파일을 읽지 않고 이 값만 쓴다(BuildInfo 생성 TU·.rocksproject engineVersion 대조). 위치 record는 JSON에서 빠진
// 인자를 null로 채우므로 칸을 int?로 두고 Verify가 null·범위·0.0을 직접 검사한다.
public sealed record SdkEngineVersion(int? Major, int? Minor, int? Patch);

// 구성 하나의 Editor 변형이다(Docs/Design/RocksStrata 30.4절 1 — STD122). Editor 타깃(Modular, Editor 매크로 조합)의 빌드 출력을
// Configurations/<구성>/Editor/ 아래에 빌드 출력 모양(bin·lib·Plugins·Metadata)으로 싣는다. Executable·ModuleManifest는 실행 파일과 실행 파일
// manifest의 SDK 상대 경로다. BuildId·EngineVersion·ToolchainFingerprint는 실행 파일 manifest의 머리 값이고, MaxOrder는 실행 파일·플러그인
// manifest 행 order의 최대값이다(게임 Editor 타깃의 프로젝트 manifest가 그다음 번호부터 매긴다 — 30.4절 3). Modules는 게임 Editor 빌드가 링크할
// 모듈 선언이다(include는 한 벌 Editor/Headers/, 라이브러리는 Windows import 라이브러리·macOS 공유 라이브러리). Plugins는 실행 파일 manifest의
// plugins 목록 그대로다(Editor 타깃이 지은 엔진 플러그인 — 게임 Editor 빌드가 프로젝트 manifest의 root "Engine" 항목으로 싣는다, 30.4절 4).
// EnginePlugins는 SdkConfiguration의 같은 칸과 같지만 늘 있다.
public sealed record SdkEditorVariant(string Target, string Executable, string ModuleManifest, string BuildId, string EngineVersion,
    string ToolchainFingerprint, int MaxOrder, SdkModule[] Modules, SdkEditorPlugin[] Plugins, SdkPlugin[] EnginePlugins);

// Editor 변형 실행 파일 manifest의 플러그인 항목 하나다. Manifest는 실행 파일 manifest 폴더 기준 상대 경로(../Plugins/…)다.
public sealed record SdkEditorPlugin(string Name, string Manifest);

// 설치 SDK 구성 하나의 Server 변형이다(Docs/Design/BuildTargets 3.7절 BS7b). Target은 만든 엔진 타깃 이름, Modules는 클라이언트 코드를 뺀 정적
// 라이브러리의 모듈 선언이다(라이브러리·descriptor는 <c>Configurations/&lt;구성&gt;/Server/</c> 아래, include는 Game 변형과 같은 한 벌 Headers/).
// Excluded는 이 변형에 들어갈 종류지만 싣지 않은 엔진 런타임 모듈이다. EnginePlugins는 SdkConfiguration의 같은 칸과 뜻이 같다.
public sealed record SdkServerVariant(string Target, SdkModule[] Modules, SdkExcludedModule[] Excluded, SdkPlugin[]? EnginePlugins);

// SDK가 싣지 않은 엔진 모듈 하나다(Docs/Design/BuildTargets 3.14절 BD54). Reason은 모듈 규칙의 SdkExclusionReason이고, 이 모듈에 의존한 게임이 본다.
public sealed record SdkExcludedModule(string Name, string Reason);

// 변형 하나가 다루는 엔진 플러그인 하나다(Docs/Design/BuildTargets 3.14절 BD57). Modules는 실은 모듈(선언은 변형의 Modules에 있다), Schemas는 그 모듈의 스크립트
// 스키마 파일의 SDK 상대 경로다. 게임 빌드가 켠 플러그인의 것만 게임 출력으로 옮긴다. Excluded는 이 변형에 들어갈 종류지만 SdkExclusionReason으로 뺀 모듈이다.
// 종류나 플랫폼 때문에 빠진 모듈은 적지 않는다(게임 빌드가 기술자로 같은 판정을 한다).
public sealed record SdkPlugin(string Name, string[] Modules, string[] Schemas, SdkExcludedModule[] Excluded);

// 변형 하나가 실어야 할 것과 뺀 것이다. Modules는 싣는 모듈, Excluded와 EnginePlugins는 manifest의 같은 이름 칸이다(EnginePlugins의 Schemas는 배치가 채운다).
internal sealed record SdkContents(IReadOnlyList<NativeModuleInput> Modules, SdkExcludedModule[] Excluded, SdkPlugin[]? EnginePlugins);

// 설치 SDK의 구성 하나다(Docs/Design/ProjectFiles.ko.md 10.3절). Modules는 그 구성의 모듈 선언(라이브러리·descriptor는 그 구성 디렉터리 아래,
// include는 한 벌 Headers/), Files는 그 구성에만 있는 파일(Configurations/<구성>/ 아래 — 변형 파일 포함)의 SDK 상대 경로다. Editor·Server는 그
// 구성의 변형이다(없으면 null — sdk --variants에 그 이름이 없었다). Excluded는 Game 변형에 들어갈 종류지만 싣지 않은 엔진 런타임 모듈이다.
// EnginePlugins는 Game 변형이 다루는 엔진 플러그인이다. 엔진 플러그인을 싣지 않는 타깃으로 만든 SDK(시험용)면 null이다.
public sealed record SdkConfiguration(SdkModule[] Modules, string[] Files, SdkEditorVariant? Editor, SdkServerVariant? Server, SdkExcludedModule[] Excluded,
    SdkPlugin[]? EnginePlugins);

// Configurations는 구성 이름 → 구성이다. Files는 manifest를 뺀 SDK 전체 파일의 내용 해시다.
public sealed record SdkManifest(int Version, SdkEngineVersion? EngineVersion, Dictionary<string, SdkConfiguration> Configurations, string Platform,
    string Architecture, string CompilerIdentity, string SdkIdentity, Dictionary<string, string> Files);

public static class InstalledSdk
{
    // 2: SdkModule에 SystemLibraries·Frameworks 추가. 3: Descriptor·IdentityManifest 추가. 4: ProvidesBuildInfo 추가, AbiIdentity를
    // effective triple로 계산(B7 — B7 이전 SDK는 생성 TU의 Core/Build/BuildInfo.h include가 깨지는 대신 버전 불일치로 거부한다).
    // 5: EngineVersion {Major, Minor, Patch} 추가(엔진 버전 단일 출처 — 생성 TU의 CurrentEngineVersion 정의에 필요하다).
    // 6: SdkModule에 ProvidesModuleTable·ThirdParty 추가(게임 실행 파일의 모듈 표 — Docs/Design/ModuleLoader 3.2절).
    // 7: SdkModule에 ReflectionOnlyLibrary 추가. 손으로 쓴 소스가 없던 리플렉션 모듈이 모듈 생성 소스 때문에 라이브러리를 갖는다
    // (Docs/Design/ReflectionGeneratedSources.ko.md 6.3절 — 이전 SDK의 모듈 생성 헤더는 등록 함수를 inline으로 정의해 새 도구의 선언과
    // 맞지 않으므로 버전 불일치로 거부한다).
    // 8: ReflectionOnlyLibrary 제거. 메타데이터 모듈이 모두 진입점 모듈이 되고 진입 기술이 자기 타입 등록 함수를 싣는다
    // (Docs/Design/ModuleLoader 3.10절 — 이전 SDK의 그런 모듈 라이브러리에는 진입점이 없어 게임 모듈 표가 링크되지 않으므로
    // 버전 불일치로 거부한다).
    // 9: 타입별 생성 헤더가 본문을 정의하지 않고(선언·형질·inline Trace만 — 본문은 SDK 라이브러리에 든 타입별 생성 소스의 object다,
    // Docs/Design/ReflectionGeneratedSources.ko.md 5절) SdkModule에 SharedPchHeader가 더해졌다(공유 PCH 제공 모듈의 헤더 철자 —
    // Docs/Design/UnityBuildPch.ko.md 8.4절. 게임 빌드가 SDK 헤더로 공유 PCH를 자기 출력에 직접 만들고, 공유 정의는 Defines에서 다시
    // 계산한다). 이전 SDK는 생성 헤더가 본문을 inline으로 정의하고 동봉한 MetaCompiler가 타입별 생성 소스·정의 헤더 옵션
    // (--jobs·--definitions-header)을 모르므로 버전 불일치로 거부한다.
    // 10: SdkModule에 DynamicModules 추가(실행 중 적재 모듈 — Docs/Design/ModuleLoader 3.8절. 게임 실행 파일이 SDK 모듈을 링크하면
    // 그 동적 모듈도 함께 링크하고 모듈 표에 싣는다).
    // 11: SdkModule에 LoadingPhase·ProvidesLaunch 추가(로딩 단계 — Docs/Design/ModuleLoader 3.11절. 이전 SDK의 Core·ModuleLoader·
    // Launch는 단계가 없어 게임 실행 파일의 부트 모듈이 EarliestPossible에 시작하지 않으므로 버전 불일치로 거부한다).
    // 12: SdkModule의 Dependencies를 PublicDependencies·PrivateDependencies로 나눴다(Docs/Design/BuildTargets 3.5절 BS0 — 이전 SDK는
    // 두 목록이 없어 게임 빌드가 공개 환경을 계산할 수 없으므로 버전 불일치로 거부한다).
    // 13: SdkModule에 HasGlobalState 추가(Docs/Design/BuildTargets 3.8절 BS8c — 이전 SDK는 전역 상태 서드파티를 표시하지 않아 게임
    // 빌드가 단일 소비 검사를 할 수 없으므로 버전 불일치로 거부한다).
    // 14: 다중 구성 SDK. Configuration·Modules를 Configurations(구성 이름 → 모듈 선언·구성 파일 목록)로 바꾸고 구성마다 다른 파일을
    // Configurations/<구성>/ 아래에 둔다(Docs/Design/ProjectFiles.ko.md 10.3절 — 이전 SDK는 구성 목록이 없어 게임 솔루션이 구성을 알 수 없으므로
    // 버전 불일치로 거부한다).
    // 15: SdkModule에 Type 추가(Docs/Design/BuildTargets 3.3절 BS2b — 이전 SDK는 모듈 type이 없어 게임 빌드가 Developer 모듈의 Release
    // 도달 같은 type 검사를 할 수 없으므로 버전 불일치로 거부한다).
    // 16: SdkConfiguration에 Editor 변형 추가(Docs/Design/RocksStrata 30.4절 1 — 이전 SDK는 구성 칸 모양이 달라 엄격한 읽기가 실패하므로
    // 버전 불일치로 알린다).
    // 17: SdkEditorVariant에 Plugins 추가(Editor 타깃이 켠 엔진 플러그인 — Docs/Design/RocksStrata 30.4절 1·4, 게임 Editor 빌드가 프로젝트 manifest의
    // 엔진 항목을 쓴다. 이전 SDK는 목록이 없어 엔진 항목을 쓸 수 없으므로 버전 불일치로 알린다).
    // 18: SdkConfiguration에 Server 변형 추가(Docs/Design/BuildTargets 3.7절 BS7b — 이전 SDK는 구성 칸 모양이 달라 엄격한 읽기가 실패하므로 버전
    // 불일치로 알린다).
    // 19: Licenses/<Lib>/에 그 라이브러리의 manifest(ThirdParty.json)를 더한다(Docs/Design/Font/15-Ft7Design.ko.md 15.8절 — 게임 빌드가 고지 파일을
    // 만든다. 이전 SDK에는 없으므로 버전 불일치로 알린다).
    // 20: Game과 Server 변형이 엔진 런타임 모듈을 모두 싣고, SdkConfiguration과 SdkServerVariant에 Excluded(싣지 않은 모듈과 까닭)를 더했다(Docs/Design/
    // BuildTargets 3.14절 BD54 — 이전 SDK에는 월드와 렌더러가 없어 "모르는 모듈" 대신 버전 불일치로 알린다).
    // 21: 구성과 Server, Editor 변형에 EnginePlugins를 더했다(Docs/Design/BuildTargets 3.14절 BD57 — 이전 SDK에는 엔진 플러그인의 모듈이 없고 플러그인 모듈의
    // 스크립트 스키마가 엔진 모듈과 섞여 있어, 켠 플러그인만 고를 수 없으므로 버전 불일치로 알린다).
    internal const int ManifestVersion = 21;

    /// <summary>
    /// SDK 타깃에서 도달하는 모듈만 고른다. 규칙 로더는 모든 모듈 규칙을 읽으므로 타깃이 쓰지 않는(빌드되지 않은)
    /// 모듈까지 내보내려 하면 "built for this SDK target" 오류가 난다.
    /// </summary>
    public static IReadOnlyList<NativeModuleInput> Reachable(IReadOnlyList<NativeModuleInput> modules, IEnumerable<string> targets)
    {
        var byName = modules.ToDictionary(module => module.Name, StringComparer.OrdinalIgnoreCase);
        // 실행 중 적재 모듈도 SDK에 싣는다(게임 실행 파일이 함께 링크한다 — Docs/Design/ModuleLoader 3.8절).
        HashSet<string> reached = LinkClosure.Reachable(targets, byName);
        return modules.Where(module => reached.Contains(module.Name)).ToArray();
    }

    /// <summary>
    /// 제품(Game·Client·Server) 타깃의 실행 파일 옆에 서드파티 고지 파일을 쓰고 경로를 돌려준다(Docs/Design/Font/15-Ft7Design.ko.md 15.8절).
    /// 제품이 아니거나, 실행 파일이 없거나, 고지할 것이 없으면 null이다. compose는 들어간 모듈의 이름을 받아 내용을 만든다.
    /// </summary>
    internal static string? PublishNotices(TargetType type, string output, IReadOnlyList<NativeModuleInput> modules, IReadOnlyList<string> targets,
        Func<IReadOnlyCollection<string>, byte[]?> compose)
    {
        if (type is not (TargetType.Game or TargetType.Client or TargetType.Server))
        {
            return null;
        }

        IReadOnlyList<NativeModuleInput> linked = Reachable(modules, targets);
        return linked.Any(module => module.Kind == NativeModuleKind.Executable)
            ? ThirdPartyNotices.Publish(Path.Combine(output, "bin"), compose([.. linked.Select(module => module.Name)]))
            : null;
    }

    // SDK가 나를 수 있는 모듈인가다. 외부 prebuilt 라이브러리와 원시 link 인자는 ABI·배포 규칙이 정해지지 않아 거부한다. 원시 compile 인자는
    // 그 모듈 자기 번역 단위에만 쓰이고(소비 모듈에 전파되지 않는다 — 저장소 빌드와 같다) SDK는 이미 컴파일한 라이브러리를 나르므로 받는다
    // (서드파티 기술자 compileArguments — Sodium). 플랫폼 시스템 라이브러리·framework는 구조화된 선언이라 SDK manifest로 전달한다.
    private static void RequirePackageable(NativeModuleInput module)
    {
        if (module.PrebuiltLibraries.Count != 0 || module.AdditionalLinkArguments.Count != 0)
        {
            throw new NotSupportedException($"SDK module '{module.Name}' declares external libraries or custom link flags. Add an explicit SDK " +
                "packaging/ABI rule before exporting this module.");
        }
    }

    // 실행 파일 옆에 둘 파일이 있는 모듈은 정적 라이브러리 변형이 싣지 않는다(Docs/Design/BuildTargets 3.14절 BD55). 게임 빌드가 그 파일을 받을 길이 없어서,
    // 조용히 빠뜨리는 대신 멈춘다. Editor 변형은 빌드 출력의 bin을 그대로 실으므로 이 검사를 받지 않는다.
    private static void RequireNoRedistributables(NativeModuleInput module)
    {
        if (module.RedistributableFiles.Count != 0)
        {
            throw new NotSupportedException($"SDK module '{module.Name}' puts {module.RedistributableFiles.Count} files next to the executable " +
                "(RedistributableFiles), which the installed SDK does not carry. Declare SdkExclusionReason in the engine module that uses it, or add an SDK packaging " +
                "rule for the files (Docs/Design/BuildTargets section 3.14).");
        }
    }

    /// <summary>
    /// 이 타깃이 짓지 않은 엔진 런타임 모듈과 그 까닭이다(manifest의 Excluded). 엔진 런타임을 모두 짓는 타깃만 목록이 있다. 다른 타깃(시험용 작은 SDK)은 고른
    /// 모듈만 싣는 것이 일이라 비어 있다. carried는 SDK에 싣는 모듈이다.
    /// </summary>
    /// <exception cref="ArgumentException">뺀다고 선언한 모듈을 싣는 모듈이 의존해 함께 실린다. 그대로 내보내면 그 SDK로는 게임을 지을 수 없다.</exception>
    internal static SdkExcludedModule[] Excluded(TargetRules target, IReadOnlyList<NativeModuleInput> modules, IReadOnlyList<NativeModuleInput> carried)
    {
        if (!target.BuildAllRuntimeModules)
        {
            return [];
        }

        IReadOnlyList<NativeModuleInput> excluded = EngineRuntimeModules.ExcludedFrom(target.Kind, modules);
        if (excluded.FirstOrDefault(module => carried.Any(other => string.Equals(other.Name, module.Name, StringComparison.OrdinalIgnoreCase))) is { } both)
        {
            throw new ArgumentException($"Module {both.Name} declares SdkExclusionReason, but target {target.Name} still builds it because a module of the installed " +
                "SDK depends on it. Remove the dependency or the declaration (Docs/Design/BuildTargets section 3.14).");
        }

        return [.. excluded.Select(module => new SdkExcludedModule(module.Name, module.SdkExclusionReason!))];
    }

    /// <summary>
    /// 내보내는 타깃의 빌드 하나에서 SDK 변형이 싣고 뺄 것을 정한다. modules는 규칙의 모든 모듈, planned는 이 빌드의 모듈, roots는 빌드 근이다. 내보낼 수 없는
    /// 까닭을 모두 여기서 보므로, 빌드하기 전에 불러 거부를 먼저 알릴 수 있다.
    /// </summary>
    /// <exception cref="ArgumentException">내보낼 수 없는 타깃이거나(<see cref="RequireExportable"/>), 뺀다고 선언한 모듈을 이 타깃이 짓는다.</exception>
    /// <exception cref="NotSupportedException">SDK에 나를 규칙이 없는 라이브러리나 파일이 필요한 모듈이 있다.</exception>
    internal static SdkContents Contents(TargetRules target, DescriptorModuleSet plugins, IReadOnlyList<NativeModuleInput> modules,
        IReadOnlyList<NativeModuleInput> planned, IEnumerable<string> roots)
    {
        RequireExportable(target, plugins);
        IReadOnlyList<NativeModuleInput> carried = Reachable(planned, roots);
        var contents = new SdkContents(carried, Excluded(target, modules, carried), EnginePlugins(target, plugins, carried));
        foreach (NativeModuleInput module in carried.Where(module => module.Kind == NativeModuleKind.StaticLibrary))
        {
            RequirePackageable(module);
            if (target.Type != TargetType.Editor)
            {
                RequireNoRedistributables(module);
            }
        }

        return contents;
    }

    /// <summary>
    /// 타깃의 엔진 플러그인 설정이 설치 SDK에 맞는지 본다(Docs/Design/BuildTargets 3.9절 BD41, 3.14절 BD56). Game과 Server 변형의 타깃은 플러그인을 켜지 않는다. 켜는
    /// 것은 게임의 타깃이다. Editor 변형의 타깃은 켤 수 있지만, 프로젝트가 다른 플러그인도 켤 수 있게 모두 지어야 한다.
    /// </summary>
    /// <exception cref="ArgumentException">맞지 않는다.</exception>
    private static void RequireExportable(TargetRules target, DescriptorModuleSet plugins)
    {
        if (target.Type == TargetType.Editor)
        {
            if (!target.CarryAllEnginePlugins)
            {
                throw new ArgumentException($"Target {target.Name}: the target of the Editor variant must set CarryAllEnginePlugins, so that a project can enable " +
                    "any engine plugin (Docs/Design/BuildTargets section 3.14).");
            }
        }
        else if (plugins.EnabledPlugins.Count != 0)
        {
            throw new ArgumentException($"Target {target.Name}: the installed SDK carries engine plugins without enabling them, and each game enables its own; the " +
                $"export target enables {string.Join(", ", plugins.EnabledPlugins.Select(plugin => plugin.Name))}. Remove them from the target rule.");
        }
    }

    // 엔진 플러그인마다 이 변형이 실은 모듈과 뺀 모듈이다(이름 순). 엔진 플러그인을 모두 짓는 타깃만 목록이 있다(없으면 null).
    private static SdkPlugin[]? EnginePlugins(TargetRules target, DescriptorModuleSet plugins, IReadOnlyList<NativeModuleInput> carried)
    {
        if (!target.CarryAllEnginePlugins)
        {
            return null;
        }

        var declared = carried.Where(module => module.SdkExclusionReason is not null).Select(module => module.Name).ToHashSet(StringComparer.Ordinal);
        if (plugins.Modules.FirstOrDefault(module => module.FromPlugin && declared.Contains(module.Name)) is { } both)
        {
            throw new ArgumentException($"Module {both.Name} of plugin {both.OwnerName} declares SdkExclusionReason, but target {target.Name} enables the plugin and " +
                "builds it. Remove the plugin from the target rule or the declaration from the module (Docs/Design/BuildTargets section 3.14).");
        }

        return [.. plugins.Modules.Where(module => module.FromPlugin).GroupBy(module => module.OwnerName, StringComparer.Ordinal)
            .OrderBy(plugin => plugin.Key, StringComparer.Ordinal)
            .Select(plugin => new SdkPlugin(plugin.Key, [.. plugin.Where(module => module.Included).Select(module => module.Name)], [],
                [.. plugin.Where(module => module.SdkExcluded).Select(module => new SdkExcludedModule(module.Name, module.ExcludedReason!))]))];
    }

    // 실은 모듈의 스크립트 스키마 파일을 플러그인 항목에 채운다. schemas는 모듈 이름 → stage 기준 경로다.
    private static SdkPlugin[]? WithSchemas(SdkPlugin[]? plugins, ILookup<string, string> schemas) =>
        plugins is null ? null : [.. plugins.Select(plugin => plugin with { Schemas = [.. plugin.Modules.SelectMany(module => schemas[module])] })];

    /// <summary>
    /// 빌드한 구성 하나의 SDK 배치를 stage 디렉터리에 만든다(헤더·라이브러리·메타데이터·라이선스·도구·스크립트). 구성 사이 합치기와 manifest는
    /// <see cref="SdkAssembly"/>가 한다. 돌려주는 모듈 선언의 경로는 stage 기준이다.
    /// </summary>
    internal static (SdkModule[] Modules, SdkPlugin[]? EnginePlugins) StageConfiguration(string root, string stage, SdkContents contents,
        IReadOnlyList<MetadataModule> metadata, NativeBuildResult build)
    {
        (SdkModule[] packaged, SdkPlugin[]? plugins) = StageStaticModules(root, stage, "", contents, metadata, build);
        // 엔진 데이터와 플러그인 기술자는 어느 SDK에나 있는 Game 변형이 싣는다(Docs/Design/BuildTargets 3.14절). 게임 빌드가 기술자를 읽고, 게임이 설정을 읽는다.
        string[] runtimeLibraries = [.. StageEngineData(root, stage).Union(StageRuntimeDependencies(root, stage, contents.Modules), StringComparer.Ordinal)];
        // 고정 버전 외부 라이브러리의 라이선스 원문을 모두 함께 배포한다(BSD 계열은 바이너리 배포 시 고지 의무가 있다).
        // code 라이브러리는 모듈을 담을 때, 데이터 전용 라이브러리(예: Unicode UCD)는 파생물이 들어간 모듈(embeddedIn)을
        // 담을 때 복사하고, 시험 전용 데이터(embeddedIn 없음)는 배포하지 않는다. 경로는 Licenses/<Lib>/<원본 디렉터리 기준
        // 경로>라 이름이 같은 원문도 겹치지 않는다(ThirdPartyManifest.CopySdkLicenses).
        ThirdPartyManifest.CopySdkLicenses(root, stage, packaged.Select(module => module.Name).ToArray(), runtimeLibraries);
        // SDK 자체의 도구만으로 외부 게임 규칙을 빌드할 수 있어야 한다.
        foreach (var tool in new[] { "Rocks.Build.Cli", "Rocks.MetaCompiler" })
        {
            CopyTree(Path.GetDirectoryName(BuildCommand.HostTool(root, tool))!, Path.Combine(stage, "Tools", tool));
        }

        File.Copy(Path.Combine(root, "global.json"), Path.Combine(stage, "global.json"));
        // Visual Studio 진입 스크립트를 싣는다(Docs/Design/ProjectFiles.ko.md 12절). SDK 안에서는 rocks-sdk.json이 있어 도구를 빌드하지
        // 않는다(Build/Tools.ps1 SDK 모드).
        Directory.CreateDirectory(Path.Combine(stage, "Build"));
        foreach (string script in SdkScripts)
        {
            File.Copy(Path.Combine(root, "Build", script), Path.Combine(stage, "Build", script));
        }

        File.Copy(Path.Combine(root, ".clang-format"), Path.Combine(stage, ".clang-format"));
        // 프로젝트 템플릿을 싣는다(new-project가 SDK의 Templates/Game/<이름>에서 찾는다, Docs/Design/ProjectFiles.ko.md 11.5절).
        // 템플릿 디렉터리(Template.json이 있는 곳)의 빌드·IDE 산출물(out/·Saved/·점 디렉터리·최상위 *.slnx)은 싣지 않는다(11.6절).
        CopyTree(Path.Combine(root, "Templates"), Path.Combine(stage, "Templates"), TemplateOutput);
        return (packaged, plugins);
    }

    /// <summary>Server 변형의 구성 디렉터리 이름이다(<c>Configurations/&lt;구성&gt;/Server/</c>).</summary>
    internal const string ServerDirectory = "Server";

    /// <summary>
    /// Server 타깃(Monolithic, 클라이언트 코드 없음)의 빌드 하나를 Server 변형 배치로 stage에 만든다(Docs/Design/BuildTargets 3.7절 BS7b).
    /// 라이브러리·메타데이터·Sparks schema는 <c>Server/</c> 아래, 공개 헤더와 라이선스 원문은 Game 변형과 같은 경로다(<see cref="SdkAssembly"/>가
    /// 내용이 같은지 본다). 도구·템플릿·스크립트는 Game 변형이 싣는다. 돌려주는 변형의 경로는 stage 기준이다.
    /// </summary>
    internal static SdkServerVariant StageServerVariant(string root, string stage, string target, SdkContents contents,
        IReadOnlyList<MetadataModule> metadata, NativeBuildResult build)
    {
        (SdkModule[] packaged, SdkPlugin[]? plugins) = StageStaticModules(root, stage, ServerDirectory + "/", contents, metadata, build);
        string[] runtimeLibraries = StageRuntimeDependencies(root, stage, contents.Modules);
        ThirdPartyManifest.CopySdkLicenses(root, stage, packaged.Select(module => module.Name).ToArray(), runtimeLibraries);
        return new SdkServerVariant(target, packaged, contents.Excluded, plugins);
    }

    // Monolithic 빌드의 정적 라이브러리 모듈을 stage에 싣고 모듈 선언을 돌려준다. 공개 헤더는 Headers/<M>/<n>/, 라이브러리·메타데이터·Sparks
    // schema는 variantPrefix(Game은 빈 값, 그 밖은 "<변형>/") 아래다.
    private static (SdkModule[] Modules, SdkPlugin[]? EnginePlugins) StageStaticModules(string root, string stage, string variantPrefix, SdkContents contents,
        IReadOnlyList<MetadataModule> metadata, NativeBuildResult build)
    {
        var packaged = new List<SdkModule>();
        var schemas = new List<(string Module, string Path)>();
        foreach (var module in contents.Modules.Where(module => module.Kind == NativeModuleKind.StaticLibrary))
        {
            var includes = new List<string>();
            foreach (var directory in module.PublicIncludeDirectories)
            {
                var relative = $"Headers/{module.Name}/{includes.Count}";
                // 소스에서 빌드하는 서드파티는 소스 폴더가 공개 include 루트라(Docs/Design/BuildTargets 3.5절 BS3a) 번역 단위가 섞여 있다.
                // SDK는 라이브러리를 object로 싣고 헤더만 내보낸다.
                CopyTree(directory, Path.Combine(stage, relative), entry => File.Exists(entry) && SourceExtensions.Contains(Path.GetExtension(entry)));
                includes.Add(relative);
            }

            var libraries = new List<string>();
            if (build.ModuleOutputs.TryGetValue(module.Name, out var library))
            {
                var relative = $"{variantPrefix}Libraries/{Path.GetFileName(library)}";
                Directory.CreateDirectory(Path.Combine(stage, variantPrefix + "Libraries"));
                File.Copy(library, Path.Combine(stage, relative));
                libraries.Add(relative);
            }
            else if (module.Sources.Count != 0 || module.ReflectionSources.Count != 0)
            {
                throw new InvalidOperationException($"Module {module.Name} was not built for this SDK target.");
            }

            // 생성 public 헤더는 모듈의 public include 디렉터리라 위에서 Headers/<M>/로 복사되었다.
            // descriptor와 명세는 변형의 Metadata/<M>/로 내보낸다.
            string? descriptor = null;
            string? identityManifest = null;
            if (metadata.FirstOrDefault(item => item.Name == module.Name) is MetadataModule reflected)
            {
                if (!File.Exists(reflected.Descriptor))
                {
                    throw new InvalidOperationException($"Module {module.Name} has no generated metadata descriptor: {reflected.Descriptor}");
                }

                descriptor = $"{variantPrefix}Metadata/{module.Name}/{module.Name}.rocksmeta.json";
                identityManifest = $"{variantPrefix}Metadata/{module.Name}/{module.Name}.rocksids.json";
                Directory.CreateDirectory(Path.Combine(stage, variantPrefix + "Metadata", module.Name));
                File.Copy(reflected.Descriptor, Path.Combine(stage, descriptor));
                File.Copy(reflected.Manifest, Path.Combine(stage, identityManifest));
            }

            schemas.AddRange(StageBindingSchemas(root, stage, variantPrefix + SparksDirectory, module, metadata).Select(path => (module.Name, path)));

            // BuildInfo 표지 모듈은 생성 TU가 include하는 선언 헤더를 public include로 담아야 한다.
            if (module.ProvidesBuildInfo &&
                !includes.Any(relative => File.Exists(Path.Combine(stage, relative, "Core", "Build", "BuildInfo.h"))))
            {
                throw new InvalidOperationException($"SDK module '{module.Name}' provides BuildInfo but exports no Core/Build/BuildInfo.h.");
            }

            // 서드파티 소비자 정의(ConsumerDefines)는 라이브러리 자신의 compile에는 빠지지만, SDK에서는 라이브러리가 이미 빌드되어 있어
            // 소비자에게 공개 정의와 같다(BS3a).
            packaged.Add(new(module.Name, includes.ToArray(), [.. module.PublicDefines, .. module.ConsumerDefines],
                module.PublicDependencies.ToArray(), module.PrivateDependencies.ToArray(), libraries.ToArray(),
                module.SystemLibraries.ToArray(),
                module.Frameworks.ToArray(), descriptor, identityManifest, module.ProvidesBuildInfo, module.ProvidesModuleTable,
                module.ThirdParty, module.SharedPchHeader, module.DynamicModules.ToArray(), module.LoadingPhase.ToString(),
                module.ProvidesLaunch, module.HasGlobalState, module.Type.ToString()));
        }

        return ([.. packaged], WithSchemas(contents.EnginePlugins, schemas.ToLookup(schema => schema.Module, schema => schema.Path, StringComparer.Ordinal)));
    }

    /// <summary>Editor 변형의 구성 디렉터리 이름이다(<c>Configurations/&lt;구성&gt;/Editor/</c>·한 벌 헤더 <c>Editor/Headers/</c>).</summary>
    internal const string EditorDirectory = "Editor";

    /// <summary>
    /// 변형마다 Sparks 자료를 싣는 디렉터리 이름이다. 엔진 binding schema는 그 아래 <c>Schema/</c>에 평면으로 있다(SparksCli <c>--schema</c>는
    /// 하위 폴더를 보지 않는다 — Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.89절 f3-D4). 플러그인 모듈의 schema는 <c>Plugins/</c>에 따로 있다.
    /// </summary>
    internal const string SparksDirectory = "Sparks";

    // SparksDirectory 아래 binding schema 폴더의 이름이다.
    private const string SchemaDirectory = "Schema";

    // SparksDirectory 아래 플러그인 모듈의 binding schema 폴더다. 컴파일러가 SchemaDirectory를 폴더째 읽으므로, 게임이 켜지 않은 플러그인의 타입을 스크립트가 쓰지
    // 못하게 나눈다. 켠 플러그인의 것만 게임 빌드가 게임 출력의 Metadata/로 옮긴다(Docs/Design/BuildTargets 3.14절).
    private const string PluginSchemaDirectory = "Plugins";

    // 모듈 하나의 Sparks binding schema(리플렉션이 만든 <모듈>.sparkbind.json과 사람이 쓴 <모듈>.sparkbind.json5)를 싣고 stage 기준 경로를 돌려준다. 메타 단계가
    // 리플렉션 모듈마다 쓰므로(빈 types 포함) 없으면 계약 위반이다.
    private static List<string> StageBindingSchemas(string root, string stage, string variantSparks, NativeModuleInput module,
        IReadOnlyList<MetadataModule> metadata)
    {
        string folder = $"{variantSparks}/{(module.Plugin is null ? SchemaDirectory : PluginSchemaDirectory)}";
        var staged = new List<string>();
        if (metadata.FirstOrDefault(item => item.Name == module.Name) is { } reflected)
        {
            if (!File.Exists(reflected.BindingSchema))
            {
                throw new InvalidOperationException($"Module {module.Name} has no generated Sparks binding schema: {reflected.BindingSchema}");
            }

            string generated = $"{folder}/{module.Name}{MetadataModule.BindingSchemaSuffix}";
            Directory.CreateDirectory(Path.Combine(stage, folder));
            File.Copy(reflected.BindingSchema, Path.Combine(stage, generated));
            staged.Add(generated);
        }

        if (HostBindingSchemas.Stage(root, module, Path.Combine(stage, folder)))
        {
            staged.Add($"{folder}/{module.Name}{HostBindingSchemas.Suffix}");
        }

        return staged;
    }

    // Editor 변형이 빌드 출력에서 그대로 옮기는 디렉터리다(실행 파일 manifest의 ../Plugins/… 경로가 SDK 안에서도 통하게 출력 모양을 지킨다).
    // lib은 Windows import 라이브러리·서드파티 정적 라이브러리다(macOS 출력에는 없을 수 있다).
    internal static readonly string[] EditorOutputDirectories = ["bin", "lib", "Plugins"];

    // SDK 뿌리 Engine/ 아래로 싣는 엔진 데이터 디렉터리다(Strata가 실행 파일 위쪽에서 Engine/Config를 찾는다 — FindEngineDirectory).
    private static readonly string[] EngineDataDirectories = ["Config", "Content", "Shaders"];

    // 실행 중 자료 폴더가 놓여야 하는 엔진 폴더의 저장소 상대 접두다(SDK 루트의 Engine이 엔진 폴더다).
    private const string EngineDirectoryPrefix = "Engine/";

    // 엔진 플러그인에서 싣는 데이터 디렉터리다(기술자 .rocksplugin은 따로 싣는다).
    private static readonly string[] PluginDataDirectories = ["Config", "Content", "Shaders"];

    // 모듈 폴더에 있는 타입 id 파일 이름의 끝이다.
    private const string IdentityManifestSuffix = ".rocksids.json";

    /// <summary>
    /// 선행 타깃 파일(<paramref name="companions"/>)을 Editor 변형의 <paramref name="binaries"/>에 싣는다(Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.91절
    /// f3r-D1). 같은 이름이 이미 있으면 내용이 같을 때 하나로 받고, 다르면 두 출처(앞 동반 파일 또는 <paramref name="target"/> 빌드 출력)를 넣은 예외다.
    /// </summary>
    internal static void CopyCompanions(string binaries, IReadOnlyList<string> companions, string target)
    {
        var sources = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (string companion in companions)
        {
            string name = Path.GetFileName(companion);
            string destination = Path.Combine(binaries, name);
            if (File.Exists(destination))
            {
                if (Hashing.Sha256File(companion) == Hashing.Sha256File(destination))
                {
                    continue;
                }

                string earlier = sources.TryGetValue(name, out string? source) ? source : $"the {target} build output";
                throw new InvalidOperationException($"Editor variant: the companion file {companion} differs from the file of the same name from " +
                    $"{earlier}.");
            }

            File.Copy(companion, destination);
            sources[name] = companion;
        }
    }

    /// <summary>
    /// Editor 타깃(Modular, Editor 매크로 조합)의 빌드 출력 하나를 Editor 변형 배치로 stage에 만든다(Docs/Design/RocksStrata 30.4절 1). 출력의
    /// bin·lib·Plugins와 동반 실행 파일(선행 타깃 — ShaderCompileWorker)은 <c>Editor/</c> 아래로, 모듈 공개 헤더는 <c>Editor/Headers/</c>로,
    /// descriptor·명세는 <c>Editor/Metadata/</c>로, 엔진 데이터와 엔진 플러그인 기술자·데이터는 <c>Engine/</c>로 간다. 구성 디렉터리로 옮기는
    /// 일은 <see cref="SdkAssembly"/>가 한다. 돌려주는 변형의 경로는 stage 기준이다.
    /// </summary>
    internal static SdkEditorVariant StageEditorVariant(string root, string stage, string target, string output,
        IReadOnlyList<string> companionBinaries, SdkContents contents, IReadOnlyList<MetadataModule> metadata,
        NativeBuildResult build, NativePlatform platform, NativeConfiguration configuration)
    {
        foreach (string directory in EditorOutputDirectories)
        {
            string source = Path.Combine(output, directory);
            if (Directory.Exists(source))
            {
                CopyTree(source, Path.Combine(stage, EditorDirectory, directory));
            }
        }

        CopyCompanions(Path.Combine(stage, EditorDirectory, "bin"), companionBinaries, target);
        string manifestName = ModuleManifests.FileName(target, platform, configuration);
        string manifestPath = Path.Combine(output, "bin", manifestName);
        if (!File.Exists(manifestPath))
        {
            throw new InvalidOperationException($"Editor variant: target {target} wrote no module manifest {manifestName}; the Editor variant " +
                "needs a Modular target.");
        }

        (string buildId, string engineVersion, string fingerprint, int maxOrder, string executable, SdkEditorPlugin[] plugins) = ReadEditorManifest(manifestPath, output, target);
        var packaged = new List<SdkModule>();
        var schemas = new List<(string Module, string Path)>();
        foreach (var module in contents.Modules.Where(module => module.Kind == NativeModuleKind.StaticLibrary))
        {
            var includes = new List<string>();
            foreach (var directory in module.PublicIncludeDirectories)
            {
                var relative = $"{EditorDirectory}/Headers/{module.Name}/{includes.Count}";
                CopyTree(directory, Path.Combine(stage, relative), entry => File.Exists(entry) && SourceExtensions.Contains(Path.GetExtension(entry)));
                includes.Add(relative);
            }

            // 모듈 출력(Windows import 라이브러리·서드파티 정적 라이브러리, macOS 공유 라이브러리)은 위에서 옮긴 출력 디렉터리 안이어야 한다.
            var libraries = new List<string>();
            if (build.ModuleOutputs.TryGetValue(module.Name, out var library))
            {
                string relative = Path.GetRelativePath(output, library).Replace('\\', '/');
                if (!EditorOutputDirectories.Any(directory => relative.StartsWith(directory + "/", StringComparison.Ordinal)))
                {
                    throw new InvalidOperationException($"Editor variant: module {module.Name} output {library} is outside the bin, lib and Plugins " +
                        "folders of the build output.");
                }

                libraries.Add($"{EditorDirectory}/{relative}");
            }
            else if (module.Sources.Count != 0 || module.ReflectionSources.Count != 0)
            {
                throw new InvalidOperationException($"Module {module.Name} was not built for the Editor variant target {target}.");
            }

            string? descriptor = null;
            string? identityManifest = null;
            if (metadata.FirstOrDefault(item => item.Name == module.Name) is MetadataModule reflected)
            {
                if (!File.Exists(reflected.Descriptor))
                {
                    throw new InvalidOperationException($"Module {module.Name} has no generated metadata descriptor: {reflected.Descriptor}");
                }

                descriptor = $"{EditorDirectory}/Metadata/{module.Name}/{module.Name}.rocksmeta.json";
                identityManifest = $"{EditorDirectory}/Metadata/{module.Name}/{module.Name}.rocksids.json";
                Directory.CreateDirectory(Path.Combine(stage, EditorDirectory, "Metadata", module.Name));
                File.Copy(reflected.Descriptor, Path.Combine(stage, descriptor));
                File.Copy(reflected.Manifest, Path.Combine(stage, identityManifest));
            }

            schemas.AddRange(StageBindingSchemas(root, stage, $"{EditorDirectory}/{SparksDirectory}", module, metadata).Select(path => (module.Name, path)));

            packaged.Add(new(module.Name, includes.ToArray(), [.. module.PublicDefines, .. module.ConsumerDefines],
                module.PublicDependencies.ToArray(), module.PrivateDependencies.ToArray(), libraries.ToArray(),
                module.SystemLibraries.ToArray(),
                module.Frameworks.ToArray(), descriptor, identityManifest, module.ProvidesBuildInfo, module.ProvidesModuleTable,
                module.ThirdParty, module.SharedPchHeader, module.DynamicModules.ToArray(), module.LoadingPhase.ToString(),
                module.ProvidesLaunch, module.HasGlobalState, module.Type.ToString()));
        }

        // 엔진 데이터는 Game 변형이 싣는다. 이 변형의 모듈만 쓰는 실행 중 자료 폴더는 여기서 싣는다.
        string[] runtimeLibraries = StageRuntimeDependencies(root, stage, contents.Modules);
        // Editor 모듈(서드파티 포함)과 폴더째 나른 자료 라이브러리의 라이선스 원문이다. Game 변형과 같은 원문은 같은 경로·내용이라 합칠 때
        // 한 벌이 된다(SdkAssembly.Merge).
        ThirdPartyManifest.CopySdkLicenses(root, stage, packaged.Select(module => module.Name).ToArray(), runtimeLibraries);
        return new SdkEditorVariant(target, $"{EditorDirectory}/{executable}", $"{EditorDirectory}/bin/{manifestName}", buildId, engineVersion,
            fingerprint, maxOrder, [.. packaged], plugins,
            WithSchemas(contents.EnginePlugins, schemas.ToLookup(schema => schema.Module, schema => schema.Path, StringComparer.Ordinal))!);
    }

    // 실행 파일 manifest의 머리 값과 실행 파일·플러그인 manifest 행 order의 최대값, 호스트 행의 실행 파일(출력 기준 상대 경로)을 읽는다.
    private static (string BuildId, string EngineVersion, string Fingerprint, int MaxOrder, string Executable, SdkEditorPlugin[] Plugins) ReadEditorManifest(string manifestPath,
        string output, string target)
    {
        using JsonDocument document = JsonDocument.Parse(File.ReadAllText(manifestPath));
        JsonElement manifest = document.RootElement;
        string Text(JsonElement element, string name) =>
            element.TryGetProperty(name, out JsonElement value) && value.ValueKind == JsonValueKind.String && value.GetString() is { Length: > 0 } text
                ? text
                : throw new InvalidDataException($"Editor variant: module manifest {manifestPath} has no {name}.");

        int maxOrder = MaxOrder(manifest, manifestPath);
        string? host = null;
        foreach (JsonElement row in manifest.GetProperty("modules").EnumerateArray())
        {
            if (row.TryGetProperty("host", out JsonElement isHost) && isHost.ValueKind == JsonValueKind.True)
            {
                host = Text(row, "file");
            }
        }

        string binaries = Path.GetDirectoryName(manifestPath)!;
        var plugins = new List<SdkEditorPlugin>();
        foreach (JsonElement plugin in manifest.GetProperty("plugins").EnumerateArray())
        {
            plugins.Add(new(Text(plugin, "name"), Text(plugin, "manifest")));
            string pluginManifest = Path.GetFullPath(Path.Combine(binaries, Text(plugin, "manifest")));
            using JsonDocument pluginDocument = JsonDocument.Parse(File.ReadAllText(pluginManifest));
            maxOrder = Math.Max(maxOrder, MaxOrder(pluginDocument.RootElement, pluginManifest));
        }

        // 호스트 행의 file은 호스트 모듈 라이브러리다. 실행 파일은 bin의 타깃 이름 실행 파일이다(진입 스텁 — 부트 모듈만 import한다).
        if (host is null)
        {
            throw new InvalidDataException($"Editor variant: module manifest {manifestPath} has no host module row.");
        }

        string executable = OperatingSystem.IsWindows() ? target + ".exe" : target;
        if (!File.Exists(Path.Combine(output, "bin", executable)))
        {
            throw new InvalidDataException($"Editor variant: the executable {executable} is not next to {manifestPath}.");
        }

        return (Text(manifest, "buildId"), Text(manifest, "engineVersion"), Text(manifest, "toolchainFingerprint"), maxOrder, "bin/" + executable, [.. plugins]);
    }

    private static int MaxOrder(JsonElement manifest, string path)
    {
        int max = -1;
        foreach (JsonElement row in manifest.GetProperty("modules").EnumerateArray())
        {
            max = Math.Max(max, row.TryGetProperty("order", out JsonElement order) && order.TryGetInt32(out int value) ? value
                : throw new InvalidDataException($"Editor variant: a row of module manifest {path} has no order."));
        }

        return max;
    }

    // 빌드한 모듈이 선언한 실행 중 자료 폴더(NativeModuleInput.RuntimeDependencies)를 SDK의 같은 저장소 상대 경로로 복사하고, 그 가운데
    // 외부 라이브러리 폴더(ThirdParty.json이 있는 폴더)의 이름을 돌려준다(라이선스 원문 복사). 엔진 코드는 엔진 폴더 기준으로 읽으므로
    // 폴더는 Engine/ 아래여야 하고 있어야 한다.
    private static string[] StageRuntimeDependencies(string root, string stage, IReadOnlyList<NativeModuleInput> modules)
    {
        var libraries = new SortedSet<string>(StringComparer.Ordinal);
        foreach (string directory in modules.SelectMany(module => module.RuntimeDependencies).Distinct(StringComparer.Ordinal)
            .Order(StringComparer.Ordinal))
        {
            string source = Path.Combine(root, directory);
            if (!directory.StartsWith(EngineDirectoryPrefix, StringComparison.Ordinal) || !Directory.Exists(source))
            {
                string owners = string.Join(", ", modules.Where(module => module.RuntimeDependencies.Contains(directory)).Select(module => module.Name));
                throw new InvalidOperationException($"SDK module data: runtime dependency {directory} of {owners} must be an existing folder under " +
                    "Engine/ (engine code reads it relative to the engine directory).");
            }

            CopyTree(source, Path.Combine(stage, directory));
            if (File.Exists(Path.Combine(source, ThirdPartyManifest.FileName)))
            {
                libraries.Add(Path.GetFileName(source));
            }
        }

        return [.. libraries];
    }

    // 엔진 데이터(Engine/Config·Content·Shaders)와 엔진 플러그인의 기술자·데이터·타입 id 파일을 stage의 Engine/ 아래로 싣는다(한 벌 — 구성 사이 같아야 한다).
    // 함께 실은 서드파티 라이브러리 폴더의 이름을 돌려준다. 그 셰이더를 쓰는 모듈이 SDK에 없어도 원문을 나르므로 라이선스가 따라가야 한다.
    internal static string[] StageEngineData(string root, string stage)
    {
        var libraries = new SortedSet<string>(StringComparer.Ordinal);
        foreach (string directory in EngineDataDirectories)
        {
            CopyTree(Path.Combine(root, "Engine", directory), Path.Combine(stage, "Engine", directory));
        }

        // /ThirdParty/<이름> 셰이더 mount도 엔진 폴더 기준 같은 경로로 싣는다(ShaderSourceTree.h EngineThirdPartyShaderDirectories).
        foreach (string directory in EngineThirdPartyShaderSources.Directories)
        {
            CopyTree(Path.Combine(root, "Engine", directory), Path.Combine(stage, "Engine", directory));
            libraries.Add(directory.Split('/')[2]); // Source/ThirdParty/<라이브러리>/...
        }

        string plugins = Path.Combine(root, "Engine", "Plugins");
        foreach (string descriptor in Directory.EnumerateFiles(plugins, "*.rocksplugin", SearchOption.AllDirectories).Order(StringComparer.Ordinal))
        {
            string folder = Path.GetDirectoryName(descriptor)!;
            string relative = Path.GetRelativePath(root, folder);
            Directory.CreateDirectory(Path.Combine(stage, relative));
            File.Copy(descriptor, Path.Combine(stage, relative, Path.GetFileName(descriptor)));
            foreach (string data in PluginDataDirectories.Select(name => Path.Combine(folder, name)).Where(Directory.Exists))
            {
                CopyTree(data, Path.Combine(stage, relative, Path.GetFileName(data)));
            }

            // 에디터가 끈 플러그인의 타입을 알아보는 데 쓴다. 짓지 않는 모듈의 것도 싣는다(Docs/Design/BuildTargets 3.14절 BD60).
            string modules = Path.Combine(folder, "Source");
            foreach (string module in Directory.Exists(modules) ? Directory.GetDirectories(modules).Order(StringComparer.Ordinal) : Enumerable.Empty<string>())
            {
                string name = Path.GetFileName(module) + IdentityManifestSuffix;
                if (File.Exists(Path.Combine(module, name)))
                {
                    string target = Path.Combine(stage, Path.GetRelativePath(root, module));
                    Directory.CreateDirectory(target);
                    File.Copy(Path.Combine(module, name), Path.Combine(target, name));
                }
            }
        }

        return [.. libraries];
    }

    // SDK가 싣는 Visual Studio 진입 스크립트다(Build/ 아래 같은 이름).
    private static readonly string[] SdkScripts = ["IdeBuild.bat", "IdeBuild.ps1", "Tools.ps1", "GenerateProjectFiles.ps1"];

    /// <summary>
    /// <c>--sdk</c>가 없으면 게임 프로젝트의 <c>.rocksproject</c> 연결로 등록 SDK를 골라 넣는다(Docs/Design/ProjectFiles.ko.md 10.1절).
    /// 호환 후보는 manifest 판·플랫폼·아키텍처·컴파일러 ABI가 이 컴퓨터의 도구 모음과 맞는 SDK다(구성은 빌드가 따로 본다).
    /// </summary>
    internal static async Task ResolveSdkOptionAsync(Dictionary<string, string> options, CancellationToken cancellationToken,
        bool anyConfiguration = false)
    {
        if (options.ContainsKey("sdk"))
        {
            return;
        }

        string project = Path.GetFullPath(options["project"]);
        string[] descriptors = Directory.GetFiles(project, "*" + DescriptorReader.ProjectExtension, SearchOption.TopDirectoryOnly);
        if (descriptors.Length != 1)
        {
            throw new ArgumentException($"The game project root must contain exactly one {DescriptorReader.ProjectExtension} file (found {descriptors.Length}).");
        }

        ProjectDescriptor descriptor = DescriptorReader.ReadProject(descriptors[0]);
        NativeToolchain toolchain = await NativeToolchains.DiscoverAsync(options.GetValueOrDefault("compiler"), cancellationToken);
        // 프로젝트 파일 생성은 구성 하나를 빌드하지 않으므로 구성 조건 없이 고른다(Docs/Design/ProjectFiles.ko.md 10.4절).
        NativeConfiguration? configuration = anyConfiguration ? null : BuildCommand.Configuration(options);
        string sdk = SdkAssociation.Resolve(descriptor, SdkRegistries.Default(), path => Incompatibility(path, toolchain, configuration));
        Console.WriteLine($"Installed SDK: {sdk} ({(descriptor.EngineAssociation is null ? "engineVersion " + descriptor.EngineVersion : "engineAssociation")}).");
        options["sdk"] = sdk;
    }

    /// <summary>
    /// Visual Studio 빌드(<c>ROCKS_IDE_BUILD=1</c>)에서, 프로젝트에 <c>engineAssociation</c>이 있으면 그것이 해석하는 SDK가 프로젝트 파일의
    /// <c>--sdk</c>와 같은지 본다(Docs/Design/ProjectFiles.ko.md 10.4절). 다르면 연결을 바꾼 뒤 다시 만들지 못한 낡은 프로젝트 파일이다 — 옛 SDK로
    /// 조용히 빌드하지 않고 다시 만들라고 알린다. 연결이 없으면(등록부 선택) 보지 않는다.
    /// </summary>
    private static void RequireCurrentProjectFiles(Dictionary<string, string> options)
    {
        if (Environment.GetEnvironmentVariable("ROCKS_IDE_BUILD") != "1")
        {
            return;
        }

        string project = Path.GetFullPath(options["project"]);
        string[] descriptors = Directory.GetFiles(project, "*" + DescriptorReader.ProjectExtension, SearchOption.TopDirectoryOnly);
        if (descriptors.Length != 1 || DescriptorReader.ReadProject(descriptors[0]) is not { EngineAssociation: not null } descriptor)
        {
            return;
        }

        string associated;
        try
        {
            associated = SdkAssociation.Resolve(descriptor, SdkRegistries.Default(), _ => null);
        }
        catch (ArgumentException error)
        {
            throw new ArgumentException($"The Visual Studio project files are stale: {error.Message} Next: run Build/GenerateProjectFiles.ps1 -Project " +
                $"\"{project}\".", error);
        }

        if (!SdkRegistries.SamePath(associated, options["sdk"]))
        {
            throw new ArgumentException($"The Visual Studio project files are stale: {descriptor.FilePath} associates {associated}, but the project " +
                $"files build with {options["sdk"]}. Next: run Build/GenerateProjectFiles.ps1 -Project \"{project}\".");
        }
    }

    /// <summary>
    /// 이 SDK를 이 컴퓨터의 도구 모음으로 요청 구성을 빌드하는 데 쓸 수 없는 이유다(쓸 수 있으면 null). Verify의 호환 조건(manifest 판·구성·
    /// 플랫폼·아키텍처·ABI)이고, 파일 목록·내용 검사는 고른 SDK에만 Verify가 한다.
    /// </summary>
    internal static string? Incompatibility(string sdk, NativeToolchain toolchain, NativeConfiguration? configuration)
    {
        string manifestText = File.ReadAllText(Path.Combine(sdk, "rocks-sdk.json"));
        int? version = ManifestVersionOf(manifestText);
        if (version != ManifestVersion)
        {
            return $"SDK manifest version {(version?.ToString(System.Globalization.CultureInfo.InvariantCulture) ?? "missing")}, these tools need {ManifestVersion}";
        }

        SdkManifest? manifest;
        try
        {
            manifest = JsonSerializer.Deserialize<SdkManifest>(manifestText);
        }
        catch (JsonException error)
        {
            return "unreadable manifest: " + error.Message;
        }

        if (manifest is null)
        {
            return "empty manifest";
        }

        string architecture = System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture.ToString();
        return manifest.Configurations is null || manifest.Configurations.Count == 0 ||
            (configuration is not null && !manifest.Configurations.ContainsKey(configuration.Value.ToString()))
            ? (configuration is null ? "no configurations" : $"no {configuration} configuration (has {Names(manifest)})")
            : manifest.Platform != toolchain.Platform.ToString() ? $"platform {manifest.Platform}, this computer builds {toolchain.Platform}"
            : manifest.Architecture != architecture ? $"architecture {manifest.Architecture}, this computer is {architecture}"
            : manifest.CompilerIdentity != toolchain.AbiIdentity || manifest.SdkIdentity != toolchain.AbiIdentity
                ? "exported with another compiler or native SDK ABI than this computer's toolchain"
                : null;
    }

    public static async Task<int> BuildGameAsync(Dictionary<string, string> options, CancellationToken cancellationToken)
    {
        // 값이 틀린 빌드 방식 옵션은 출력을 만들기 전에 거부한다.
        _ = CompileStoreSettings.FromEnvironment(Directory.GetCurrentDirectory(), options.GetValueOrDefault(BuildCommand.CompileStoreOption));
        foreach (string mode in BuildCommand.BuildModeOptions.Where(mode => mode is not (BuildCommand.TimingOption or BuildCommand.CompileStoreOption)))
        {
            BuildCommand.Switch(options, mode);
        }

        BuildCommand.Timing(options);
        bool requireVerified = ToolchainCheck.RequireVerified(options.GetValueOrDefault(ToolchainCheck.RequireVerifiedOption));

        // --sdk가 없으면 .rocksproject의 SDK 연결로 등록 SDK를 고른다(Docs/Design/ProjectFiles.ko.md 10.1절).
        await ResolveSdkOptionAsync(options, cancellationToken);
        RequireCurrentProjectFiles(options);
        var sdk = PathSpelling.OnDisk(Path.GetFullPath(options["sdk"]));
        var project = PathSpelling.OnDisk(Path.GetFullPath(options["project"]));
        // 기본 출력은 --output이 없을 때만 계산한다(기본 타깃은 .rocksproject를 읽는다).
        var output = PathSpelling.OnDisk(Path.GetFullPath(options.TryGetValue("output", out string? given) ? given
            : GameProjectLayout.DefaultOutput(project, options.GetValueOrDefault("target") ?? GameProjectLayout.DefaultTarget(project), BuildCommand.Configuration(options))));
        if (Inside(sdk, output) || Inside(sdk, project) || Inside(output, project) || Inside(output, sdk))
        {
            throw new ArgumentException("Game output cannot overlap or contain the project or installed SDK.");
        }

        Directory.CreateDirectory(output);
        await using var invocationLock = await OutputInvocationLock.AcquireAsync(output, cancellationToken);
        var started = BeginGameEvidence(output, sdk, project);
        // 앞 실행의 PASS 보고서가 이번 실패를 성공으로 보이게 하지 않는다. 네이티브 출력 자체는 보존한다.
        // 파일 하나 컴파일(--files)은 빌드 보고서를 바꾸지 않는다.
        if (!options.ContainsKey(SingleFileCommand.Option))
        {
            BuildCommand.WritePendingReport(output, "Current game build has not completed.");
        }

        var status = "FAIL";
        string? failure = null;
        var toolchainRecord = new GameToolchainRecord();
        try
        {
            var result = await BuildGameCoreAsync(options, requireVerified, toolchainRecord, cancellationToken);
            // 파일 하나 컴파일은 빌드가 아니므로 PASS가 아니다(Docs/Design/ProjectFiles.ko.md 7.4절).
            status = options.ContainsKey(SingleFileCommand.Option) ? (result == 0 ? "SINGLE-FILE" : "FAIL") : result == 0 ? "PASS" : "FAIL";
            return result;
        }
        catch (Exception error)
        {
            failure = error.Message;
            throw;
        }
        finally
        {
            AtomicFile.WriteIfChanged(Path.Combine(output, "game-build-evidence.json"), JsonSerializer.Serialize(new
            {
                status,
                startedUtc = started,
                finishedUtc = DateTime.UtcNow,
                sdk,
                project,
                toolchainVerified = toolchainRecord.Verified,
                stlClangCheck = toolchainRecord.StlClangCheck,
                error = failure
            }, BuildCommand.JsonOptions));
        }
    }

    // 게임 evidence에 남길 도구 모음 확인 결과다(build-evidence와 같은 toolchainVerified·stlClangCheck — Docs/Design/ClangVersionSupport.ko.md
    // 6.2절). discovery 전에 실패하면 비어 있다.
    private sealed class GameToolchainRecord
    {
        public bool? Verified { get; set; }

        public string? StlClangCheck { get; set; }
    }

    public static DateTime BeginGameEvidence(string output, string sdk, string project)
    {
        var started = DateTime.UtcNow;
        AtomicFile.WriteIfChanged(Path.Combine(output, "game-build-evidence.json"), JsonSerializer.Serialize(new
        {
            status = "RUNNING",
            startedUtc = started,
            finishedUtc = (DateTime?)null,
            sdk,
            project,
            error = (string?)null
        }, BuildCommand.JsonOptions));
        return started;
    }

    private static async Task<int> BuildGameCoreAsync(Dictionary<string, string> options, bool requireVerified, GameToolchainRecord toolchainRecord,
        CancellationToken cancellationToken)
    {
        // 받은 경로는 디스크에 있는 철자로 맞춘다(Docs/Design/UnityBuildPch.ko.md 4.4절).
        var sdk = PathSpelling.OnDisk(Path.GetFullPath(options["sdk"]));
        var project = PathSpelling.OnDisk(Path.GetFullPath(options["project"]));
        var configuration = BuildCommand.Configuration(options);
        var output = PathSpelling.OnDisk(Path.GetFullPath(options.TryGetValue("output", out string? given) ? given
            : GameProjectLayout.DefaultOutput(project, options.GetValueOrDefault("target") ?? GameProjectLayout.DefaultTarget(project), configuration)));
        if (Inside(sdk, output) || Inside(sdk, project) || Inside(output, project) || Inside(output, sdk))
        {
            throw new ArgumentException("Game output cannot overlap or contain the project or installed SDK.");
        }

        var toolchain = await NativeToolchains.DiscoverAsync(options.GetValueOrDefault("compiler"), cancellationToken);
        if (NativeToolchains.EnvironmentNotice(toolchain) is string notice)
        {
            Console.WriteLine(notice);
        }

        // 확인 결과를 evidence 기록에 먼저 남긴 뒤 검증 요구를 적용한다(실패도 game-build-evidence.json에 FAIL로 남는다).
        toolchainRecord.Verified = toolchain.ToolchainVerified;
        toolchainRecord.StlClangCheck = toolchain.StlClangCheck;
        if (ToolchainCheck.Enforce(toolchain, requireVerified) is string rejected)
        {
            throw new ArgumentException(rejected);
        }

        if (!requireVerified && ToolchainCheck.Notice(toolchain) is string unverified)
        {
            Console.WriteLine(unverified);
        }

        // SDK 내용은 빌드마다 한 번만 해시한다. 끝 검사는 그때 기록한 (크기, 수정 시각)과 파일 목록을 다시 본다(Docs/Design/ProjectFiles.ko.md 10.3절).
        var verified = VerifyStamped(sdk, configuration, toolchain);
        var manifest = verified.Manifest;
        SdkConfiguration sdkConfiguration = manifest.Configurations[configuration.ToString()];
        Directory.CreateDirectory(output);
        Directory.CreateDirectory(Path.Combine(output, "Generated"));
        var initialProject = GameInputSnapshot.Capture(project, output, sdk, []);
        // 프로젝트 기술자(UE .uproject 대응)가 빌드할 모듈·플러그인·플랫폼을 정한다. 입력 snapshot 뒤에 읽어
        // 빌드 중 기술자 변경을 최종 검사가 잡게 하고, 규칙을 컴파일하기 전에 기술자 오류를 먼저 알린다. 기술자·규칙·SDK 모듈 해석은 게임
        // 프로젝트 파일 생성과 같은 함수다(GamePlanning, Docs/Design/ProjectFiles.ko.md 10.4절).
        var engineVersion = EngineVersionOf(manifest);
        var projectDescriptor = GamePlanning.Descriptor(project, engineVersion);
        // 플러그인 기술자 검증은 규칙을 읽기 전에 한다. 켤 플러그인과 모듈 해석은 타깃 종류·타깃 플러그인 참조가 필요하므로 규칙 로드 뒤다
        // (Docs/Design/BuildTargets BD24, 3.9절).
        var availablePlugins = PluginCatalog.Discover([Path.Combine(project, "Plugins")]);
        // 입력 snapshot과 같은 제외 규칙으로 찾는다(점 디렉터리·out/·Saved/ 아래 사본을 규칙으로 컴파일하지 않는다, 10.6절).
        string? rulesPath = await GamePlanning.CompileRulesAsync(Path.Combine(output, "Rules"), GameProjectLayout.RuleFiles(project, output, sdk), sdk,
            toolchain, cancellationToken);
        if (rulesPath is null)
        {
            return 1;
        }

        var context = new BuildContext(project, output, toolchain.Platform, toolchain.Architecture, configuration, sdk);
        var rules = RuleLoader.Load(rulesPath, (options.GetValueOrDefault("target") ?? GameProjectLayout.DefaultTarget(project)), context);
        // 게임 규칙의 선행 타깃은 SDK가 싣는 프로그램 타깃이 있어야 한다(Docs/Design/BuildTargets 3.11절 — 후속).
        if (rules.Target.PrerequisiteTargets.Count != 0)
        {
            throw new ArgumentException($"Target {rules.Target.Name}: game builds against an installed SDK do not build prerequisite targets yet " +
                "(Docs/Design/BuildTargets section 3.11).");
        }

        GameLayout layout = GamePlanning.Layout(rules, projectDescriptor, availablePlugins, context, toolchain, configuration, sdk, sdkConfiguration,
            createDirectories: true);
        if (layout.EnginePluginNotice is { } pluginNotice)
        {
            Console.WriteLine(pluginNotice);
        }

        if (rules.Target.ScriptPolicies.ReleaseNotice(rules.Target.Name, rules.Target.Kind, configuration) is { } scriptNotice)
        {
            Console.WriteLine(scriptNotice);
        }

        string[] targets = layout.Targets;
        var plan = layout.Metadata;
        var declaredInputs = GameInputSnapshot.DeclaredInputs(context, plan);
        var initialDeclared = GameInputSnapshot.Capture(project, output, sdk, declaredInputs);
        // 메타 단계 세션(Docs/Design/BuildReuse 2장 — 도구 ID는 SDK의 MetaCompiler 디렉터리다).
        MetadataSession metaSession = MetadataSession.Create(context, toolchain,
            CompileStoreSettings.FromEnvironment(project, options.GetValueOrDefault(BuildCommand.CompileStoreOption)));
        var metadata = await MetadataRunner.GenerateAsync(context, toolchain, plan, rules.Target,
            Path.Combine(sdk, "Tools/Rocks.MetaCompiler/Rocks.MetaCompiler.dll"), cancellationToken, targets,
            jobs: BuildCommand.Jobs(options), verifySources: BuildCommand.VerifyMetadataSources(options), session: metaSession);
        if (metadata != 0)
        {
            metaSession.Finish(succeeded: false);
            return 1;
        }

        // 셰이더 파라미터 구조체(Docs/Design/ShaderSystem 16.2절 SSD49 — 게임 모듈은 /Project 가상 루트).
        int shaderParameters = await ShaderParameterRunner.GenerateAsync(context, toolchain, plan, rules.Target,
            Path.Combine(sdk, "Tools/Rocks.MetaCompiler/Rocks.MetaCompiler.dll"), cancellationToken, gameProject: true, session: metaSession);
        metaSession.Finish(shaderParameters == 0);
        if (shaderParameters != 0)
        {
            return 1;
        }

        // 파일 하나 컴파일(Docs/Design/ProjectFiles.ko.md 7.4절): 상대 경로는 게임 디렉터리 기준이다.
        if (options.TryGetValue(SingleFileCommand.Option, out string? files))
        {
            return await SingleFileCommand.RunAsync(GamePlanning.Request(toolchain, configuration, project, output, plan.Modules, targets, sdk, engineVersion,
                BuildCommand.Jobs(options), rules.Target.Kind, rules.Target.ScriptPolicies, layout.Editor), files, project, cancellationToken, SingleFileCommand.GameTargets(project, sdk, rulesPath, rules.Target.Name,
                projectDescriptor, availablePlugins, toolchain, configuration, sdkConfiguration, engineVersion));
        }

        var result = await new NativeBuildEngine().BuildAsync(GamePlanning.Request(toolchain, configuration, project, output, plan.Modules, targets, sdk,
            engineVersion, BuildCommand.Jobs(options), rules.Target.Kind, rules.Target.ScriptPolicies, layout.Editor) with
        {
            Unity = BuildCommand.Switch(options, BuildCommand.UnityOption),
            Pch = BuildCommand.Switch(options, BuildCommand.PchOption),
            Adaptive = BuildCommand.Switch(options, BuildCommand.AdaptiveOption),
            Timing = BuildCommand.Timing(options),
            TimingLabel = rules.Target.Name,
            InputMemo = metaSession.Memo,
            CompileStore = CompileStoreSettings.FromEnvironment(project, options.GetValueOrDefault(BuildCommand.CompileStoreOption))
        }, cancellationToken);
        BuildCommand.Print(result);
        // 최종 검사 전 성공 보고서를 게시하면 SDK/입력 변경에 따른 실패가 PASS로 보일 수 있다.
        PublishVerifiedGameResult(sdk, configuration, toolchain, project, output, initialProject,
            initialDeclared, declaredInputs, result, verified);
        if (!result.Succeeded)
        {
            return 1;
        }

        PublishNotices(rules.Target.Type, output, plan.Modules, targets, linked => ThirdPartyNotices.FromSdk(sdk, linked));

        // Sparks compile action은 게시 뒤다: 입력 대조 창 밖이라 ID 발급이 manifest를 써도 빌드가 실패하지 않는다(Docs/Design/ScriptRuntime/
        // 33-EI6d.ko.md 32.83절 d-D1, 32.86절 e2-D8). 엔진 schema는 타깃이 링크한 SDK 변형의 것이다.
        return await SparksCompileRunner.RunAsync(new(project, output, sdk, SparksCompileRunner.SdkTool(sdk),
            SparksCompileRunner.SdkSchemaFolder(sdk, configuration, layout.Variant), EditorSave: false,
            SparksCompileRunner.IssuesIds(configuration), SparksCompileRunner.KeepsLocals(configuration), Kind: rules.Target.Kind.Type,
            Declarations: rules.Target.ScriptPolicies.AllowsEval(configuration)), cancellationToken);
    }

    public static void PublishVerifiedGameResult(string sdk, NativeConfiguration configuration, NativeToolchain toolchain,
        string project, string output, string initialProject, string initialDeclared,
        IReadOnlyList<string> declaredInputs, NativeBuildResult result, VerifiedSdk? verified = null)
    {
        // 빌드 시작에 검증한 SDK면 그 뒤 바뀌지 않았는지만 본다(파일 목록 + 크기·수정 시각). 없으면 전체를 검증한다.
        if (verified is null)
        {
            Verify(sdk, configuration, toolchain);
        }
        else
        {
            RequireUnchanged(sdk, verified);
        }

        if (GameInputSnapshot.Capture(project, output, sdk, []) != initialProject ||
            GameInputSnapshot.Capture(project, output, sdk, declaredInputs) != initialDeclared)
        {
            throw new InvalidOperationException("Game inputs changed during rule evaluation, metadata generation, or native build. Retry the build.");
        }

        AtomicFile.WriteIfChanged(Path.Combine(output, "action-report.json"), JsonSerializer.Serialize(result, BuildCommand.JsonOptions));
    }

    // manifest 최상위 Version 칸의 값이다. 객체가 아니거나 칸이 없거나 정수가 아니면 null이다(버전 불일치로 알린다).
    internal static int? ManifestVersionOf(string manifestText)
    {
        using JsonDocument document = JsonDocument.Parse(manifestText);
        return document.RootElement.ValueKind == JsonValueKind.Object &&
            document.RootElement.TryGetProperty(nameof(SdkManifest.Version), out JsonElement version) &&
            version.ValueKind == JsonValueKind.Number && version.TryGetInt32(out int value)
            ? value
            : null;
    }

    /// <summary>검증한 SDK와 그때 본 파일의 (크기, 수정 시각)이다. 빌드 끝 검사가 다시 해시하지 않고 변경을 잡는 데 쓴다.</summary>
    public sealed record VerifiedSdk(SdkManifest Manifest, IReadOnlyDictionary<string, (long Length, DateTime Written)> Stamp);

    public static SdkManifest Verify(string sdk, NativeConfiguration configuration, NativeToolchain toolchain) =>
        VerifyStamped(sdk, configuration, toolchain).Manifest;

    // 빌드 시작 뒤 SDK가 바뀌었으면 거부한다. 파일 목록은 전체를, 크기·수정 시각은 시작 때 해시한 파일(한 벌 + 선택 구성)을 본다.
    private static void RequireUnchanged(string sdk, VerifiedSdk verified)
    {
        if (!Inventory(sdk).SetEquals(verified.Manifest.Files.Keys))
        {
            throw new InvalidDataException("SDK file inventory changed. Re-export instead of adding/removing installed headers or tools.");
        }

        foreach ((string relative, (long length, DateTime written)) in verified.Stamp)
        {
            var file = new FileInfo(SafePath(sdk, relative));
            if (!file.Exists || file.Length != length || file.LastWriteTimeUtc != written)
            {
                throw new InvalidDataException($"SDK file changed or missing: {relative}");
            }
        }
    }

    // hashContents가 false면 구조(판·구성·파일 목록·모듈 선언)만 보고 내용 해시를 건너뛴다(게임 프로젝트 파일 생성이 둘째 구성부터 쓴다).
    public static VerifiedSdk VerifyStamped(string sdk, NativeConfiguration configuration, NativeToolchain toolchain, bool hashContents = true)
    {
        string manifestText = File.ReadAllText(Path.Combine(sdk, "rocks-sdk.json"));
        // 버전을 먼저 본다. 다른 버전의 manifest는 칸이 달라(예: 7의 ReflectionOnlyLibrary) 엄격한 역직렬화가 버전 불일치 안내
        // 대신 알 수 없는 칸 오류를 내므로, 버전이 같을 때만 엄격하게 읽는다.
        int? version = ManifestVersionOf(manifestText);
        if (version != ManifestVersion)
        {
            throw new InvalidDataException($"SDK manifest version mismatch: {(version is int value ? value.ToString(System.Globalization.CultureInfo.InvariantCulture) : "missing")} " +
                $"(this build tool requires {ManifestVersion}). Re-export the SDK with the current tools.");
        }

        var manifest = JsonSerializer.Deserialize<SdkManifest>(manifestText, new JsonSerializerOptions { UnmappedMemberHandling = System.Text.Json.Serialization.JsonUnmappedMemberHandling.Disallow })
            ?? throw new InvalidDataException("Empty SDK manifest.");

        // 엔진 버전 칸을 직접 검사한다(빠진 칸이 null·0으로 채워져 조용히 통과하지 않게).
        _ = EngineVersionOf(manifest);

        if (manifest.Platform != toolchain.Platform.ToString() || manifest.CompilerIdentity != toolchain.AbiIdentity ||
            manifest.SdkIdentity != toolchain.AbiIdentity ||
            manifest.Architecture != System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture.ToString())
        {
            throw new InvalidDataException("SDK compiler, platform, architecture, or native SDK ABI mismatch.");
        }

        if (manifest.Files is null || manifest.Configurations is null || manifest.Files.Count == 0 || manifest.Configurations.Count == 0)
        {
            throw new InvalidDataException("SDK manifest is missing its file inventory or configurations.");
        }

        if (!manifest.Configurations.TryGetValue(configuration.ToString(), out SdkConfiguration? selected))
        {
            throw new InvalidDataException($"The SDK has no {configuration} configuration (it has {Names(manifest)}). Export it with " +
                $"sdk --configurations including {configuration}.");
        }

        // 구성마다 파일 목록은 Configurations/<구성>/ 아래이고 그 아래 실제 파일과 같다(모르는 구성 디렉터리도 거부한다).
        var claimed = new HashSet<string>(StringComparer.Ordinal);
        foreach ((string name, SdkConfiguration entry) in manifest.Configurations)
        {
            if (!Enum.GetNames<NativeConfiguration>().Contains(name, StringComparer.Ordinal) || entry?.Modules is null || entry.Files is null ||
                entry.Modules.Length == 0)
            {
                throw new InvalidDataException($"SDK configuration '{name}' is unknown or has no module declarations.");
            }

            string prefix = $"{SdkAssembly.ConfigurationsDirectory}/{name}/";
            if (entry.Files.Any(file => !file.StartsWith(prefix, StringComparison.Ordinal) || !claimed.Add(file)) ||
                !manifest.Files.Keys.Where(file => file.StartsWith(prefix, StringComparison.Ordinal)).ToHashSet(StringComparer.Ordinal).SetEquals(entry.Files))
            {
                throw new InvalidDataException($"SDK configuration '{name}' file list does not match {prefix}.");
            }
        }

        if (manifest.Files.Keys.Any(file => file.StartsWith(SdkAssembly.ConfigurationsDirectory + "/", StringComparison.Ordinal) && !claimed.Contains(file)))
        {
            throw new InvalidDataException($"SDK has files under {SdkAssembly.ConfigurationsDirectory}/ that belong to no configuration.");
        }

        var configurationFiles = selected.Files.ToHashSet(StringComparer.Ordinal);
        SdkModule[] modules = selected.Modules;

        if (!Inventory(sdk).SetEquals(manifest.Files.Keys))
        {
            throw new InvalidDataException("SDK file inventory changed. Re-export instead of adding/removing installed headers or tools.");
        }

        RequireDistinctModules(modules, "SDK contains duplicate module names.");
        // 내용 해시는 한 벌 파일과 요청 구성의 파일만 본다(다른 구성의 라이브러리는 이 빌드가 읽지 않는다). 파일 목록은 위에서 전체를 봤다.
        // 크기·수정 시각을 해시 전에 기록해, 해시 뒤의 변경도 빌드 끝 검사가 잡는다.
        var stamp = new Dictionary<string, (long Length, DateTime Written)>(StringComparer.Ordinal);
        foreach (var pair in manifest.Files.Where(pair => !pair.Key.StartsWith(SdkAssembly.ConfigurationsDirectory + "/", StringComparison.Ordinal) ||
            configurationFiles.Contains(pair.Key)))
        {
            var file = new FileInfo(SafePath(sdk, pair.Key));
            if (!file.Exists)
            {
                throw new InvalidDataException($"SDK file changed or missing: {pair.Key}");
            }

            stamp[pair.Key] = (file.Length, file.LastWriteTimeUtc);
            if (hashContents && Hashing.Sha256File(file.FullName) != pair.Value)
            {
                throw new InvalidDataException($"SDK file changed or missing: {pair.Key}");
            }
        }

        VerifyModules(sdk, modules, configurationFiles);
        VerifyExcluded(selected.Excluded, modules, $"SDK configuration '{configuration}'");
        VerifyEnginePlugins(selected.EnginePlugins, modules, configurationFiles, $"SDK configuration '{configuration}'");
        // Editor 변형(Docs/Design/RocksStrata 30.4절 1): 실행 파일·실행 파일 manifest·모듈 선언이 그 구성의 검증된 파일이어야 한다.
        if (selected.Editor is SdkEditorVariant editor)
        {
            if (string.IsNullOrEmpty(editor.Target) || string.IsNullOrEmpty(editor.BuildId) || string.IsNullOrEmpty(editor.EngineVersion) ||
                string.IsNullOrEmpty(editor.ToolchainFingerprint) || editor.MaxOrder < 0 || editor.Modules is null || editor.Modules.Length == 0 ||
                editor.EnginePlugins is null || editor.Executable is null || editor.ModuleManifest is null || !configurationFiles.Contains(editor.Executable) ||
                !configurationFiles.Contains(editor.ModuleManifest))
            {
                throw new InvalidDataException($"SDK {configuration} Editor variant has incomplete or unverified declarations.");
            }

            RequireDistinctModules(editor.Modules, $"SDK {configuration} Editor variant contains duplicate module names.");
            VerifyModules(sdk, editor.Modules, configurationFiles);
            VerifyEnginePlugins(editor.EnginePlugins, editor.Modules, configurationFiles, $"SDK {configuration} Editor variant");
            // 엔진 플러그인 목록: 이름은 겹치지 않고, manifest(실행 파일 manifest 폴더 기준 ../Plugins/…)는 그 구성의 검증된 파일이다.
            string bin = editor.ModuleManifest[..(editor.ModuleManifest.LastIndexOf('/') + 1)];
            if (editor.Plugins is null || editor.Plugins.Any(plugin => string.IsNullOrEmpty(plugin?.Name) || plugin.Manifest is null ||
                    !plugin.Manifest.StartsWith("../", StringComparison.Ordinal) ||
                    NormalizeRelative(bin + plugin.Manifest) is not string resolved || !configurationFiles.Contains(resolved)) ||
                editor.Plugins.Select(plugin => plugin.Name).Distinct(StringComparer.OrdinalIgnoreCase).Count() != editor.Plugins.Length)
            {
                throw new InvalidDataException($"SDK {configuration} Editor variant has an incomplete, duplicate or unverified engine plugin list.");
            }
        }

        // Server 변형(Docs/Design/BuildTargets 3.7절 BS7b): Game 변형과 같은 모양의 모듈 선언이다.
        if (selected.Server is SdkServerVariant server)
        {
            if (string.IsNullOrEmpty(server.Target) || server.Modules is null || server.Modules.Length == 0)
            {
                throw new InvalidDataException($"SDK {configuration} Server variant has incomplete declarations.");
            }

            VerifyExcluded(server.Excluded, server.Modules, $"SDK {configuration} Server variant");

            RequireDistinctModules(server.Modules, $"SDK {configuration} Server variant contains duplicate module names.");
            VerifyModules(sdk, server.Modules, configurationFiles);
            VerifyEnginePlugins(server.EnginePlugins, server.Modules, configurationFiles, $"SDK {configuration} Server variant");
        }

        return new VerifiedSdk(manifest, stamp);
    }

    // 싣지 않은 모듈 목록(Docs/Design/BuildTargets 3.14절 BD54)은 이름과 까닭이 있고, 이름은 겹치지 않으며 실은 모듈과도 다르다.
    private static void VerifyExcluded(SdkExcludedModule[]? excluded, SdkModule[] modules, string owner)
    {
        if (excluded is null || excluded.Any(module => string.IsNullOrEmpty(module?.Name) || string.IsNullOrEmpty(module.Reason)) ||
            excluded.Select(module => module.Name).Concat(modules.Select(module => module.Name)).Distinct(StringComparer.OrdinalIgnoreCase).Count() !=
            excluded.Length + modules.Length)
        {
            throw new InvalidDataException($"{owner} has an incomplete or duplicate list of excluded modules.");
        }
    }

    // 엔진 플러그인 목록(Docs/Design/BuildTargets 3.14절 BD57)은 이름이 겹치지 않고, 실은 모듈은 변형의 선언에 있고, 스키마는 구성의 검증된 파일이다. 모듈 하나는 한
    // 플러그인에만, 실었거나 뺀 것 가운데 한쪽에만 있다. null은 엔진 플러그인을 싣지 않은 SDK다.
    internal static void VerifyEnginePlugins(SdkPlugin[]? plugins, SdkModule[] modules, IReadOnlySet<string> configurationFiles, string owner)
    {
        if (plugins is null)
        {
            return;
        }

        var declared = modules.Select(module => module.Name).ToHashSet(StringComparer.Ordinal);
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var owned = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (SdkPlugin? plugin in plugins)
        {
            if (string.IsNullOrEmpty(plugin?.Name) || !names.Add(plugin.Name) || plugin.Modules is null || plugin.Schemas is null || plugin.Excluded is null ||
                plugin.Modules.Any(module => module is null || !declared.Contains(module) || !owned.Add(module)) ||
                plugin.Schemas.Any(schema => schema is null || !configurationFiles.Contains(schema)) ||
                plugin.Excluded.Any(module => string.IsNullOrEmpty(module?.Name) || string.IsNullOrEmpty(module.Reason) || declared.Contains(module.Name) ||
                    !owned.Add(module.Name)))
            {
                throw new InvalidDataException($"{owner} has an incomplete, duplicate or unverified engine plugin '{plugin?.Name}'.");
            }
        }
    }

    private static void RequireDistinctModules(SdkModule[] modules, string message)
    {
        if (modules.Select(module => module.Name).Distinct(StringComparer.OrdinalIgnoreCase).Count() != modules.Length)
        {
            throw new InvalidDataException(message);
        }
    }

    // 모듈 선언 하나 묶음을 검사한다(선언 칸, 단계·type 이름, include 디렉터리, 같은 묶음 안의 의존, 라이브러리·메타데이터가 구성의 검증된 파일).
    private static void VerifyModules(string sdk, SdkModule[] modules, HashSet<string> configurationFiles)
    {
        foreach (var module in modules)
        {
            if (module.Includes is null || module.Libraries is null || module.PublicDependencies is null ||
                module.PrivateDependencies is null || module.Defines is null ||
                module.SystemLibraries is null || module.Frameworks is null || module.DynamicModules is null || module.LoadingPhase is null ||
                module.Type is null)
            {
                throw new InvalidDataException($"SDK module '{module.Name}' has incomplete declarations.");
            }

            // 이름만 받는다(Enum.Parse는 숫자 철자 "3"도 받으므로 IsDefined로 이름을 확인한다).
            if (!Enum.IsDefined(typeof(Descriptors.LoadingPhase), module.LoadingPhase))
            {
                throw new InvalidDataException($"SDK module '{module.Name}' has an unknown loading phase '{module.LoadingPhase}'.");
            }

            if (!Enum.IsDefined(typeof(Descriptors.ModuleType), module.Type))
            {
                throw new InvalidDataException($"SDK module '{module.Name}' has an unknown module type '{module.Type}'.");
            }

            foreach (var include in module.Includes)
            {
                if (!Directory.Exists(SafePath(sdk, include)))
                {
                    throw new InvalidDataException($"Missing SDK include directory: {include}");
                }
            }

            foreach (var dependency in module.PublicDependencies.Concat(module.PrivateDependencies).Concat(module.DynamicModules))
            {
                if (!modules.Any(candidate => candidate.Name == dependency))
                {
                    throw new InvalidDataException($"SDK module '{module.Name}' has unknown dependency '{dependency}'.");
                }
            }

            foreach (var library in module.Libraries)
            {
                if (!configurationFiles.Contains(library))
                {
                    throw new InvalidDataException("Unverified SDK library.");
                }
            }

            // 리플렉션 모듈은 descriptor와 명세를 함께 담는다(둘 다 검증된 SDK 파일).
            if ((module.Descriptor is null) != (module.IdentityManifest is null) ||
                (module.Descriptor is not null && (!configurationFiles.Contains(module.Descriptor) || !configurationFiles.Contains(module.IdentityManifest!))))
            {
                throw new InvalidDataException($"SDK module '{module.Name}' has incomplete or unverified reflection metadata.");
            }
        }
    }

    // manifest를 뺀 SDK 파일의 상대 경로 전체다. 링크(symlink·junction)는 거부한다. OneDrive 자리 표시자·중복 제거 파일처럼 링크가 아닌 reparse
    // point는 보통 파일이다(Docs/Design/ProjectFiles.ko.md 10.6절).
    // SDK Strata가 실행 중 SDK 안에 쓰는 폴더다(엔진 마운트 휴지통·너겟 캐시·잠금 — Docs/Design/RocksStrata 30.7절). export는
    // 싣지 않고 파일 목록 검사도 보지 않는다(UE FPaths::EngineIntermediateDir가 설치 엔진에서도 엔진 폴더인 것과 같다).
    internal static readonly string[] RuntimeWriteDirectories = ["Engine/Saved", "Engine/Intermediate"];

    // SDK 뿌리 아래 파일의 상대 경로('/' 구분)다. manifest 파일과 RuntimeWriteDirectories 아래는 뺀다. 링크가 있으면 거부한다.
    internal static HashSet<string> Inventory(string sdk)
    {
        var actual = new HashSet<string>(StringComparer.Ordinal);
        void Visit(string directory)
        {
            foreach (var entry in Directory.EnumerateFileSystemEntries(directory))
            {
                if (RuntimeWriteDirectories.Contains(Path.GetRelativePath(sdk, entry).Replace('\\', '/'), StringComparer.Ordinal))
                {
                    continue;
                }

                if (FileLinks.IsLink(entry))
                {
                    throw new InvalidDataException("SDK inventory must not contain linked files/directories.");
                }

                if (Directory.Exists(entry))
                {
                    Visit(entry);
                }
                else if (Path.GetRelativePath(sdk, entry) != "rocks-sdk.json")
                {
                    actual.Add(Path.GetRelativePath(sdk, entry).Replace('\\', '/'));
                }
            }
        }

        Visit(sdk);
        return actual;
    }

    /// <summary>
    /// SDK manifest가 가진 구성 이름이다(검증 없이 읽는다 — 게임 프로젝트 파일 생성이 구성을 고른 뒤 <see cref="Verify"/>한다). manifest 판이
    /// 다르거나 읽을 수 없으면 Verify와 같은 판 불일치 오류다.
    /// </summary>
    internal static HashSet<string> ManifestConfigurations(string sdk)
    {
        string manifestText = File.ReadAllText(Path.Combine(sdk, "rocks-sdk.json"));
        int? version = ManifestVersionOf(manifestText);
        if (version != ManifestVersion)
        {
            throw new InvalidDataException($"SDK manifest version mismatch: {(version is int value ? value.ToString(System.Globalization.CultureInfo.InvariantCulture) : "missing")} " +
                $"(this build tool requires {ManifestVersion}). Re-export the SDK with the current tools.");
        }

        using JsonDocument document = JsonDocument.Parse(manifestText);
        return document.RootElement.TryGetProperty(nameof(SdkManifest.Configurations), out JsonElement configurations) &&
            configurations.ValueKind == JsonValueKind.Object
            ? configurations.EnumerateObject().Select(entry => entry.Name).ToHashSet(StringComparer.Ordinal)
            : [];
    }

    /// <summary>SDK manifest의 모든 구성에 든 모듈 이름이다(new-project 이름 검사, 검증 없이 읽는다).</summary>
    internal static HashSet<string> ManifestModuleNames(string sdk)
    {
        using JsonDocument document = JsonDocument.Parse(File.ReadAllText(Path.Combine(sdk, "rocks-sdk.json")));
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        if (document.RootElement.TryGetProperty(nameof(SdkManifest.Configurations), out JsonElement configurations) &&
            configurations.ValueKind == JsonValueKind.Object)
        {
            foreach (JsonProperty configuration in configurations.EnumerateObject())
            {
                if (configuration.Value.TryGetProperty(nameof(SdkConfiguration.Modules), out JsonElement modules) && modules.ValueKind == JsonValueKind.Array)
                {
                    names.UnionWith(modules.EnumerateArray().Where(module => module.TryGetProperty(nameof(SdkModule.Name), out _))
                        .Select(module => module.GetProperty(nameof(SdkModule.Name)).GetString() ?? ""));
                }
            }
        }

        return names;
    }

    // manifest가 가진 구성 이름 목록이다(오류 안내용).
    private static string Names(SdkManifest manifest) =>
        manifest.Configurations is null || manifest.Configurations.Count == 0 ? "none" : string.Join(", ", manifest.Configurations.Keys);

    /// <summary>
    /// manifest의 엔진 버전이다. EngineVersion이나 그 칸이 없거나, 0–65535 밖이거나, 주·부가 모두 0이면 InvalidDataException이다 —
    /// 다른 값(저장소 Build/Build.version 등)으로 대신하지 않고 SDK를 다시 내보내게 한다.
    /// </summary>
    public static EngineVersion EngineVersionOf(SdkManifest manifest)
    {
        static bool InRange(int value) => value is >= 0 and <= ushort.MaxValue;

        if (manifest.EngineVersion is not { Major: int major, Minor: int minor, Patch: int patch } ||
            !InRange(major) || !InRange(minor) || !InRange(patch) || (major == 0 && minor == 0))
        {
            throw new InvalidDataException("SDK manifest has no valid EngineVersion { Major, Minor, Patch } " +
                $"(each 0-{ushort.MaxValue}, not 0.0). Re-export the SDK with the current tools.");
        }

        return new EngineVersion(major, minor, patch);
    }

    internal static string SafePath(string root, string relative)
    {
        var full = Path.GetFullPath(relative, root);
        if (Path.IsPathRooted(relative) || !Inside(root, full) || relative.Split('/', '\\').Any(part => part == ".."))
        {
            throw new InvalidDataException("SDK path escapes its root.");
        }

        return full;
    }

    private static bool Inside(string root, string candidate) => DirectoryPath.IsAtOrUnder(candidate, root);

    // "a/b/../c" 꼴의 SDK 상대 경로에서 ".." 조각을 앞 조각과 함께 지운다. 뿌리 위로 나가면 null이다(검증 실패).
    private static string? NormalizeRelative(string path)
    {
        var parts = new List<string>();
        foreach (string part in path.Split('/'))
        {
            if (part != "..")
            {
                parts.Add(part);
                continue;
            }

            if (parts.Count == 0)
            {
                return null;
            }

            parts.RemoveAt(parts.Count - 1);
        }

        return string.Join('/', parts);
    }

    // 템플릿 디렉터리 아래의 빌드·IDE 산출물인가(가장 가까운 Template.json 디렉터리 기준 GameProjectLayout 규칙).
    private static bool TemplateOutput(string entry)
    {
        for (string? directory = Path.GetDirectoryName(entry); directory is not null; directory = Path.GetDirectoryName(directory))
        {
            if (File.Exists(Path.Combine(directory, NewProjectCommand.TemplateFile)))
            {
                return GameProjectLayout.IsExcluded(directory, entry);
            }
        }

        return false;
    }

    // SDK 헤더 복사에서 빼는 번역 단위 확장자다(.c를 include하는 라이브러리도 SDK에는 빌드된 라이브러리로 실린다).
    private static readonly HashSet<string> SourceExtensions = new(StringComparer.OrdinalIgnoreCase) { ".c", ".cc", ".cpp", ".cxx", ".c++", ".m", ".mm" };

    private static void CopyTree(string source, string destination, Func<string, bool>? skip = null)
    {
        Directory.CreateDirectory(destination);
        foreach (var entry in Directory.EnumerateFileSystemEntries(source))
        {
            if (skip?.Invoke(entry) == true)
            {
                continue;
            }

            if (FileLinks.IsLink(entry))
            {
                throw new IOException("SDK packaging does not accept symbolic links or junctions.");
            }

            var target = Path.Combine(destination, Path.GetFileName(entry));
            if (Directory.Exists(entry))
            {
                CopyTree(entry, target, skip);
            }
            else
            {
                File.Copy(entry, target);
            }
        }
    }
}
