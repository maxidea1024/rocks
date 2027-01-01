using Rocks.Build;

namespace Rocks.Build.Rules;

/// <summary>
/// 규칙은 신뢰하는 저장소 코드다. 파일 목록은 실행마다 다시 평가하며 숨은 환경 입력을 금지한다.
/// <see cref="Architecture"/>는 컴파일러가 보고한 대상 triple에서 정한 값이다(Android는 ABI마다 다르다).
/// </summary>
public sealed record BuildContext(string RootDirectory, string OutputDirectory,
    NativePlatform Platform, NativeArchitecture Architecture, NativeConfiguration Configuration, string? SdkDirectory = null)
{
    // 새로운 타깃은 명시적으로 추가해야 하며 알 수 없는 값을 다른 플랫폼으로 취급하지 않는다.
    public string PlatformDirectory => LinkTypes.PlatformDirectory(Platform, nameof(Platform));

    public string PathInRoot(string path) => Path.GetFullPath(path, RootDirectory);

    /// <summary>
    /// 폴더 아래 C++ 원본(<c>.cpp</c>)과 Objective-C++ 원본(<c>.mm</c> — Apple backend 폴더에만 둔다, Docs/Design/MacPlatform.ko.md 6절)을
    /// 이름 순으로 모은다. <c>.mm</c>을 Apple 밖 대상에 넘기면 입력 검증이 거부한다.
    /// </summary>
    public IReadOnlyList<string> Sources(params string[] directories)
    {
        SourceTreeSnapshot tree = Snapshot ?? new();
        return directories.Select(PathInRoot).SelectMany(directory => tree.FilesUnder(directory, ".cpp").Concat(tree.FilesUnder(directory, ".mm")))
            .Order(StringComparer.Ordinal).ToArray();
    }

    /// <summary>
    /// 여러 계획이 함께 쓰는 소스 트리 기억이다. null이면 물을 때마다 새로 읽는다. 계획들이 도는 동안 트리가 그대로라고 볼 수 있는 명령만
    /// 준다(IDE 계획 — Docs/Design/ProjectFiles.ko.md 8.1절).
    /// </summary>
    public SourceTreeSnapshot? Snapshot { get; init; }

    /// <summary>
    /// 플러그인을 찾는 폴더다(Docs/Design/BuildTargets 3.9절 BD32). 엔진 저장소 빌드는 <c>Engine/Plugins</c>, 설치 SDK 게임
    /// 빌드(<see cref="SdkDirectory"/>가 있음)는 프로젝트의 <c>Plugins</c>다. 설치 SDK가 싣는
    /// 엔진 플러그인은 규칙이 없어 여기에 들지 않고, 게임 빌드가 SDK에서 따로 찾는다(3.14절).
    /// </summary>
    public string PluginRoot => PathInRoot(SdkDirectory is null ? "Engine/Plugins" : "Plugins");

    /// <summary>
    /// <see cref="PluginRoot"/>에서 찾은 모든 플러그인(켜지 않은 것 포함, 이름 순)이다. <see cref="RuleLoader"/>가 모듈 규칙의 Configure 전에
    /// 채운다. 플러그인 모듈 규칙(PluginModuleRules)이 자기 모듈 폴더·종류·단계를 기술자에서 찾을 때 쓴다.
    /// </summary>
    public IReadOnlyList<Descriptors.PluginDescriptor> Plugins { get; init; } = [];
}

public abstract class ModuleRules
{
    /// <summary>
    /// 시험과 벤치마크만 쓰는 모듈인가다(Docs/Design/BuildTargets 3.3절 BD62). true면 Program 타깃에만 들어가고, 실행 파일이 아닌 보통 모듈은
    /// 의존할 수 없다. 제품에 요구하는 규칙(에디터에 보이는 필드의 범주, 번역할 문구 모으기)은 이 모듈을 건너뛴다. 규칙을 평가하지 않고 소스로
    /// 읽는 도구도 있으므로 아래 한 줄 꼴로만 적는다.
    /// <code>
    /// protected override bool TestOnly =&gt; true;
    /// </code>
    /// </summary>
    protected virtual bool TestOnly => false;

