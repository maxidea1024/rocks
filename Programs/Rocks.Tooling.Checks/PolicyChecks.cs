using System.Buffers;
using System.Collections.Concurrent;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

/// <summary>읽기 전용 검사 결과다. 경로는 가능한 경우 저장소 상대 경로이며 Line=0은 파일 전체 오류다.</summary>
public sealed record CheckFailure(string Path, int Line, string Rule, string Message)
{
    public override string ToString() => $"{Path}:{Line}: {Rule}: {Message}";
}

/// <summary>엔진 소유 소스의 lexical 정책이다. 외부 SDK나 최종 바이너리 의존성을 증명하지 않는다.</summary>
public static partial class PolicyChecks
{
    private static readonly UTF8Encoding StrictUtf8 = new(false, true);

    private static Regex Pattern(string value) => new(value,
        RegexOptions.CultureInvariant | RegexOptions.Compiled, RegexLimits.MatchTimeout);

    private static readonly Regex BannedRuntime = Pattern(
        "#\\s*include\\s*[<\"](?:vector|string|array|deque|list|map|set|unordered_map|unordered_set|memory|functional|thread|mutex|future|iostream|fstream|sstream|algorithm|ranges|span|filesystem|utility|tuple|type_traits)[>\"]|\\bstd\\s*::");

    // 언어 규칙이 std 이름을 직접 요구하는 지점만 파일·이름 단위로 허용한다. 구조적 바인딩의 tuple
    // protocol은 std::tuple_size/std::tuple_element 특수화를 찾으므로 Tuple.h만 그 두 이름과 기본
    // 템플릿 선언용 <utility>를 쓸 수 있다. 같은 줄에 다른 std 사용이 있으면 여전히 위반이다.
    private static readonly Dictionary<string, Regex> RuntimeStdAllowances = new(StringComparer.Ordinal)
    {
        ["Core/Source/Runtime/Core/Public/Core/Tuple.h"] = Pattern(
            "#\\s*include\\s*<utility>|\\bstd\\s*::\\s*(?:tuple_size|tuple_element)\\b"),
        // 중괄호 목록 추론이 찾는 std::initializer_list를 여는 래퍼다(Docs/CodingStyle.md "중괄호 목록 추론").
        ["Core/Source/Runtime/Base/Public/Base/InitializerList.h"] = Pattern("\\bstd\\s*::\\s*initializer_list(?![A-Za-z0-9_])"),
        // msdfgen 원본 브랜치에서 옮긴 approximateSDF glue다. 원본 알고리즘의 우선순위 큐만 허용한다(msdfgen 자체가
        // std::vector를 쓰는 C++ 서드파티 — Docs/Design/Font/08-ThirdParty.ko.md 8.2절).
        ["Engine/Source/ThirdParty/Msdfgen/RocksApproximateSdf.cpp"] = Pattern("\\bstd\\s*::\\s*priority_queue\\b"),
        // V-HACD glue다. 라이브러리의 결과 형식(std::vector를 담은 ConvexHull)을 담는 배열과, 라이브러리가 던지는 할당 실패를 결과 값으로
        // 바꾸는 catch만 허용한다(Docs/Design/MeshEditor 16.3절).
        ["Engine/Source/ThirdParty/Vhacd/RocksConvexDecomposition.cpp"] = Pattern("\\bstd\\s*::\\s*(?:vector|bad_alloc)\\b"),
        // Plume 시험 fixture(시험 실행 파일만 링크 — Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md PU4f1c)의
        // 그래프 조립 도움 함수는 핀·값 목록을 중괄호 목록 인자로 받는다(Tests 폴더에 있던 시험 도움을 옮긴 것).
        ["Engine/Source/Developer/PlumeTestFixtures/Public/PlumeTestFixtures/PlumeScriptCallTestEnv.h"] = Pattern("\\bstd\\s*::\\s*initializer_list(?![A-Za-z0-9_])"),
        ["Engine/Source/Developer/PlumeTestFixtures/Public/PlumeTestFixtures/PlumeScriptOpTestEnv.h"] = Pattern("\\bstd\\s*::\\s*initializer_list(?![A-Za-z0-9_])"),
        ["Engine/Source/Developer/PlumeTestFixtures/Public/PlumeTestFixtures/PlumeScriptPortTestEnv.h"] = Pattern("\\bstd\\s*::\\s*initializer_list(?![A-Za-z0-9_])"),
        ["Engine/Source/Developer/PlumeTestFixtures/Public/PlumeTestFixtures/PlumeScriptStageTestEnv.h"] = Pattern("\\bstd\\s*::\\s*initializer_list(?![A-Za-z0-9_])"),
        ["Engine/Source/Developer/PlumeTestFixtures/Public/PlumeTestFixtures/PlumeScriptTestEnv.h"] = Pattern("\\bstd\\s*::\\s*initializer_list(?![A-Za-z0-9_])"),
        ["Engine/Source/Developer/PlumeTestFixtures/Public/PlumeTestFixtures/PlumeSystemBindTestEnv.h"] = Pattern("\\bstd\\s*::\\s*initializer_list(?![A-Za-z0-9_])"),
        ["Engine/Source/Developer/PlumeTestFixtures/Public/PlumeTestFixtures/PlumeSystemTestEnv.h"] = Pattern("\\bstd\\s*::\\s*initializer_list(?![A-Za-z0-9_])"),
    };

    // OS별 전처리기 분기다(C++23 #elifdef·#elifndef 포함). Base/Compiler.h만 ROCKS_PLATFORM_* 정의·검증을 위해 쓸 수 있다.
    private const string BannedPlatformBranch =
        "#\\s*(?:if|ifdef|ifndef|elif|elifdef|elifndef)\\b[^\\n]*(?:_WIN32|_WIN64|__APPLE__|__linux__|ROCKS_PLATFORM_)";

    // OS 헤더·OS API 호출이다. Compiler.h를 포함해 native backend 밖 어디에도 둘 수 없다.
    private const string BannedPlatformDependency =
        "#\\s*include\\s*[<\"](?:[Ww]indows|windowsx|synchapi|processthreadsapi|pthread|semaphore|unistd|mach/[^>\"]+)\\.h[>\"]" +
        "|\\b(?:CreateThread|WaitForSingleObject|pthread_create|pthread_join|pthread_mutex_lock|pthread_cond_wait|Sleep|nanosleep)\\s*\\(";

