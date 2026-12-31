using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

// 셰이더 도구 참조 정책이다(Docs/Design/ShaderSystem 9절 정책 검사). 도구 표 참조와 binary 로드를 따로 본다.
public static partial class PolicyChecks
{
    // 도구 표 모듈(Developer/ShaderToolTable)을 참조해도 되는 곳이다: 표 모듈 자신, 메인 프로세스 컴파일 관리자, 두 프로세스 공용
    // 모듈(ShaderCompilerCommon — 형식 정의가 도구 이름을 표와 대조한다), 워커(프로그램과 본체 모듈 ShaderWorker)와 그 안의 형식 모듈,
    // 도구를 여는 모듈(ShaderToolLoader), 시험 runner(EngineTests가 표·로더 시험을 링크한다). SH0 도구 스파이크는 SH1e에서 지웠다.
    private static readonly string[] ShaderToolTableUsers =
    [
        "Engine/Source/Developer/ShaderToolTable/", "Engine/Source/Developer/ShaderCompiler/", "Engine/Source/Developer/ShaderCompilerCommon/",
        "Engine/Source/Developer/ShaderWorker/", "Engine/Source/Developer/ShaderToolLoader/", "Programs/ShaderCompileWorker/",
        "Programs/FoundationTests/"
    ];

    // 도구 binary를 열어도 되는 곳이다: 워커(프로그램과 그 본체 모듈 ShaderWorker)와 그 안의 형식 모듈, 도구를 여는 모듈, 시험 runner.
    // 메인 프로세스(ShaderCompiler)는 도구 표만 쓰고 binary를 열지 않는다.
    private static readonly string[] ShaderToolLoadUsers =
    [
        "Engine/Source/Developer/ShaderToolLoader/", "Engine/Source/Developer/ShaderWorker/", "Programs/ShaderCompileWorker/",
        "Programs/FoundationTests/"
    ];

    // 워커 쪽(워커 프로그램·본체 모듈·형식 모듈)이다. 메인 프로세스 전용 모듈(ShaderCompiler — 소스 트리·키·관리자)과 에셋 너겟에 닿으면
    // 안 된다(Docs/Design/ShaderSystem 11절 8항·11.1절 SC1: 워커는 너겟을 읽거나 쓰지 않는다).
    private static readonly string[] ShaderWorkerSides = ["Engine/Source/Developer/ShaderWorker/", "Programs/ShaderCompileWorker/"];

    // 워커 쪽이 참조하면 안 되는 모듈이다(규칙 이름 문자열·include 폴더).
    private static readonly string[] ShaderWorkerForbiddenModules = ["ShaderCompiler", "AssetNugget"];

    private static readonly Regex ShaderWorkerForbiddenInclude = Pattern("#\\s*include\\s*[<\"](?:ShaderCompiler|AssetNugget)/");

    // DynamicLibrary::Open(절대 경로 열기)을 불러도 되는 곳이다: 도구 로드 허용 위치와 API 구현·시험(PlatformBase·TestSupport), 모듈
    // 로더의 Modular manifest 적재(Docs/Design/ModuleLoader 3.13절 — 엔진 모듈 공유 라이브러리를 manifest 폴더의 절대 경로로 연다).
    // 텍스처 압축 품질 대조 도구(Docs/Design/AssetSystem 12.17.6 10 — UE 클론의 ispc_texcomp.dll을 절대 경로로 여는 개발 프로그램)도
    // 파일 하나만 허용한다. Intel XeSS 플러그인은 실행 파일 폴더에 재배포한 libxess.dll을 절대 경로로 연다(Docs/Design/Renderer 50.8절 —
    // OpenSystem은 시스템 폴더만 찾는다, UE도 플러그인 Binaries 폴더의 절대 경로로 연다). 그 밖(Runtime 모듈)은 OS 공급 라이브러리를
    // 이름으로 여는 OpenSystem만 쓴다(Vulkan 로더·XInput).
    private static readonly string[] DynamicLibraryOpenUsers =
    [
        .. ShaderToolLoadUsers, "Core/Source/Runtime/PlatformBase/", "Core/Source/Developer/TestSupport/",
        "Core/Source/Runtime/ModuleLoader/Private/ModuleManifest.cpp", "Programs/TextureCodecCompare/Private/Main.cpp",
        "Engine/Plugins/Runtime/IntelXeSS/Source/IntelXeSSUpscaler/Private/Win64/IntelXeSSLibrary.",
        "Engine/Source/Runtime/WebBrowserChromium/Private/ChromiumLibrary."
    ];

    private const string ShaderFormatPrefix = "Engine/Source/Developer/ShaderFormat";

    private static readonly Regex ShaderToolTableInclude = Pattern("#\\s*include\\s*[<\"]ShaderToolTable/");

    private static readonly Regex ShaderToolLoaderInclude = Pattern("#\\s*include\\s*[<\"]ShaderToolLoader/");

    private static readonly Regex DynamicLibraryUse = Pattern("\\bDynamicLibrary\\b");