    /// <summary>
    /// 이 모듈을 설치 SDK에 싣지 않는 까닭이다(영어 문장, Docs/Design/BuildTargets 3.14절 BD54, UE <c>PrecompileForTargets = None</c> 대응). null(기본)이면
    /// 싣는다. SDK는 엔진 런타임 모듈을 모두 싣는 것이 기본이므로, 컴파일 오류를 피하려고 빼지 않고 실을 수 없는 까닭이 있을 때만 적는다. 이 모듈에
    /// 의존한 게임은 이 문장을 본다. 플랫폼마다 다르게 정할 수 있다. 사용 예:
    /// <code>
    /// protected override string? SdkExclusionReason(BuildContext context) =&gt; "its redistributable files are not packaged yet";
    /// </code>
    /// </summary>
    protected virtual string? SdkExclusionReason(BuildContext context) => null;

    public abstract NativeModuleInput Configure(BuildContext context);

    /// <summary>
    /// <see cref="Configure"/>의 결과에 규칙의 선언(<see cref="TestOnly"/>, <see cref="SdkExclusionReason"/>)을 더한 모듈 입력이다. <see cref="RuleLoader"/>가 부른다. Configure를
    /// 새로 쓴 규칙도 선언을 잃지 않는다.
    /// </summary>
    /// <exception cref="ArgumentException">Configure가 선언 대신 입력의 칸을 직접 채웠거나, 까닭이 빈 문장이다.</exception>
    public NativeModuleInput Evaluate(BuildContext context)
    {
        NativeModuleInput module = Configure(context);
        if (module.TestOnly && !TestOnly)
        {
            throw new ArgumentException($"Module rule '{module.Name}' sets NativeModuleInput.TestOnly; declare 'protected override bool TestOnly => true;' instead.");
        }

        string? exclusion = SdkExclusionReason(context);
        if (module.SdkExclusionReason is not null && module.SdkExclusionReason != exclusion)
        {
            throw new ArgumentException($"Module rule '{module.Name}' sets NativeModuleInput.SdkExclusionReason; override 'SdkExclusionReason(BuildContext)' instead.");
        }

        if (exclusion is not null && string.IsNullOrWhiteSpace(exclusion))
        {
            throw new ArgumentException($"Module rule '{module.Name}' declares an empty SdkExclusionReason; say why the installed SDK leaves the module out.");
        }

        return module with { TestOnly = TestOnly, SdkExclusionReason = exclusion };
    }
}

// 리플렉션 메타데이터는 모듈이 소유한다(ModuleDirectory — 리플렉션 헤더는 빌드가 표지로 찾는다, Docs/Design/ReflectionFoundations.ko.md 1.10절). 타깃은 모듈만 고른다.
public abstract class TargetRules
{
    public abstract string Name { get; }

    /// <summary>
    /// 이 타깃을 선언한 규칙 타입이다. 규칙 로드는 모듈 목록을 펼친 타깃을 다른 타입으로 감싸 돌려주므로(<see cref="RuleLoader.WithRuntimeModules"/>,
    /// <see cref="RuleLoader.WithCompanions"/>) 규칙 타입이 필요한 쪽은 <see cref="object.GetType"/>이 아니라 이것을 쓴다. 규칙은 재정의하지 않는다.
    /// </summary>
    public virtual Type RuleType => GetType();

    public abstract IReadOnlyList<string> Modules { get; }

    /// <summary>
    /// 타깃 종류다. 기본은 UE TargetRules.Type처럼 Game이며, 도구·시험·벤치마크 타깃은 Program으로 재정의한다. 사용 예:
    /// <code>
    /// public override TargetType Type => TargetType.Program;
    /// </code>
    /// </summary>
    public virtual TargetType Type => TargetType.Game;

    /// <summary>
    /// 이 타깃이 켜거나 끄는 플러그인이다(Docs/Design/BuildTargets 3.9절 BD33, UE TargetRules.EnablePlugins·DisablePlugins). 형식과 의미는
    /// 프로젝트 기술자의 <c>plugins[]</c>와 같고, 같은 이름을 프로젝트도 적으면 이 목록이 이긴다. 켠 플러그인의 의존 플러그인도 켜진다.
    /// Program 타깃은 여기(와 프로젝트)에 적은 플러그인만 켜고, Game 타깃은 enabledByDefault 플러그인도 켠다(BD34). 켠 플러그인의 모듈은
    /// <see cref="Modules"/>의 첫 항목(주 실행 파일)에 링크된다(BD36). 이름은 식별자여야 하고 중복은 오류다. 사용 예:
    /// <code>
    /// public override IReadOnlyList&lt;PluginReference&gt; Plugins =&gt; [new("UnrealExchange", true)];
    /// </code>
    /// </summary>
    public virtual IReadOnlyList<Descriptors.PluginReference> Plugins => [];

