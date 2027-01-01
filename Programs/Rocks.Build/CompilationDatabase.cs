using System.Text;
using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.Build;

internal static class CompilationDatabase
{
    private const string ArgumentIndent = "      ";

    // JsonSerializer의 들여쓴 출력과 같은 줄 바꿈이다.
    private static readonly string Line = Environment.NewLine;

    public static string Write(string outputDirectory, string root, NativePlan plan)
    {
        string path = Path.Combine(outputDirectory, "compile_commands.json");
        // IDE·문법 검사가 읽는 중이면 잠깐 기다렸다가 바꾼다.
        AtomicFiles.WriteShared(path, Content(root, plan.LogicalCompiles));
        return path;
    }

    /// <summary>
    /// 파일의 내용이다. 글자는 <c>JsonSerializer</c>가 들여써 낸 것과 같다. 한 모듈의 명령이 함께 쓰는 앞부분(수백 개의 include)은 한 번만
    /// 글로 만든다 — 명령마다 만들면 큰 타깃에서 수백 MB를 매 빌드 다시 만든다(Docs/Design/BuildReuse 9.9절).
    /// </summary>
    internal static Utf8Content Content(string root, IReadOnlyList<LogicalCompile> compiles)
    {
        // 항상 펼친 인자를 쓴다. 실행 때 쓰는 response file(NativeCommandLine)은 여기 나타나지 않는다 — clangd·정책 감사가 실제
        // 인자를 읽어야 하고, policy는 '@' 인자를 펼치지 않은 response file로 거부한다.
        // 원본 소스마다 논리 명령 하나다(Docs/Design/UnityBuildPch.ko.md 8.6절). depfile 인자 같은 실행 전용 인자는 없다.
        var content = new Utf8Content();
        if (compiles.Count == 0)
        {
            content.Append("[]");
            return content;
        }

        var shared = new Dictionary<IReadOnlyList<string>, byte[]?>(ReferenceEqualityComparer.Instance);
        string directory = Quoted(root);
        for (int index = 0; index < compiles.Count; ++index)
        {
            LogicalCompile compile = compiles[index];
            content.Append((index == 0 ? "[" : ",") + Line + "  {" + Line + "    \"directory\": " + directory + "," + Line +
                "    \"file\": " + Quoted(compile.Source) + "," + Line + "    \"output\": " + Quoted(compile.Object) + "," + Line +
                "    \"arguments\": [" + Line + ArgumentIndent + Quoted(compile.Tool));
            IReadOnlyList<string> rest = compile.Arguments;
            if (compile.Arguments is SharedArguments arguments && SharedBytes(arguments.Common, compile.Object) is byte[] bytes)
            {
                content.AppendShared(bytes);
                rest = arguments.Own;
            }

            content.Append(Arguments(NativeAction.Resolve(rest, [compile.Object])) + Line + "    ]" + Line + "  }");
        }

        content.Append(Line + "]");
        return content;

        // 함께 쓰는 앞부분의 바이트다. object 경로로 바뀌는 자리 표시가 들어 있으면 명령마다 다르므로 null이다.
        byte[]? SharedBytes(IReadOnlyList<string> common, string objectPath)
        {
            if (!shared.TryGetValue(common, out byte[]? made))
            {
                made = NativeAction.Resolve(common, [objectPath]).SequenceEqual(common, StringComparer.Ordinal)
                    ? Encoding.UTF8.GetBytes(Arguments(common)) : null;
                shared.Add(common, made);
            }

            return made;
        }
    }

    // 배열 원소마다 앞 원소와의 쉼표부터 적는다. 첫 원소(컴파일러)는 부르는 쪽이 적는다.
    private static string Arguments(IEnumerable<string> arguments)
    {
        var text = new StringBuilder();
        foreach (string argument in arguments)
        {
            text.Append(',').Append(Line).Append(ArgumentIndent).Append(Quoted(argument));
        }

        return text.ToString();
    }

    private static string Quoted(string text) => JsonSerializer.Serialize(text);
}