    // OpenSystem이 아닌 Open 호출이다(DynamicLibrary::Open(absolutePath)). DynamicLibrary를 쓰는 파일에서만 본다.
    private static readonly Regex AbsoluteOpenCall = Pattern("\\bOpen\\s*\\(");

    // 셰이더 도구 binary인가다: 워커가 여는 runtime·tool 파일이 있는 binary 라이브러리다. 실행 파일 옆에 복사만 하는 redist와 헤더·import
    // 라이브러리만 가진 vendor 런타임 SDK(NvidiaDlss·IntelXeSS — Docs/Design/Renderer 50.7·50.8절)는 셰이더 도구가 아니다.
    private static bool IsShaderToolBinary(ThirdPartyManifest manifest) =>
        manifest.Binary is null || manifest.Binary.Hosts.Values.Any(host =>
            host.Files.Any(file => file.Role is ThirdPartyFileRole.Runtime or ThirdPartyFileRole.Tool));

    private static bool UnderAny(string relative, IEnumerable<string> prefixes) =>
        prefixes.Any(prefix => relative.StartsWith(prefix, StringComparison.Ordinal));

    private static bool IsShaderFormatModule(string relative) =>
        relative.StartsWith(ShaderFormatPrefix, StringComparison.Ordinal) && relative.IndexOf('/', ShaderFormatPrefix.Length) > ShaderFormatPrefix.Length;

    private static bool MayUseShaderToolTable(string relative) => UnderAny(relative, ShaderToolTableUsers) || IsShaderFormatModule(relative);

    private static bool MayLoadShaderTools(string relative) => UnderAny(relative, ShaderToolLoadUsers) || IsShaderFormatModule(relative);

    private static bool IsShaderWorkerSide(string relative) => UnderAny(relative, ShaderWorkerSides) || IsShaderFormatModule(relative);

    private static bool MayOpenDynamicLibraryPath(string relative) =>
        UnderAny(relative, DynamicLibraryOpenUsers) || IsShaderFormatModule(relative);

    /// <summary>
    /// 셰이더 도구 참조 정책을 저장소의 binary manifest(Engine 루트 <c>kind: binary</c>)로 검사한다.
    /// </summary>
    public static IReadOnlyList<CheckFailure> ShaderToolReferences(string root)
    {
        List<string> libraries = [];
        List<string> headers = [];
        foreach (string library in ThirdPartyManifest.LibraryDirectories(root))
        {
            ThirdPartyManifest manifest;
            try
            {
                manifest = ThirdPartyManifest.Read(library);
            }
            catch (FormatException)
            {
                continue; // manifest 오류는 ThirdParty 검사가 보고한다.
            }

            // 셰이더 도구 binary만 본다(IsShaderToolBinary).
            if (manifest.Kind != ThirdPartyKind.Binary || !IsShaderToolBinary(manifest))
            {
                continue;
            }

            libraries.Add(manifest.Name);
            foreach (string header in manifest.AdapterHeaders)
            {
                // include 철자는 include 디렉터리 기준 경로다(예: dxc-1.9.2609/include + dxc/dxcapi.h).
                string? directory = manifest.IncludeDirectories.FirstOrDefault(include => header.StartsWith(include + "/", StringComparison.Ordinal));
                headers.Add(directory is null ? header : header[(directory.Length + 1)..]);
            }
        }

        return ShaderToolReferences(root, libraries, headers);
    }