    /// <summary>
    /// 엔진 플러그인의 enabledByDefault를 따르는가다(Docs/Design/BuildTargets 3.9절 개정 42, UE TargetRules.bAllowEnginePluginsEnabledByDefault).
    /// false면 <see cref="Plugins"/>에 적은 엔진 플러그인(과 그 의존)만 켠다. 설치 SDK로 내보내는 타깃과 공개 헤더 검사 타깃처럼 엔진 플러그인을
    /// 켜지 않는 타깃이 끈다. 사용 예:
    /// <code>
    /// public override bool AllowEnginePluginsEnabledByDefault =&gt; false;
    /// </code>
    /// </summary>
    public virtual bool AllowEnginePluginsEnabledByDefault => true;

    /// <summary>
    /// 링크 방식이다(Docs/Design/BuildTargets 3.8절 BD17, UE TargetRules.LinkType). Monolithic은 모든 모듈을 실행 파일 하나에 링크하고,
    /// Modular는 모듈마다 공유 라이브러리를 만든다. Editor 타깃은 Modular가 기본이고(UE와 같다) 나머지 종류는 Monolithic이 기본이다.
    /// Android와 Asan·Coverage·Release 구성은 Modular를 거부한다.
    /// </summary>
    public virtual NativeLinkType LinkType => Type == TargetType.Editor ? NativeLinkType.Modular : NativeLinkType.Monolithic;

    /// <summary>
    /// Program만: 에디터 모듈을 링크하는 도구다(Docs/Design/BuildTargets 3.1절, UE <c>bCompileAgainstEditor</c>). 켜면
    /// <c>ROCKS_WITH_EDITOR=1</c>·<c>ROCKS_WITH_EDITOR_DATA=1</c>이다. 다른 종류가 켜면 규칙 로드 오류다. 사용 예:
    /// <code>
    /// public override bool CompileWithEditor => true;
    /// </code>
    /// </summary>
    public virtual bool CompileWithEditor => false;

    /// <summary>
    /// Program만: 에디터 전용 데이터를 읽는 에셋 도구다(Docs/Design/BuildTargets 3.1절 BD19). 켜면 <c>ROCKS_WITH_EDITOR_DATA=1</c>이다.
    /// 다른 종류가 켜면 규칙 로드 오류다.
    /// </summary>
    public virtual bool WithEditorData => false;

    /// <summary>이 타깃의 종류·Program 속성과 타깃 매크로다(<see cref="TargetKind"/>).</summary>
    public TargetKind Kind => new(Type, CompileWithEditor, WithEditorData);

    /// <summary>
    /// 로그 컴파일 하한의 타깃 재정의다(UE <c>COMPILED_IN_MINIMUM_VERBOSITY</c> 대응). null(기본)이면 구성 기본값(Debug: Trace,
    /// Development: Debug, Release: Info)이다. 이 레벨보다 낮은 로그 호출은 템플릿 문자열까지 바이너리에서 빠진다. 값은 타깃의 모든
    /// 모듈에 <c>ROCKS_LOG_COMPILED_MINIMUM</c>으로 같게 정의된다(모듈별 재정의는 ODR 위반이라 빌드 검사가 거부한다). 설치 SDK의
    /// 엔진 라이브러리는 구성 기본값으로 미리 빌드되므로 SDK export 타깃과 SDK 게임 타깃에서는 재정의할 수 없다(ArgumentException).
    /// 사용 예:
    /// <code>
    /// public override LogLevel? LogCompiledMinimum => LogLevel.Warning;
    /// </code>
    /// </summary>
    public virtual LogLevel? LogCompiledMinimum => null;