    private static readonly Regex BannedPlatform = Pattern(BannedPlatformBranch + "|" + BannedPlatformDependency);
    private static readonly Regex BannedPlatformDependencyOnly = Pattern(BannedPlatformDependency);

    // #pragma와 같은 억제를 매크로 형태(_Pragma("..."), MSVC __pragma(...))로 쓰는 경우도 거부한다.
    private static readonly Regex BannedSuppression = Pattern(
        "^\\s*#\\s*pragma\\s+(?:warning\\s*\\(\\s*(?:disable|[0-3])\\b|(?:clang|GCC)\\s+diagnostic\\s+(?:ignored|warning)\\b)" +
        "|\\b_Pragma\\s*\\(\\s*\"\\s*(?:clang|GCC)\\s+diagnostic\\s+(?:ignored|warning)\\b" +
        "|\\b__pragma\\s*\\(\\s*warning\\s*\\(\\s*(?:disable|[0-3])\\b" +
        "|^\\s*#\\s*define\\s+(?:_CRT_SECURE_NO_WARNINGS|_SCL_SECURE_NO_WARNINGS)\\b");

    private static readonly Regex SuppressedFlag = Pattern(
        "^(?:/WX-|/W[0-3]|/w(?:d[0-9]+)?|(?:/clang:)?(?:-w|-Wno-.+))$");

    private static readonly Regex PythonInvocation = Pattern(
        "\\bpython(?:3(?:\\.[0-9]+)?)?(?:\\.exe)?\\b|setup-python\\b|[^\\s\"']+\\.py(?:[\\s\"']|$)");

    // 엔진 런타임·프로그램·플러그인 소스다. 테스트(모듈의 Tests/, 테스트 runner)와 테스트 지원 코드는
    // STL 금지 대상이 아니다(STL 호환 테스트가 STL을 직접 쓴다).
    private static readonly string[] RuntimeRoots = ["Core/Source/Runtime", "Engine/Source", "Engine/Plugins", "Programs"];

    // 엔진이 소유한 C++ 소스의 최상위 폴더다(서식·경고·플랫폼 경계 검사 범위).
    private static readonly string[] OwnedSourceRoots = ["Core", "Engine", "Programs", "Templates"];

    // 시험 실행 파일에 들어가는 소스다. 모듈 시험은 <루트>/Source/<그룹>/<모듈>/Tests/ 아래와 엔진 플러그인의
    // Engine/Plugins/…/<플러그인>/Source/<모듈>/Tests/ 아래(FoundationTests.Build.cs가 모으는 곳 — BuildTargets 3.9절 BD40·BD42)이고
    // runner는 Programs/FoundationTests/다. 모듈 Private/ 아래의 Tests 디렉터리(UE의 Private/Tests 관례)는 모듈 소스로
    // 컴파일되어 출하되므로 시험 소스가 아니다.
    private static bool IsTestSource(string relative)
    {
        string[] parts = relative.Split('/');
        return (parts.Length > 5 && parts[1] == "Source" && parts[4] == "Tests") || IsPluginModuleSubfolder(parts, "Tests") ||
               relative.StartsWith("Programs/FoundationTests/", StringComparison.Ordinal);
    }

    // Engine/Plugins/…/Source/<모듈>/<folder>/ 아래 파일인가(플러그인 모듈의 하위 폴더).
    private static bool IsPluginModuleSubfolder(string[] parts, string folder)
    {
        if (parts.Length < 7 || parts[0] != "Engine" || parts[1] != "Plugins")
        {
            return false;
        }

        for (int index = 3; index + 3 < parts.Length; ++index)
        {
            if (parts[index] == "Source" && parts[index + 2] == folder)
            {
                return true;
            }
        }

        return false;
    }

    // 리플렉션 필드 템플릿(rocks::Array·ObjectRefArray·StructRefArray·ObjectRefMap·ObjectRef·WeakObjectRef·SoftObjectRef·ClassRef)의 명시적 인스턴스화·extern
    // template 선언이다. 그런 선언이 보이면 Clang이 필드 타입을 desugar 정규 철자가 아니라 작성 철자로 출력할 수 있어
    // MetaCompiler의 원소·대상 해석(Binds 미러 조회 등)이 어긋난다(Docs/Design/ReflectionFoundations.ko.md 5.6절). 명시적
    // 특수화(template <>)와 부분 특수화는 대상이 아니다. 주석·문자열을 지운 텍스트 전체에 맞추므로 여러 줄에 걸친 선언도 찾고
    // 주석 안 예시는 잡지 않는다.
    private static readonly Regex ReflectionTemplateInstantiation = Pattern(
        "\\btemplate\\s+(?:class|struct)\\s+(?:::\\s*)?(?:rocks\\s*::\\s*)?(?:Array|ObjectRefArray|StructRefArray|ObjectRefMap|ObjectRef|WeakObjectRef|SoftObjectRef|ClassRef)\\s*<");

    public static IReadOnlyList<CheckFailure> Runtime(string root)
    {
        List<CheckFailure> failures = [];
        // 인스턴스화 금지는 리플렉션 헤더가 있을 수 있는 모든 소유 소스(Developer·시험·템플릿 포함)에 건다.
        foreach (string path in NativeSources(root, OwnedSourceRoots))
        {
            string code = WithoutCommentsAndLiterals(PolicySources.ReadText(path));
            foreach (Match match in ReflectionTemplateInstantiation.Matches(code))
            {
                int line = 1 + code.AsSpan(0, match.Index).Count('\n');
                failures.Add(new(Relative(root, path), line, "reflection-container-instantiation",
                    "explicit instantiation or extern template of a reflected field template (rocks::Array/ObjectRefArray/StructRefArray/ObjectRefMap/ObjectRef/WeakObjectRef/SoftObjectRef/ClassRef)"));
            }
        }

        foreach (string path in NativeSources(root, RuntimeRoots))
        {
            string relative = Relative(root, path);
            if (IsTestSource(relative))
            {
                continue;
            }

            RuntimeStdAllowances.TryGetValue(relative, out Regex? allowance);
            int line = 0;
            foreach (string text in PolicySources.ReadLines(path))
            {
                ++line;
                string checkedText = allowance is null ? text : allowance.Replace(text, " ");
                if (BannedRuntime.IsMatch(checkedText))
                {
                    failures.Add(new(relative, line, "runtime-stl", "forbidden runtime STL use"));
                }
            }
        }

        return failures;
    }

