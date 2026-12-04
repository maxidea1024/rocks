using System.Text;
using Rocks.Build;

/// <summary>
/// 리플렉션 헤더 탐색(ReflectionHeaderScan)의 표지 판정을 파일에서 검사한다. 파일 byte 거르기(표지 낱말이 없으면 문자열로 바꾸지 않는다 —
/// Docs/Design/BuildReuse 9.2절)가 표지를 놓치지 않는지, 주석·전처리 줄 안의 낱말은 표지가 아닌지, UTF-8 BOM·UTF-16 BOM 헤더도 같은
/// 판정인지 본다.
/// </summary>
internal static class ReflectionHeaderScanTests
{
    public static void Run(string root, Action<string> pass)
    {
        string module = Path.Combine(root, "reflection-scan", "Module");
        string include = Directory.CreateDirectory(Path.Combine(module, "Public")).FullName;
        var cases = new (string Name, byte[] Bytes, bool Reflected, bool ShaderParameters)[]
        {
            ("Class.h", Utf8("#pragma once\nROCKS_CLASS()\nclass A {};\n"), true, false),
            ("Constant.h", Utf8("ROCKS_CONSTANT\nconstexpr int Value = 1;\n"), true, false),
            ("Bom.h", [0xEF, 0xBB, 0xBF, .. Utf8("ROCKS_STRUCT()\nstruct B {};\n")], true, false),
            ("Wide.h", [.. Encoding.Unicode.GetPreamble(), .. Encoding.Unicode.GetBytes("ROCKS_ENUM()\nenum class C {};\n")], true, false),
            ("Comment.h", Utf8("// ROCKS_CLASS()\n/* ROCKS_STRUCT() */\nclass D {};\n"), false, false),
            ("Define.h", Utf8("#define MAKE ROCKS_CLASS()\\\n  ROCKS_STRUCT()\nstruct E {};\n"), false, false),
            ("Middle.h", Utf8("int x; ROCKS_CLASS()\n"), false, false),
            ("Plain.h", Utf8("#pragma once\nstruct F {};\n"), false, false),
            ("Parameters.h", Utf8("ROCKS_SHADER_PARAMETERS(G)\n"), false, true)
        };
        foreach ((string name, byte[] bytes, _, _) in cases)
        {
            File.WriteAllBytes(Path.Combine(include, name), bytes);
        }

        string[] reflected = [.. ReflectionHeaderScan.Discover(module, [include], []).Select(header => header.Include)];
        string[] expected = [.. cases.Where(item => item.Reflected).Select(item => item.Name).Order(StringComparer.Ordinal)];
        Check(reflected.SequenceEqual(expected), "reflection headers: " + string.Join(",", reflected) + " instead of " + string.Join(",", expected));
        string[] parameters = [.. ReflectionHeaderScan.DiscoverShaderParameters(module, [include], []).Select(header => header.Include)];
        Check(parameters.SequenceEqual(["Parameters.h"]), "shader parameter headers: " + string.Join(",", parameters));
        foreach ((string name, byte[] bytes, bool isReflected, _) in cases)
        {
            using var reader = new StreamReader(new MemoryStream(bytes), Encoding.UTF8, detectEncodingFromByteOrderMarks: true);
            Check(ReflectionHeaderScan.HasMarkup(reader.ReadToEnd()) == isReflected, "HasMarkup must agree with the file scan for " + name);
        }

        pass("reflection header scan: byte filter keeps markup, comments and directives are not markup, UTF-8 and UTF-16 BOM, shader parameters");
    }

    private static byte[] Utf8(string text) => new UTF8Encoding(false).GetBytes(text);

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