    /// <summary>
    /// 실행 중에 받은 Sparks 소스를 컴파일해 실행하는 기능(source eval)을 넣는 구성이다(Docs/Design/SparksRelease.ko.md 6절). 기본은 Release가
    /// 아닌 구성만이다. 꺼진 구성의 Game·Client·Server는 Sparks 컴파일러에 닿으면 빌드 오류다. 넣은 실행 파일에서 실제로 켜는 것은 부팅 CVar다.
    /// Release에 넣으면(<see cref="ScriptEvalPolicy.On"/>) 빌드가 경고한다. 사용 예:
    /// <code>
    /// public override ScriptEvalPolicy ScriptEval =&gt; ScriptEvalPolicy.Off;
    /// </code>
    /// </summary>
    public virtual ScriptEvalPolicy ScriptEval => ScriptEvalPolicy.DevOnly;

    /// <summary>
    /// 쿠킹 매니페스트 밖의 Sparks 모듈(모드)을 적재하는 기능을 넣는 구성과 받는 모듈이다(Docs/Design/SparksRelease.ko.md 6·7절). 기본은 Release가
    /// 아닌 구성만이다. 모드를 받는 출시 게임은 <see cref="ExternalModulesPolicy.Signed"/>를 고른다. Release에 넣으면 빌드가 경고한다. 사용 예:
    /// <code>
    /// public override ExternalModulesPolicy ExternalModules =&gt; ExternalModulesPolicy.Signed;
    /// </code>
    /// </summary>
    public virtual ExternalModulesPolicy ExternalModules => ExternalModulesPolicy.DevOnly;

    /// <summary>두 Sparks 정책을 묶은 값이다(<see cref="Rocks.Build.ScriptPolicies"/>).</summary>
    public ScriptPolicies ScriptPolicies => new(ScriptEval, ExternalModules) { LibrariesOnly = BuildAllRuntimeModules };

    /// <summary>
    /// 게임이 쓸 수 있는 엔진 모듈(<c>Core/Source/Runtime</c>, <c>Engine/Source/Runtime</c>)을 종류가 맞는 것 모두 짓는 타깃인가다(Docs/Design/BuildTargets
    /// 3.14절 BD54). 설치 SDK로 내보내는 타깃이 켠다. 규칙 로더가 <see cref="Modules"/>를 펼친 타깃으로 바꾸므로 읽는 쪽은 펼친 목록만 본다. 실행 파일이 없는
    /// 타깃이라서, 출시 실행 파일에 무엇이 들어가는지를 보는 검사는 이 타깃 대신 SDK로 짓는 게임이 받는다. Game과 Server의 Monolithic 타깃만 켤 수 있고,
    /// 실행 파일, 동반 타깃, 플러그인을 가질 수 없다. 사용 예:
    /// <code>
    /// public override bool BuildAllRuntimeModules =&gt; true;
    /// </code>
    /// </summary>
    public virtual bool BuildAllRuntimeModules => false;

    /// <summary>
    /// 켜지 않은 엔진 플러그인의 모듈도 짓는 타깃인가다(Docs/Design/BuildTargets 3.14절 BD56). 설치 SDK로 내보내는 타깃이 켠다. 그래야 SDK로 만든
    /// 프로젝트가 그 플러그인을 켤 수 있다. 짓기만 하고 켜지는 않는다. 종류나 플랫폼이 맞지 않는 모듈과 <c>SdkExclusionReason</c>이 있는 모듈은 짓지 않고,
    /// Game과 Server 타깃은 Developer 모듈도 짓지 않는다. <see cref="BuildAllRuntimeModules"/>를 켠 타깃과 Editor 타깃만 켤 수 있다. 사용 예:
    /// <code>
    /// public override bool CarryAllEnginePlugins =&gt; true;
    /// </code>
    /// </summary>
    public virtual bool CarryAllEnginePlugins => false;

    public virtual bool CheckPublicHeaders => false;

    public virtual string? TestExecutable => null;

    /// <summary>
    /// 시험 동반 타깃이다(Docs/Design/BuildTargets 3.8절 BS8d6). native 하니스가 쓰는 다른 실행 파일을 그 실행 파일 하나뿐인 타깃으로
    /// 적는다 — Modular 타깃은 실행 파일이 하나라(manifest·빌드 정보) Launch 시험 프로그램을 같은 타깃에 둘 수 없다. <c>test</c>가 native 시험
    /// 뒤 하니스 전에 같은 구성으로 따로(자기 출력에) 빌드하고 실행 파일 경로를 하니스에 넘긴다. 동반 타깃은 Program이고 시험 실행 파일이
    /// 없어야 한다. <see cref="CompanionTargets"/>(같은 빌드에 모듈을 합치는 Monolithic 동반)와 다르다. 사용 예:
    /// <code>
    /// public override IReadOnlyList&lt;string&gt; TestPrograms =&gt; ["LaunchProbeModular"];
    /// </code>
    /// </summary>
    public virtual IReadOnlyList<string> TestPrograms => [];