    /// <summary>
    /// 셰이더 도구 참조 정책이다(Docs/Design/ShaderSystem 9절). 도구 표 참조와 binary 로드를 따로 본다.
    /// <list type="bullet">
    /// <item><c>shader-tool-table</c>: 도구 표 모듈(<c>"ShaderToolTable"</c> 의존, <c>&lt;ShaderToolTable/...&gt;</c> include)은
    /// Developer/ShaderCompiler·워커(Programs/ShaderCompileWorker)·Developer/ShaderFormat*·워커 자리 모듈 ShaderToolLoader·시험 runner만
    /// 참조한다. Runtime 모듈의 참조는 거부한다.</item>
    /// <item><c>shader-tool-binary-load</c>: binary를 여는 코드는 워커·ShaderFormat*·ShaderToolLoader·시험 runner에만 둔다. 다음을 거부한다:
    /// 그 밖의 규칙이 ShaderToolLoader나 binary 라이브러리(<paramref name="binaryLibraries"/>, 예: DirectXShaderCompiler)를 이름으로
    /// 참조, 그 밖의 소스가 <c>&lt;ShaderToolLoader/...&gt;</c>나 binary 공개 헤더(<paramref name="binaryHeaders"/>, 예: dxc/dxcapi.h)를
    /// include, DynamicLibrary를 쓰는 소스의 절대 경로 <c>Open(</c> 호출(PlatformBase·TestSupport·모듈 로더 manifest 적재·텍스처 압축 품질 대조 도구 제외, OS 라이브러리는 OpenSystem).</item>
    /// <item><c>shader-worker-isolation</c>: 워커 쪽(Programs/ShaderCompileWorker·Developer/ShaderWorker·Developer/ShaderFormat*)은 메인 프로세스
    /// 전용 모듈 ShaderCompiler와 AssetNugget을 규칙에서 이름으로 참조하거나 그 헤더(<c>&lt;ShaderCompiler/...&gt;</c>·
    /// <c>&lt;AssetNugget/...&gt;</c>)를 include하지 않는다(11절 8항 — 워커는 너겟을 읽거나 쓰지 않는다, 11.1절 SC1). 공용 모듈
    /// ShaderCompilerCommon은 허용한다.</item>
    /// </list>
    /// 주석은 보지 않는다. 문자열 리터럴은 보므로(의존 목록) 규칙의 설명 문자열에 모듈 이름을 따옴표로 쓰지 않는다.
    /// </summary>
    public static IReadOnlyList<CheckFailure> ShaderToolReferences(string root, IReadOnlyList<string> binaryLibraries,
        IReadOnlyList<string> binaryHeaders)
    {
        List<CheckFailure> failures = [];
        Regex binaryInclude = binaryHeaders.Count == 0
            ? Pattern("(?!)")
            : Pattern("#\\s*include\\s*[<\"](?:" + string.Join('|', binaryHeaders.Select(Regex.Escape)) + ")[>\"]");
        foreach (string path in Files(root, OwnedSourceRoots).Where(path => path.EndsWith(".Build.cs", StringComparison.Ordinal)))
        {
            string relative = Relative(root, path);
            string text = WithoutComments(File.ReadAllText(path, StrictUtf8));
            if (!MayUseShaderToolTable(relative) && text.Contains("\"ShaderToolTable\"", StringComparison.Ordinal))
            {
                failures.Add(new(relative, LineOf(text, "\"ShaderToolTable\""), "shader-tool-table",
                    "only Developer/ShaderCompiler, the shader compile worker and Developer/ShaderFormat* modules may depend on ShaderToolTable"));
            }

            if (IsShaderWorkerSide(relative))
            {
                foreach (string name in ShaderWorkerForbiddenModules)
                {
                    string literal = "\"" + name + "\"";
                    if (text.Contains(literal, StringComparison.Ordinal))
                    {
                        failures.Add(new(relative, LineOf(text, literal), "shader-worker-isolation",
                            $"the shader compile worker and Developer/ShaderFormat* modules must not depend on {name} (main process only)"));
                    }
                }
            }

            if (MayLoadShaderTools(relative))
            {
                continue;
            }

            foreach (string name in binaryLibraries.Prepend("ShaderToolLoader"))
            {
                // 그 라이브러리 자신의 모듈 규칙(<루트>/<Lib>/<Lib>.Build.cs — Docs/Design/BuildTargets 3.5절 BS3a)은 자기 이름을 적는다.
                if (relative.EndsWith("/" + name + "/" + name + ".Build.cs", StringComparison.Ordinal))
                {
                    continue;
                }

                string literal = "\"" + name + "\"";
                if (text.Contains(literal, StringComparison.Ordinal))
                {
                    failures.Add(new(relative, LineOf(text, literal), "shader-tool-binary-load",
                        $"only the shader compile worker and Developer/ShaderFormat* modules may reference {name} (tool binaries)"));
                }
            }
        }

        foreach (string path in NativeSources(root, OwnedSourceRoots))
        {
            string relative = Relative(root, path);
            string text = WithoutComments(File.ReadAllText(path, StrictUtf8));
            if (!MayUseShaderToolTable(relative))
            {
                AddMatches(relative, text, ShaderToolTableInclude, "shader-tool-table",
                    "only Developer/ShaderCompiler, the shader compile worker and Developer/ShaderFormat* modules may include the shader tool table", failures);
            }

            if (!MayLoadShaderTools(relative))
            {
                AddMatches(relative, text, ShaderToolLoaderInclude, "shader-tool-binary-load",
                    "only the shader compile worker and Developer/ShaderFormat* modules may open shader tool binaries", failures);
                AddMatches(relative, text, binaryInclude, "shader-tool-binary-load",
                    "only the shader compile worker and Developer/ShaderFormat* modules may include tool binary headers", failures);
            }

            if (IsShaderWorkerSide(relative))
            {
                AddMatches(relative, text, ShaderWorkerForbiddenInclude, "shader-worker-isolation",
                    "the shader compile worker and Developer/ShaderFormat* modules must not include main process shader compiler or asset nugget headers",
                    failures);
            }

            string code = WithoutCommentsAndLiterals(text);
            if (!MayOpenDynamicLibraryPath(relative) && DynamicLibraryUse.IsMatch(code))
            {
                AddMatches(relative, code, AbsoluteOpenCall, "shader-tool-binary-load",
                    "DynamicLibrary::Open(absolute path) is reserved for the shader compile worker; open OS libraries with OpenSystem", failures);
            }
        }

        return failures;
    }

    private static void AddMatches(string relative, string text, Regex pattern, string rule, string message, List<CheckFailure> failures)
    {
        foreach (Match match in pattern.Matches(text))
        {
            failures.Add(new(relative, 1 + text.AsSpan(0, match.Index).Count('\n'), rule, message));
        }
    }

    private static int LineOf(string text, string value) => 1 + text.AsSpan(0, text.IndexOf(value, StringComparison.Ordinal)).Count('\n');
}
