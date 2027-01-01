using System.Text;

namespace Rocks.Tooling.Common;

/// <summary>manifest 값을 생성 C++ 원문의 식으로 바꾼다(<see cref="ShaderToolTableSource"/>, <see cref="PinnedWarpSource"/>).</summary>
internal static class NativeSourceText
{
    /// <summary>64자 소문자 hex를 <c>ContentHash</c> 초기화식으로 바꾼다. null이면(system 도구) 0이다.</summary>
    public static string Digest(string? hex)
    {
        if (hex is null)
        {
            return "ContentHash{}";
        }

        var text = new StringBuilder("ContentHash{{");
        for (int index = 0; index < hex.Length; index += 2)
        {
            text.Append(index == 0 ? "0x" : ", 0x").Append(hex, index, 2);
        }

        return text.Append("}}").ToString();
    }

    /// <summary>
    /// C 문자열 리터럴로 바꾼다. 출력 가능한 ASCII만 받는다(manifest 이름·버전·경로 규칙 안의 값). 따옴표·역슬래시·물음표(trigraph 경고 방지)는
    /// escape한다.
    /// </summary>
    /// <exception cref="FormatException">출력 가능한 ASCII가 아닌 글자가 있다.</exception>
    public static string Literal(string value)
    {
        var text = new StringBuilder("\"");
        foreach (char character in value)
        {
            if (character < 0x20 || character > 0x7E)
            {
                throw new FormatException($"'{value}' cannot be written to a generated C++ source (printable ASCII only)");
            }

            if (character is '"' or '\\' or '?')
            {
                text.Append('\\');
            }

            text.Append(character);
        }

        return text.Append('"').ToString();
    }
}