    // 경고 억제를 허용하는 파일이다: 고칠 수 없는(재배포 금지 원본) vendor SDK 헤더를 들이는 한 자리만 그 헤더의 경고를 끈다(UE
    // THIRD_PARTY_INCLUDES_START·END 대응 — Docs/Design/Renderer 50.7절).
    private static readonly HashSet<string> SourceWarningAllowances = new(StringComparer.Ordinal)
    {
        "Engine/Plugins/Runtime/NvidiaDlss/Source/NvidiaDlssUpscaler/Private/Win64/NvidiaDlssApi.h"
    };

    public static IReadOnlyList<CheckFailure> SourceWarnings(string root) =>
        [.. Scan(root, OwnedSourceRoots, BannedSuppression, "warning-source", "owned source suppresses warnings")
            .Where(failure => !SourceWarningAllowances.Contains(failure.Path))];

    private static readonly Regex OptimizationOverride = Pattern(
        "\\bROCKS_(?:DISABLE|ENABLE)_OPTIMIZATION\\b|#\\s*pragma\\s+(?:clang\\s+)?optimize\\b|_Pragma\\s*\\(\\s*\"(?:clang\\s+)?optimize\\b" +
        "|\\[\\[\\s*clang\\s*::\\s*optnone\\s*\\]\\]|__attribute__\\s*\\(\\(\\s*optnone\\b");

    private static readonly Regex NeverOptimizedRule = Pattern("\\bCodeOptimization\\s*\\.\\s*Never\\b");

    // 강제 인라인은 쓰지 않는다(인라인 판단은 Clang 최적화·ThinLTO에 맡긴다).
    private static readonly Regex ForcedInline = Pattern(
        "__attribute__\\s*\\(\\(\\s*(?:__)?always_inline|\\[\\[\\s*(?:clang|gnu)\\s*::\\s*always_inline|__forceinline\\b");

    // 최적화 인자가 정의하는 미리 정의 매크로다. Visual Studio IntelliSense는 최적화 인자를 받지 않으므로(Docs/Design/ProjectFiles.ko.md
    // 8.2절) 제품 소스가 이 매크로로 분기하면 IDE가 빌드와 다른 코드를 본다.
    private static readonly Regex IdeInvisibleMacro = Pattern("\\b__(?:OPTIMIZE|OPTIMIZE_SIZE|NO_INLINE)__\\b");

    // ide-invisible-macro 예외다: 구성별 최적화 여부(__OPTIMIZE__)가 빌드 프로필과 맞는지 검증하는 시험이다.
    private static readonly HashSet<string> IdeInvisibleMacroAllowances = new(StringComparer.Ordinal) { "Core/Source/Runtime/Base/Tests/BaseTests.cpp" };

    private const string OptimizationMacroHeader = "Core/Source/Runtime/Base/Public/Base/Compiler.h";

    /// <summary>
    /// 최적화 끄기는 디버깅 중 임시 설정이다. 제품 소스에 남으면 Development 성능이 조용히 떨어지고 Release가
    /// 최적화 없이 나가거나 깨지므로 다음을 거부한다.
    /// <list type="bullet">
    /// <item>C++: ROCKS_DISABLE_OPTIMIZATION, #pragma (clang) optimize, optnone 속성. 매크로를 정의하는
    /// Base/Compiler.h와 테스트 소스는 예외다.</item>
    /// <item>모듈 규칙(*.Build.cs): CodeOptimization.Never. Always는 의도한 성능 설정이므로 허용한다.</item>
    /// <item>강제 인라인(always_inline 속성, __forceinline): 테스트를 포함한 모든 소스(규칙 rule id
    /// forced-inline). 인라인 판단은 Clang 최적화와 ThinLTO에 맡긴다.</item>
    /// </list>
    /// </summary>
    public static IReadOnlyList<CheckFailure> OptimizationOverrides(string root)
    {
        List<CheckFailure> failures = [];
        foreach (string path in NativeSources(root, OwnedSourceRoots))
        {
            string relative = Relative(root, path);
            if (relative == OptimizationMacroHeader)
            {
                continue;
            }

            ScanFile(path, relative, ForcedInline, "forced-inline",
                "forced inlining is not used; let Clang optimization and ThinLTO decide", failures);
            // 최적화 미리 정의 매크로는 시험 소스를 포함해 거부한다(주석·리터럴은 지우고 본다). 빌드 구성 매크로 자체를 검증하는 시험만
            // 예외다.
            if (!IdeInvisibleMacroAllowances.Contains(relative))
            {
                int line = 0;
                foreach (string text in WithoutCommentsAndLiterals(PolicySources.ReadText(path)).Split('\n'))
                {
                    ++line;
                    if (IdeInvisibleMacro.IsMatch(text))
                    {
                        failures.Add(new(relative, line, "ide-invisible-macro",
                            "optimization predefined macros (__OPTIMIZE__, __OPTIMIZE_SIZE__, __NO_INLINE__) are not visible to IDE IntelliSense"));
                    }
                }
            }

            if (IsTestSource(relative))
            {
                continue;
            }

            ScanFile(path, relative, OptimizationOverride, "optimization-override",
                "temporary optimization override left in product source", failures);
        }

        foreach (string path in Files(root, OwnedSourceRoots).Where(path => path.EndsWith(".Build.cs", StringComparison.Ordinal)))
        {
            ScanFile(path, Relative(root, path), NeverOptimizedRule, "optimization-override",
                "module rule disables optimization (CodeOptimization.Never is for local debugging only)", failures);
        }

        return failures;
    }

