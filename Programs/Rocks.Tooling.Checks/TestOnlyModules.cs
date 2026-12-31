using System.Text.RegularExpressions;

namespace Rocks.Tooling.Checks;

/// <summary>
/// 파일이 시험 전용 모듈(Docs/Design/BuildTargets 3.3절 BD62)에 속하는지를 규칙을 평가하지 않고 답한다. 파일에서 가장 가까운 모듈 폴더
/// (<c>&lt;폴더&gt;/&lt;폴더 이름&gt;.Build.cs</c>가 있는 폴더)의 규칙 소스에서 한 줄 꼴 선언을 찾는다. 글자로 읽은 값이 규칙을 평가한 값과 같은지는
/// <see cref="PolicyChecks.TestOnlyDeclarations"/>가 본다. 폴더마다 한 번만 읽고 기억하므로 검사 한 번 동안만 쓴다. 여러 스레드에서 함께 쓰지
/// 않는다. 사용 예:
/// <code>
/// TestOnlyModules testOnly = new(root);
/// if (testOnly.Contains("Engine/Source/Developer/NetLoad/Private/NetLoad.cpp")) { continue; }
/// </code>
/// </summary>
/// <param name="root">저장소 루트.</param>
public sealed class TestOnlyModules(string root)
{
    /// <summary>모듈 규칙이 시험 전용을 선언하는 유일한 꼴이다.</summary>
    public const string Declaration = "protected override bool TestOnly => true;";

    private static readonly Regex DeclarationLine = new(@"^[ \t]*" + Regex.Escape(Declaration) + @"[ \t]*\r?$",
        RegexOptions.Multiline | RegexOptions.CultureInvariant);

    private readonly string _root = Path.GetFullPath(root);

    // 폴더(저장소 기준 상대 경로) → 그 폴더의 파일이 시험 전용인가.
    private readonly Dictionary<string, bool> _folders = new(StringComparer.Ordinal);

    /// <summary>파일이 시험 전용 모듈에 속하면 true다. 모듈 폴더 밖의 파일은 false다.</summary>
    /// <param name="relative">저장소 기준 상대 경로(<c>/</c> 구분).</param>
    public bool Contains(string relative)
    {
        int separator = relative.LastIndexOf('/');
        return separator > 0 && ContainsFolder(relative[..separator]);
    }

    /// <summary>모듈 규칙 소스에 시험 전용 선언 줄이 있으면 true다.</summary>
    /// <param name="rules">규칙 파일의 내용.</param>
    public static bool IsDeclared(string rules) => DeclarationLine.IsMatch(rules);

    /// <summary>폴더가 시험 전용 모듈의 폴더이거나 그 아래면 true다.</summary>
    /// <param name="folder">저장소 기준 상대 경로(<c>/</c> 구분, 끝 구분자 없음).</param>
    public bool ContainsFolder(string folder)
    {
        if (_folders.TryGetValue(folder, out bool known))
        {
            return known;
        }

        int separator = folder.LastIndexOf('/');
        string rules = Path.Combine(_root, folder, folder[(separator + 1)..] + ".Build.cs");
        bool testOnly = File.Exists(rules) ? IsDeclared(File.ReadAllText(rules)) : separator > 0 && ContainsFolder(folder[..separator]);
        _folders.Add(folder, testOnly);
        return testOnly;
    }
}
