using System.Text.RegularExpressions;

namespace Rocks.Tooling.Checks;

// 셰이더 타입을 등록하는 모듈을 소스에서 찾는다(Docs/Design/ShaderSystem 16.7절 SSD111). 모듈의 종류·단계·링크는 ShaderTypeModules가 본다.
public static partial class PolicyChecks
{
    // 등록부와 등록 도우미를 정의하는 모듈이다. 여기만 등록부를 직접 부른다.
    private const string ShaderRegistryModule = "ShaderCore";

    private static readonly string[] ModuleSourceRoots = ["Core/Source", "Engine/Source", "Engine/Plugins"];

    private static readonly Regex ShaderTypeModuleRegistration = Pattern("\\bShaderTypeModuleRegistration\\b");

    // 등록부를 가리키는 이름이다: 선언(`ShaderTypeRegistry& registry`), 소유(`UniquePtr<ShaderTypeRegistry> registry_`), 찾은 결과(`auto* registry =
    // services.Find<ShaderTypeRegistry>()`).
    private static readonly Regex ShaderRegistryName = Pattern(
        "\\bShaderTypeRegistry\\s*>?\\s*(?:const\\b)?\\s*[&*]?\\s*(?:const\\b)?\\s*(?<name>[A-Za-z_]\\w*)\\s*[;,(){=]" +
        "|\\b(?<name>[A-Za-z_]\\w*)\\s*=[^;{}]*\\bFind\\s*<[^;{}<>]*\\bShaderTypeRegistry\\s*>");

    // 등록 호출이다. 앞의 이름(호출이면 함수 이름)이 등록부인지는 따로 본다. RegisterVertexInputTypes는 등록부에만 있는 이름이다.
    private static readonly Regex ShaderRegisterCall = Pattern(
        "(?:\\b(?<name>[A-Za-z_]\\w*)\\s*(?<call>\\(\\s*\\))?\\s*(?:\\.|->)\\s*)Register(?<inputs>VertexInputTypes)?\\s*\\(");

    /// <summary>
    /// 소스(시험 제외, 주석·문자열 제외)에 <c>ShaderTypeModuleRegistration</c>이 있는 엔진·엔진 플러그인 모듈의 이름이다(이름 순). 그것을
    /// 정의하는 ShaderCore는 뺀다. 모듈 이름은 폴더 규칙(<c>…/Source/&lt;그룹&gt;/&lt;모듈&gt;/</c>, 플러그인은 <c>…/Source/&lt;모듈&gt;/</c>)으로 안다.
    /// </summary>
    public static IReadOnlyList<string> ShaderTypeModuleNames(string root)
    {
        SortedSet<string> names = new(StringComparer.Ordinal);
        foreach ((string _, string module, string code) in ShaderTypeSources(root))
        {
            if (ShaderTypeModuleRegistration.IsMatch(code))
            {
                names.Add(module);
            }
        }

        return [.. names];
    }

    /// <summary>
    /// 엔진·엔진 플러그인 모듈은 셰이더 타입을 <c>ShaderTypeModuleRegistration</c>으로만 등록한다(rule <c>shader-type-registration</c>). 등록부의
    /// <c>Register</c>·<c>RegisterVertexInputTypes</c>를 직접 부르면 그 모듈이 <c>cooker-module-set</c> 검사에 잡히지 않는다. 실행 파일과 시험은
    /// 자기 타입을 직접 등록한다. 글자로 하는 검사다: 같은 파일(과 이름이 같은 헤더)에서 등록부로 선언한 이름과 <c>Registry()</c>를 본다.
    /// </summary>
    public static IReadOnlyList<CheckFailure> ShaderTypeRegistrations(string root)
    {
        (string Path, string Module, string Code)[] sources = [.. ShaderTypeSources(root)];

        // 파일(모듈과 확장자 뺀 이름)마다 등록부로 선언한 이름이다. 멤버는 헤더에 있고 부르는 곳은 .cpp에 있다.
        Dictionary<(string Module, string Stem), HashSet<string>> declared = [];
        foreach ((string path, string module, string code) in sources)
        {
            (string, string) key = (module, Path.GetFileNameWithoutExtension(path));
            if (!declared.TryGetValue(key, out HashSet<string>? names))
            {
                declared.Add(key, names = new(StringComparer.Ordinal));
            }

            names.UnionWith(ShaderRegistryName.Matches(code).Select(match => match.Groups["name"].Value));
        }

        List<CheckFailure> failures = [];
        foreach ((string path, string module, string code) in sources)
        {
            HashSet<string> names = declared[(module, Path.GetFileNameWithoutExtension(path))];
            foreach (Match match in ShaderRegisterCall.Matches(code))
            {
                string name = match.Groups["name"].Value;
                bool registry = match.Groups["inputs"].Success || (match.Groups["call"].Success ? name == "Registry" : names.Contains(name));
                if (registry)
                {
                    failures.Add(new(path, 1 + code.AsSpan(0, match.Index).Count('\n'), "shader-type-registration",
                        "register shader types with ShaderTypeModuleRegistration; only ShaderCore calls the registry directly"));
                }
            }
        }

        return failures;
    }

    // 셰이더 타입이나 등록이라는 말이 나오는 모듈 소스(경로, 모듈 이름, 주석과 문자열을 뺀 글)다. ShaderCore와 시험은 뺀다.
    private static IEnumerable<(string Path, string Module, string Code)> ShaderTypeSources(string root)
    {
        foreach (string path in NativeSources(root, ModuleSourceRoots))
        {
            string relative = Relative(root, path);
            string? module = SourceModuleName(relative);
            if (module is null or ShaderRegistryModule || IsTestSource(relative))
            {
                continue;
            }

            string text = File.ReadAllText(path, StrictUtf8);
            if (text.Contains("ShaderType", StringComparison.Ordinal) || text.Contains("Register", StringComparison.Ordinal))
            {
                yield return (relative, module, WithoutCommentsAndLiterals(text));
            }
        }
    }

    // 저장소 기준 경로의 모듈 이름이다. 모듈 폴더 밖이면 null이다.
    private static string? SourceModuleName(string relative)
    {
        string[] parts = relative.Split('/');
        int source = Array.IndexOf(parts, "Source");
        int module = relative.StartsWith("Engine/Plugins/", StringComparison.Ordinal) ? source + 1 : source + 2;
        return source > 0 && module < parts.Length - 1 ? parts[module] : null;
    }
}