    public static IReadOnlyList<CheckFailure> PlatformBoundary(string root)
    {
        List<CheckFailure> failures = [];
        foreach (string path in NativeSources(root, OwnedSourceRoots))
        {
            string relative = Relative(root, path);
            if (IsUnderWindowsPublicHeaders(relative))
            {
                if (!IsWindowsPublicHeader(relative))
                {
                    failures.Add(new(relative, 1, "platform-boundary",
                        "Platform/Win64 holds only headers directly in the directory (no subdirectories or sources)"));
                }
                else if (ReincludedWindowsHeaders.Contains(relative, StringComparer.Ordinal))
                {
                    if (!HasWindowsOnlyGuard(PolicySources.ReadText(path), reincluded: true))
                    {
                        failures.Add(new(relative, 1, "platform-boundary",
                            "this Platform/Win64 header is included repeatedly: it has no #pragma once and wraps its content in " +
                            "#if ROCKS_PLATFORM_WINDOWS after #include <Base/Compiler.h>"));
                    }
                }
                else if (!HasWindowsOnlyGuard(PolicySources.ReadText(path), reincluded: false))
                {
                    failures.Add(new(relative, 1, "platform-boundary",
                        "Platform/Win64 header must wrap its content in #if ROCKS_PLATFORM_WINDOWS after #include <Base/Compiler.h>"));
                }
            }

            // Windows 전용 공개 헤더는 Windows native backend 소스만 포함한다(다른 플랫폼에서는 빈 헤더라 쓰면 선언이 없다).
            if (!IsWindowsNativeBackend(relative))
            {
                ScanFile(path, relative, WindowsPublicHeaderInclude, "platform-boundary",
                    "Platform/Win64 header included outside a Windows native backend", failures);
            }

            if (IsNativeBackend(relative))
            {
                continue;
            }

            // Base/Compiler.h는 ROCKS_PLATFORM_*를 정의하고 컴파일 대상과 맞는지 검증하는 정의 지점이고, Launch/EntryPoint.h는 플랫폼
            // 진입 기호(wmain·wWinMain·main)를 고르는 매크로라 OS 분기만 허용한다. OS 헤더·API는 여전히 막는다.
            bool branchAllowed = relative == TargetMacroDefinitionHeader || relative == LaunchEntryPointHeader;
            ScanFile(path, relative, branchAllowed ? BannedPlatformDependencyOnly : BannedPlatform,
                "platform-boundary", "OS dependency outside native backend", failures);
        }

        return failures;
    }

    /// <summary>
    /// 명시 선택한 native backend만 허용한다. 유사 접두사 디렉터리는 예외가 아니다.
    /// <list type="bullet">
    /// <item>Core/Source/Runtime/PlatformBase/Private/{Win64,Mac,Posix,Apple,Android,IOS}/</item>
    /// <item>Core/Source/Developer/TestSupport/Private/{Win64,Mac,Posix,Apple,Android,IOS}/</item>
    /// <item>Core/Source/Runtime/PlatformBase/Public/Platform/Win64/*.h(바로 아래 헤더만): Windows 전용 공개 헤더(ComRef·WideString).
    /// 내용 전체를 <c>#if ROCKS_PLATFORM_WINDOWS</c>로 감싸 다른 플랫폼에서는 비고(공개 헤더 단독 컴파일 검사), native backend 소스만
    /// 포함한다. PlatformBoundary가 감쌈·위치·포함 범위를 검사한다.</item>
    /// <item>Programs/Commandlet/Private/Win64/</item>
    /// <item>Programs/AudioBench/Private/{Win64,Mac}/: 오디오 부하 측정 도구의 기기 설명(CPU 이름·OS·주파수·전원).</item>
    /// <item>Programs/Sandbox/Private/Win64/: 장치 자기 시험이 native D3D12 queue를 세워 두는 문(D3D12QueueGate).</item>
    /// <item>Programs/PackageLauncher/Private/Win64/: 압축본의 실행 파일이 게임의 창 찾기, 두 번 실행 판정, 알림 상자에 쓰는 Win32 API.</item>
    /// <item>Programs/LaunchTests/Private/{Win64,Posix}/: Launch 내장 모드 시험 호스트(호스트 진입점·처리되지 않은 예외 처리).</item>
    /// <item>Engine/Source/{Runtime,Developer,Editor}/&lt;Module&gt;/Private/{Win64,Mac,Posix,Apple,Android,IOS}/: 창·그래픽
    /// backend처럼 OS SDK를 직접 쓰는 엔진 모듈 구현. 공개 헤더(Public/)와 공통 구현은 여전히 금지다.</item>
    /// <item>Engine/Plugins/.../&lt;Plugin&gt;/Source/&lt;Module&gt;/Private/{Win64,Mac,Posix,Apple,Android,IOS}/: 플러그인 모듈의 같은 자리
    /// (vendor SDK를 쓰는 업스케일러 플러그인 — Docs/Design/Renderer 50.7·50.8절).</item>
    /// </list>
    /// </summary>
    public static bool IsNativeBackend(string relative)
    {
        string[] parts = relative.Replace('\\', '/').Split('/');
        if (parts.Length >= 5 && parts[0] == "Programs" && parts[1] == "Commandlet" && parts[2] == "Private")
        {
            return parts[3] == "Win64";
        }

        // 오디오 부하 측정 도구의 기기 설명(CPU 이름·OS·주파수·전원 — Docs/Design/AudioSystem 3.50.10절)이다.
        if (parts.Length >= 5 && parts[0] == "Programs" && parts[1] == "AudioBench" && parts[2] == "Private")
        {
            return parts[3] is "Win64" or "Mac";
        }

        // 장치 자기 시험이 GPU가 앞 제출을 쥔 상태를 만들려고 native D3D12 queue를 세운다(Docs/Design/RenderBase).
        if (parts.Length >= 5 && parts[0] == "Programs" && parts[1] == "Sandbox" && parts[2] == "Private")
        {
            return parts[3] == "Win64";
        }

        // 압축본의 실행 파일이다(Windows 전용 — Docs/Design/PackageLauncher.ko.md 4장).
        if (parts.Length >= 5 && parts[0] == "Programs" && parts[1] == "PackageLauncher" && parts[2] == "Private")
        {
            return parts[3] == "Win64";
        }

        // Launch 시험 실행 파일의 내장 호스트(자기 진입점과 OS 크래시 처리를 가진 호스트, CrashHandlingAndLaunch.ko.md 8.8절).
        if (parts.Length >= 5 && parts[0] == "Programs" && parts[1] == "LaunchTests" && parts[2] == "Private")
        {
            return parts[3] is "Win64" or "Posix";
        }

        if (parts.Length >= 7 && parts[0] == "Engine" && parts[1] == "Source" &&
            parts[2] is "Runtime" or "Developer" or "Editor" && parts[4] == "Private")
        {
            return parts[5] is "Win64" or "Mac" or "Posix" or "Apple" or "Android" or "IOS";
        }

        // 플러그인 모듈의 플랫폼 구현이다(Engine/Plugins/<분류...>/<플러그인>/Source/<모듈>/Private/<플랫폼>/).
        if (parts.Length >= 8 && parts[0] == "Engine" && parts[1] == "Plugins")
        {
            int source = Array.IndexOf(parts, "Source", 3);
            return source > 0 && parts.Length >= source + 5 && parts[source + 2] == "Private" &&
                   parts[source + 3] is "Win64" or "Mac" or "Posix" or "Apple" or "Android" or "IOS";
        }

        // Windows 전용 공개 헤더(COM 참조·UTF-16 변환)다. 바로 아래 .h만이며 다른 모듈의 Private/Win64 구현만 포함한다.
        if (IsUnderWindowsPublicHeaders(relative))
        {
            return IsWindowsPublicHeader(relative);
        }

        if (parts.Length < 7 || parts[0] != "Core" || parts[1] != "Source" || parts[4] != "Private")
        {
            return false;
        }

        bool platform = parts[5] is "Win64" or "Mac" or "Posix" or "Apple" or "Android" or "IOS";
        // Launch의 Android 액티비티 층(Private/Android — Launch.Build.cs가 Android에서만 빌드한다)은 looper pipe 같은 OS API를 쓴다
        // (Docs/Design/AndroidPlatform.ko.md 3절, AudioSystem 3.57.45.7절).
        return (parts[2] == "Runtime" && parts[3] == "PlatformBase" && platform) ||
               (parts[2] == "Developer" && parts[3] == "TestSupport" && platform) ||
               (parts[2] == "Runtime" && parts[3] == "Launch" && parts[5] == "Android");
    }