    /// <summary>
    /// 이 타깃과 함께 빌드해 같은 출력 폴더에 두는 프로그램 타깃의 이름이다(Docs/Design/ShaderSystem 11.1절 SC14, UE 에디터가
    /// ShaderCompileWorker를 함께 빌드하는 <c>bEditorDependsOnShaderCompileWorker</c> 대응). 빌드는 동반 타깃의 <see cref="Modules"/>를
    /// 이 타깃의 모듈 목록 뒤에 더해 같은 구성으로 한 번에 빌드한다. 동반 타깃은 Program·Monolithic이어야 하고 플러그인·동반 타깃을 가질 수
    /// 없으며, 이 타깃도 Monolithic이어야 한다(아니면 빌드가 거부한다). 사용 예:
    /// <code>
    /// public override IReadOnlyList&lt;string&gt; CompanionTargets =&gt; ["ShaderCompileWorker"];
    /// </code>
    /// </summary>
    public virtual IReadOnlyList<string> CompanionTargets => [];

    /// <summary>
    /// 이 타깃 전에 따로 빌드하는 타깃이다(Docs/Design/BuildTargets 3.11절 BD44, UE <c>TargetRules.PreBuildTargets</c>). <c>build</c>·<c>test</c>가
    /// 주 타깃의 메타 생성 전에 각 선행 타깃을 그 타깃 자기 규칙(종류·매크로·링크 방식·빌드 정보)으로, 같은 구성·도구 체인·빌드 방식으로
    /// 빌드한다. 출력은 선행 타깃 자기 기본 출력 디렉터리다(<c>--output</c>을 주면 그 경로의 형제). 선행 타깃의 선행 타깃을 먼저 빌드하고
    /// 같은 타깃은 한 번만 빌드한다. 조건 칸에 맞지 않는 문맥과, 이 타깃이 Developer 모듈을 빼는 구성(Game·Client·Server의 Release)에서는
    /// 빌드하지 않는다. <see cref="CompanionTargets"/>(모듈을 이 빌드에 합친다)와 다르다. 선행 타깃은 Program이어야 하고, 없는 이름·자기
    /// 자신·중복·순환은 규칙 로드 오류다. 사용 예:
    /// <code>
    /// public override IReadOnlyList&lt;PrerequisiteTarget&gt; PrerequisiteTargets =&gt;
    ///     [new("ShaderCompileWorker") { Configurations = [NativeConfiguration.Debug, NativeConfiguration.Development] }];
    /// </code>
    /// </summary>
    public virtual IReadOnlyList<PrerequisiteTarget> PrerequisiteTargets => [];
}

/// <summary>
/// 선행 타깃 하나다(<see cref="TargetRules.PrerequisiteTargets"/>, Docs/Design/BuildTargets 3.11절). <see cref="Name"/>은 타깃 이름(대소문자까지
/// 구별)이고, 조건 칸 <see cref="Platforms"/>·<see cref="Configurations"/>는 null이면 조건이 없다. 구성 값은 빌드 구성 그대로다(Asan·Coverage도
/// 따로 적는다 — 선행 타깃은 같은 구성으로 빌드된다). 빈 목록·값 중복은 규칙 로드 오류다.
/// </summary>
public sealed record PrerequisiteTarget(string Name)
{
    /// <summary>선행 타깃을 빌드하는 플랫폼이다(null = 모두).</summary>
    public IReadOnlyList<NativePlatform>? Platforms { get; init; }

    /// <summary>선행 타깃을 빌드하는 구성이다(null = 모두).</summary>
    public IReadOnlyList<NativeConfiguration>? Configurations { get; init; }

    /// <summary>이 플랫폼·구성이 조건 칸에 맞는가다(조건 없는 선행 타깃은 늘 맞다).</summary>
    public bool Matches(NativePlatform platform, NativeConfiguration configuration) =>
        (Platforms is null || Platforms.Contains(platform)) && (Configurations is null || Configurations.Contains(configuration));
}