    // 플랫폼 진입점 매크로 헤더다(D3·D7). 진입 기호를 플랫폼마다 고르는 것이 이 헤더의 일이다.
    private const string LaunchEntryPointHeader = "Core/Source/Runtime/Launch/Public/Launch/EntryPoint.h";

    private const string WindowsPublicHeaderDirectory = "Core/Source/Runtime/PlatformBase/Public/Platform/Win64/";

    // Windows 전용 공개 헤더를 포함하는 줄이다(<Platform/Win64/...>, "Platform/Win64/...").
    private static readonly Regex WindowsPublicHeaderInclude = Pattern("^\\s*#\\s*include\\s*[<\"]Platform/Win64/");

    // Windows 전용 공개 헤더의 틀이다. 주석을 뺀 비지 않은 줄이 #pragma once, #include <Base/Compiler.h>,
    // #if ROCKS_PLATFORM_WINDOWS로 시작하고 #endif로 끝나야 한다(다른 플랫폼에서는 아무 선언도 만들지 않는다).
    private static readonly Regex PragmaOnceLine = Pattern("^#\\s*pragma\\s+once$");
    private static readonly Regex CompilerIncludeLine = Pattern("^#\\s*include\\s*<Base/Compiler\\.h>$");
    private static readonly Regex WindowsGuardLine = Pattern("^#\\s*if\\s+ROCKS_PLATFORM_WINDOWS$");
    private static readonly Regex EndifLine = Pattern("^#\\s*endif$");

    // Windows용 native backend(경로의 플랫폼 디렉터리가 Win64)인지다.
    private static bool IsWindowsNativeBackend(string relative) =>
        IsNativeBackend(relative) && relative.Replace('\\', '/').Split('/').Contains("Win64");

    private static bool IsUnderWindowsPublicHeaders(string relative) =>
        relative.Replace('\\', '/').StartsWith(WindowsPublicHeaderDirectory, StringComparison.Ordinal);

    // 디렉터리 바로 아래의 .h만 Windows 전용 공개 헤더다(하위 디렉터리·소스 파일은 아니다).
    private static bool IsWindowsPublicHeader(string relative)
    {
        string normalized = relative.Replace('\\', '/');
        string name = normalized[WindowsPublicHeaderDirectory.Length..];
        return IsUnderWindowsPublicHeaders(normalized) && name.Length > 2 && !name.Contains('/') &&
            name.EndsWith(".h", StringComparison.Ordinal);
    }

    // 여러 번 include하는 조각이라 #pragma once가 없는 Windows 전용 공개 헤더다: Windows SDK 헤더를 감싸는 쌍이다
    // (Docs/Design/UnityBuildPch.ko.md 6.1절 "매크로를 남기는 헤더"). 나머지 틀은 다른 Windows 전용 공개 헤더와 같다.
    private static readonly string[] ReincludedWindowsHeaders =
    [
        WindowsPublicHeaderDirectory + "WindowsHeadersBegin.h", WindowsPublicHeaderDirectory + "WindowsHeadersEnd.h"
    ];

    // reincluded면 #pragma once 없이 #include <Base/Compiler.h>로 시작해야 한다(#pragma once가 있으면 두 번째 include가 비어
    // 매크로를 되돌리거나 숨기지 못한다). #pragma once는 어느 줄에 있어도(#if 안이어도) 파일 전체에 듣는다.
    private static bool HasWindowsOnlyGuard(string text, bool reincluded)
    {
        string[] lines = WithoutComments(text).Split('\n').Select(line => line.Trim()).Where(line => line.Length != 0).ToArray();
        int include = reincluded ? 0 : 1;
        return lines.Length >= include + 3 && (reincluded ? !lines.Any(PragmaOnceLine.IsMatch) : PragmaOnceLine.IsMatch(lines[0])) &&
            CompilerIncludeLine.IsMatch(lines[include]) && WindowsGuardLine.IsMatch(lines[include + 1]) && EndifLine.IsMatch(lines[^1]);
    }

    /// <summary>shell 문자열을 실행하지 않는다. flags 검증에는 가능한 한 실제 ArgumentList를 전달한다.</summary>
    public static IReadOnlyList<CheckFailure> CompilerArguments(IReadOnlyList<string> arguments,
        string source = "<command>")
    {
        List<CheckFailure> failures = [];
        bool windows = arguments.Contains("/WX", StringComparer.Ordinal);
        if (!windows && !arguments.Contains("-Werror", StringComparer.Ordinal))
        {
            Fail("missing warnings-as-errors");
        }

        foreach (string flag in windows ? new[] { "/W4" } : ["-Wall", "-Wextra", "-Wpedantic"])
        {
            if (!arguments.Contains(flag, StringComparer.Ordinal))
            {
                Fail("missing required warning flag: " + flag);
            }
        }

        foreach (string argument in arguments)
        {
            if (SuppressedFlag.IsMatch(argument))
            {
                Fail("warning suppression or reduced warning level: " + argument);
            }

            if (argument.Contains("_CRT_SECURE_NO_WARNINGS", StringComparison.Ordinal) ||
                argument.Contains("_SCL_SECURE_NO_WARNINGS", StringComparison.Ordinal))
            {
                Fail("global deprecation suppression: " + argument);
            }

            if (argument.StartsWith('@'))
            {
                Fail("unexpanded response file; audit the expanded compiler arguments");
            }
        }

        return failures;
        void Fail(string message) => failures.Add(new(source, 0, "warning-command", message));
    }

    public static IReadOnlyList<CheckFailure> CompilerCommand(string command, string source = "<command>")
    {
        try
        {
            return CompilerArguments(SplitCommand(command), source);
        }
        catch (FormatException error)
        {
            return [new(source, 0, "warning-command", error.Message)];
        }
    }

    public static IReadOnlyList<CheckFailure> CompilationDatabase(string path)
    {
        using JsonDocument document = JsonDocument.Parse(PolicySources.ReadText(path));
        List<CheckFailure> failures = [];
        if (document.RootElement.ValueKind != JsonValueKind.Array || document.RootElement.GetArrayLength() == 0)
        {
            return [new(path, 0, "warning-database", "empty or invalid compilation database")];
        }

        foreach (JsonElement entry in document.RootElement.EnumerateArray())
        {
            string file = entry.TryGetProperty("file", out var name) ? name.GetString() ?? path : path;
            string? directory = entry.TryGetProperty("directory", out var folder) ? folder.GetString() : null;
            if (entry.TryGetProperty("arguments", out JsonElement values) && values.ValueKind == JsonValueKind.Array)
            {
                string[] arguments = values.EnumerateArray().Select(value =>
                    value.GetString() ?? throw new FormatException("null compiler argument")).ToArray();
                failures.AddRange(CompilerArguments(arguments, file));
                failures.AddRange(LanguageArguments(arguments, file, directory));
            }
            else if (entry.TryGetProperty("command", out JsonElement command))
            {
                failures.AddRange(CompilerCommand(command.GetString() ?? "", file));
                try
                {
                    failures.AddRange(LanguageArguments(SplitCommand(command.GetString() ?? ""), file, directory));
                }
                catch (FormatException) { } // CompilerCommand가 이미 형식 오류를 보고했다.
            }
            else
            {
                failures.Add(new(file, 0, "warning-database", "missing compiler command/arguments"));
            }
        }

        return failures;
    }

    /// <summary>
    /// 오프라인 도구 빌드 workflow다. 기본 빌드·시험 경로가 아니며 업스트림 빌드(DXC·SPIRV-Tools)가 Python으로 표를 생성하므로
    /// <see cref="PythonFreeMainPath"/>에서 이 파일 하나만 명시 제외한다(Docs/Design/ShaderSystem 8절 4항).
    /// </summary>
    public const string ThirdPartyToolsWorkflow = ".github/workflows/third-party-tools.yml";

    /// <summary>
    /// 새 MSBuild/CLI/workflow/launcher만 검사한다. 보존된 .py와 시험 fixture는 실행 경로가 아니다. 오프라인 도구 빌드 workflow
    /// (<see cref="ThirdPartyToolsWorkflow"/>)만 명시 제외한다.
    /// </summary>
    public static IReadOnlyList<CheckFailure> PythonFreeMainPath(string root)
    {
        List<CheckFailure> failures = [];
        foreach (string path in Files(root, ["Programs", "Build", ".github"]))
        {
            string relative = Relative(root, path);
            if (relative.StartsWith("Programs/Rocks.ToolTests/", StringComparison.Ordinal) ||
                relative.StartsWith("Programs/Rocks.Tooling.Checks/", StringComparison.Ordinal) ||
                relative == ThirdPartyToolsWorkflow)
            {
                continue;
            }

            string extension = Path.GetExtension(path).ToLowerInvariant();
            if (extension is not (".cs" or ".csproj" or ".props" or ".targets" or ".proj" or ".ps1" or ".cmd" or ".sh" or ".yml" or ".yaml"))
            {
                continue;
            }

            int line = 0;
            foreach (string text in PolicySources.ReadLines(path))
            {
                ++line;
                string trimmed = text.TrimStart();
                if (trimmed.StartsWith("//", StringComparison.Ordinal) || trimmed.StartsWith('#'))
                {
                    continue;
                }

                if (PythonInvocation.IsMatch(text))
                {
                    failures.Add(new(relative, line, "python-main-path", "Python dependency in an active tool entry point"));
                }
            }
        }

        return failures;
    }

    /// <summary>
    /// 엔진이 소유한 native 소스(.h·.c·.cpp·.mm)다. 외부 라이브러리 원본 디렉터리는 제외한다. 제외 범위는 각 라이브러리
    /// manifest의 <c>upstreamDirectory</c>와 정확히 같은 디렉터리뿐이다(이름이 비슷한 디렉터리·읽을 수 없는 manifest의
    /// 디렉터리는 계속 검사한다). binary 묶음과 함께 오프라인으로 빌드하는 소스(manifest의 <c>build.scripts</c>)도 엔진 타깃에
    /// 들지 않아 엔진 헤더를 쓸 수 없으므로 제외한다. 원본은 <see cref="ThirdParty"/> 검사가 SHA-256·지시문 목록으로 대신 확인한다.
    /// </summary>
    public static IReadOnlyList<string> NativeSources(string root, IReadOnlyList<string>? folders = null)
    {
        folders ??= OwnedSourceRoots;
        return PolicySources.List(root, "native:" + string.Join('|', folders), () => FindNativeSources(root, folders));
    }

    private static string[] FindNativeSources(string root, IReadOnlyList<string> folders)
    {
        IReadOnlyList<string> upstream = UpstreamDirectories(root);
        IReadOnlySet<string> offline = OfflineBuildSources(root);
        return Files(root, folders).Where(path =>
                Path.GetExtension(path).ToLowerInvariant() is ".h" or ".c" or ".cpp" or ".mm" &&
                !offline.Contains(Relative(root, path)) &&
                !upstream.Any(directory => Relative(root, path).StartsWith(directory, StringComparison.Ordinal)))
            .ToArray();
    }

    // 유효한 manifest가 build.scripts에 적은 파일(저장소 상대)이다. manifest 오류는 UpstreamDirectories처럼 무시한다.
    private static HashSet<string> OfflineBuildSources(string root)
    {
        HashSet<string> sources = new(StringComparer.Ordinal);
        foreach (string library in ThirdPartyManifest.LibraryDirectories(root))
        {
            try
            {
                foreach (string script in ThirdPartyManifest.Read(library).Binary?.Build?.Scripts ?? [])
                {
                    sources.Add($"{Relative(Path.GetFullPath(root), library)}/{script}");
                }
            }
            catch (FormatException)
            {
            }
        }

        return sources;
    }

    /// <summary>
    /// 유효한 manifest가 선언한 외부 원본 디렉터리(저장소 상대, '/'로 끝남)다. manifest 오류는 여기서 무시하고
    /// <see cref="ThirdParty"/>가 보고한다(무시된 라이브러리의 원본은 제외되지 않으므로 다른 검사에서도 드러난다).
    /// </summary>
    internal static IReadOnlyList<string> UpstreamDirectories(string root) =>
        PolicySources.List(root, "upstream", () => FindUpstreamDirectories(root));

    private static List<string> FindUpstreamDirectories(string root)
    {
        List<string> directories = [];
        foreach (string library in ThirdPartyManifest.LibraryDirectories(root))
        {
            try
            {
                ThirdPartyManifest manifest = ThirdPartyManifest.Read(library);
                if (manifest.HasUpstream)
                {
                    directories.Add($"{Relative(Path.GetFullPath(root), library)}/{manifest.UpstreamDirectory}/");
                }
            }
            catch (FormatException)
            {
            }
        }

        return directories;
    }

    internal static IEnumerable<string> Files(string root, IReadOnlyList<string> folders)
    {
        root = Path.GetFullPath(root);
        if (!Directory.Exists(root))
        {
            throw new DirectoryNotFoundException(root);
        }

        // folders는 '/'로 적으므로 GetFullPath로 구분자를 맞춘다. Path.Combine만 쓰면 Windows에서 같은 파일의 경로가 찾은 폴더에 따라
        // 달라져(C:\r\A/B\x.h와 C:\r\A\B\x.h) 경로끼리 비교하는 검사가 맥·리눅스와 다른 답을 낸다.
        return folders.Select(folder => Path.GetFullPath(folder, root)).Where(Directory.Exists)
            .SelectMany(folder => PolicySources.List(root, "files:" + folder, () => FilesBelow(root, folder)))
            .OrderBy(path => Relative(root, path), StringComparer.Ordinal).ToArray();
    }

    /// <summary>소스 최상위 폴더에 있는 모든 파일이다(링크와 산출물 폴더는 뺀다).</summary>
    internal static IEnumerable<string> OwnedFiles(string root) => Files(root, OwnedSourceRoots);

    /// <summary>path가 <see cref="OwnedFiles"/>가 훑는 폴더 안인가다. 그렇고 링크가 없었다면 목록에 없는 파일은 없는 파일이다.</summary>
    internal static bool IsListed(string root, string path)
    {
        string[] parts = Relative(root, path).Split('/');
        return OwnedSourceRoots.Contains(parts[0]) && !parts.Any(IsOutputFolder);
    }

    private static bool IsOutputFolder(string name) => name is "bin" or "obj" or "__pycache__" or "node_modules";

    // folder가 소스 최상위 폴더 안이면 그 폴더의 목록에서 고른다. 목록을 나눠 쓰지 않을 때는 최상위 폴더를 다 훑는 것이 더 비싸므로 바로 훑는다.
    private static IReadOnlyList<string> FilesBelow(string root, string folder)
    {
        string? parent = PolicySources.Shares(root)
            ? OwnedSourceRoots.Select(owned => Path.GetFullPath(owned, root)).FirstOrDefault(owned => folder.StartsWith(owned + Path.DirectorySeparatorChar, StringComparison.Ordinal))
            : null;
        if (parent is null)
        {
            return FindFiles(root, folder);
        }

        string prefix = folder + Path.DirectorySeparatorChar;
        string[] files = [.. PolicySources.List(root, "files:" + parent, () => FindFiles(root, parent)).Where(path => path.StartsWith(prefix, StringComparison.Ordinal))];
        // 링크 너머의 폴더는 최상위 목록에 없다. 그때는 folder에서 바로 훑는다.
        return files.Length != 0 ? files : FindFiles(root, folder);
    }

    // folder 아래의 모든 파일이다. 링크와 산출물 폴더는 뺀다.
    private static List<string> FindFiles(string root, string folder)
    {
        if (Relative(root, folder).Split('/').Any(IsOutputFolder))
        {
            return [];
        }

        EnumerationOptions options = new() { AttributesToSkip = 0, IgnoreInaccessible = false };
        ConcurrentQueue<string> files = [];
        ParallelReads.Walk([folder], directory =>
        {
            List<string> directories = [];
            foreach (FileSystemInfo entry in new DirectoryInfo(directory).EnumerateFileSystemInfos("*", options))
            {
                if (IsOutputFolder(entry.Name))
                {
                    continue;
                }

                if ((entry.Attributes & FileAttributes.ReparsePoint) != 0)
                {
                    PolicySources.SkippedLink(root);
                    continue;
                }

                if (entry is DirectoryInfo)
                {
                    directories.Add(entry.FullName);
                }
                else
                {
                    files.Enqueue(entry.FullName);
                }
            }

            return directories;
        });
        return [.. files];
    }

    private static IReadOnlyList<CheckFailure> Scan(string root, IReadOnlyList<string> folders,
        Regex pattern, string rule, string message)
    {
        List<CheckFailure> failures = [];
        foreach (string path in NativeSources(root, folders))
        {
            ScanFile(path, Relative(root, path), pattern, rule, message, failures);
        }

        return failures;
    }

    private static void ScanFile(string path, string relative, Regex pattern, string rule,
        string message, List<CheckFailure> failures)
    {
        int line = 0;
        foreach (string text in PolicySources.ReadLines(path))
        {
            if (pattern.IsMatch(text))
            {
                failures.Add(new(relative, ++line, rule, message));
            }
            else
            {
                ++line;
            }
        }
    }

    private static string Relative(string root, string path) => Path.GetRelativePath(root, path).Replace('\\', '/');

    // C++ 소스에서 주석과 문자열·문자 리터럴(raw 문자열 포함)을 공백으로 바꾼 텍스트다. 줄바꿈은 그대로 두어 위치의 줄 번호가
    // 원문과 같다. 숫자 구분자(1'000)는 문자 리터럴로 보지 않는다. 전처리 토큰화가 아니라 lexical 검사용 근사다.
    internal static string WithoutCommentsAndLiterals(string text) => Blanked(text, keepLiterals: false);

    // 주석만 공백으로 바꾸고 문자열·문자 리터럴은 그대로 둔 텍스트다(길이·줄 번호는 원문과 같다). 리터럴 안의 // 나 /* 는 주석으로
    // 보지 않는다.
    internal static string WithoutComments(string text) => Blanked(text, keepLiterals: true);

    // TypeScript 소스의 주석을 지운다. C 계열 규칙에 백틱 템플릿 문자열(여러 줄, `${}` 안도 리터럴로 근사)을 더한다. 정규식
    // 리터럴(/.../)은 알아보지 않는다(그 안의 따옴표가 줄 끝까지 리터럴로 읽힌다 — 근사).
    internal static string WithoutTypeScriptComments(string text) => Blanked(text, keepLiterals: true, templateLiterals: true);

    private static readonly SearchValues<char> BlankedStarts = SearchValues.Create("/R`\"'");

    private static string Blanked(string text, bool keepLiterals, bool templateLiterals = false)
    {
        StringBuilder result = new(text.Length);
        int index = 0;
        void Blank(int end)
        {
            end = Math.Min(end, text.Length);
            while (index < end)
            {
                int newline = text.IndexOf('\n', index, end - index);
                int stop = newline < 0 ? end : newline;
                result.Append(' ', stop - index);
                index = stop;
                if (newline >= 0)
                {
                    result.Append('\n');
                    ++index;
                }
            }
        }

        void Keep(int end)
        {
            end = Math.Min(end, text.Length);
            if (index < end)
            {
                result.Append(text, index, end - index);
                index = end;
            }
        }

        while (index < text.Length)
        {
            // 아래 갈래가 시작하는 글자가 나올 때까지는 그대로 옮긴다.
            int special = text.AsSpan(index).IndexOfAny(BlankedStarts);
            Keep(special < 0 ? text.Length : index + special);
            if (index >= text.Length)
            {
                break;
            }

            char c = text[index];
            char next = index + 1 < text.Length ? text[index + 1] : '\0';
            if (c == '/' && next == '/')
            {
                int end = text.IndexOf('\n', index);
                Blank(end < 0 ? text.Length : end);
            }
            else if (c == '/' && next == '*')
            {
                int end = text.IndexOf("*/", index + 2, StringComparison.Ordinal);
                Blank(end < 0 ? text.Length : end + 2);
            }
            else if (c == 'R' && next == '"' && (index == 0 || !(char.IsAsciiLetterOrDigit(text[index - 1]) || text[index - 1] == '_')))
            {
                int open = text.IndexOf('(', index + 2);
                string delimiter = open < 0 ? "" : text[(index + 2)..open];
                int end = open < 0 ? -1 : text.IndexOf(")" + delimiter + "\"", open, StringComparison.Ordinal);
                int stop = end < 0 ? text.Length : end + delimiter.Length + 2;
                if (keepLiterals)
                {
                    Keep(stop);
                }
                else
                {
                    Blank(stop);
                }
            }
            else if (templateLiterals && c == '`')
            {
                int end = index + 1;
                while (end < text.Length && text[end] != '`')
                {
                    end += text[end] == '\\' ? 2 : 1;
                }

                int stop = Math.Min(end + 1, text.Length);
                if (keepLiterals)
                {
                    Keep(stop);
                }
                else
                {
                    Blank(stop);
                }
            }
            else if (c == '"' || (c == '\'' && (index == 0 || !char.IsAsciiLetterOrDigit(text[index - 1]))))
            {
                int end = index + 1;
                while (end < text.Length && text[end] != c && text[end] != '\n')
                {
                    end += text[end] == '\\' ? 2 : 1;
                }

                int stop = Math.Min(end + 1, text.Length);
                if (keepLiterals)
                {
                    Keep(stop);
                }
                else
                {
                    Blank(stop);
                }
            }
            else
            {
                result.Append(c);
                ++index;
            }
        }

        return result.ToString();
    }

    // compile_commands의 인용된 경로를 토큰화할 뿐 shell 확장·환경 변수·명령 실행을 하지 않는다.
    private static IReadOnlyList<string> SplitCommand(string command)
    {
        List<string> result = [];
        StringBuilder token = new();
        char quote = '\0';
        foreach (char character in command)
        {
            if (quote != '\0')
            {
                if (character == quote)
                {
                    quote = '\0';
                }
                else
                {
                    token.Append(character);
                }
            }
            else if (character is '\'' or '"')
            {
                quote = character;
            }
            else if (char.IsWhiteSpace(character))
            {
                if (token.Length > 0)
                {
                    result.Add(token.ToString());
                    token.Clear();
                }
            }
            else
            {
                token.Append(character);
            }
        }

        if (quote != '\0')
        {
            throw new FormatException("unterminated compiler command quote");
        }

        if (token.Length > 0)
        {
            result.Add(token.ToString());
        }

        return result;
    }
}
