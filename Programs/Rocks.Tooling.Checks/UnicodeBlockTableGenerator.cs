using System.Text;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

/// <summary>
/// UCD의 Blocks.txt(<c>Core/Source/ThirdParty/UnicodeData</c>)에서 Core의 유니코드 블록 표(<see cref="OutputPath"/>)를 만든다. 결과는
/// 결정적이다(코드 포인트 순서·고정 서식·LF). 정책 검사 <c>unicode-block-table</c>은 저장소의 파일이 지금 원본으로 만든 결과와 byte
/// 단위로 같은지 본다. 설계: Docs/Design/CoreDataFoundations.ko.md 1.7절.
/// </summary>
public static class UnicodeBlockTableGenerator
{
    public const string OutputPath = "Core/Source/Runtime/Core/Private/Text/UnicodeBlockTable.generated.h";

    public const int GeneratorVersion = 1;

    private const string Rule = "unicode-block-table";
    private const string InputName = "Blocks.txt";
    private const int ColumnSize = 16;

    /// <summary>원본에서 생성한 헤더 텍스트다. 원본이 manifest나 형식 계약과 다르면 <see cref="FormatException"/>이다.</summary>
    public static string Generate(string root)
    {
        (string version, SortedDictionary<string, string> hashes, Dictionary<string, string[]> texts) = UnicodeTables.ReadInputs(root, [InputName]);
        List<(int First, int Last, string Name)> blocks = Parse(texts[InputName]);
        var text = new StringBuilder();
        void Line(string value = "") => text.Append(value).Append('\n');
        Line("// Generated file. Do not edit by hand: Rocks.ToolTests unicode-block-table --root . --write");
        Line($"// Unicode {version}, generator version {GeneratorVersion}. Source SHA-256:");
        Line($"//   {InputName} {hashes[InputName]}");
        Line("#pragma once");
        Line();
        Line("#include <Core/Text/UnicodeBlocks.h>");
        Line();
        Line("namespace rocks::detail::unicode {");
        Line();
        Line("inline constexpr UnicodeBlock BlockTable[] = {");
        foreach ((int first, int last, string name) in blocks)
        {
            Line($"    {{\"{name}\", 0x{first:X4}, 0x{last:X4}}},");
        }

        Line("};");
        Line();
        Line("} // namespace rocks::detail::unicode");
        return text.ToString();
    }

    /// <summary>저장소의 생성 파일이 원본으로 만든 결과와 같은지 본다(rule id <c>unicode-block-table</c>).</summary>
    public static IReadOnlyList<CheckFailure> Check(string root)
    {
        string library = Path.Combine(Path.GetFullPath(root), ThirdPartyManifest.CoreThirdPartyRoot, UnicodeTables.LibraryName);
        if (!Directory.Exists(library))
        {
            return [];
        }

        string expected;
        try
        {
            expected = Generate(root);
        }
        catch (Exception error) when (error is FormatException or IOException)
        {
            return [new(OutputPath, 0, Rule, error.Message)];
        }

        string path = Path.Combine(Path.GetFullPath(root), OutputPath);
        if (!File.Exists(path))
        {
            return [new(OutputPath, 0, Rule, "generated Unicode block table is missing (run unicode-block-table --write)")];
        }

        return File.ReadAllText(path, new UTF8Encoding(false)) == expected
            ? []
            : [new(OutputPath, 0, Rule, "generated Unicode block table is stale or edited (run unicode-block-table --write)")];
    }

    /// <summary>생성 결과를 쓴다(write가 false면 차이만 본다). 바뀌었으면(쓰기 전 기준) true다.</summary>
    public static bool Run(string root, bool write)
    {
        string expected = Generate(root);
        string path = Path.Combine(Path.GetFullPath(root), OutputPath);
        if (File.Exists(path) && File.ReadAllText(path, new UTF8Encoding(false)) == expected)
        {
            return false;
        }

        if (write)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            string temporary = path + ".tmp";
            File.WriteAllText(temporary, expected, new UTF8Encoding(false));
            File.Move(temporary, path, overwrite: true);
        }

        return true;
    }

    // 줄은 "처음..끝; 이름"이다. 조회가 이분 탐색이라 오름차순이고 겹치지 않아야 하며, 파일이 적은 규칙대로 16칸 열에 맞아야 한다.
    private static List<(int First, int Last, string Name)> Parse(string[] lines)
    {
        var blocks = new List<(int First, int Last, string Name)>();
        var names = new HashSet<string>(StringComparer.Ordinal);
        foreach (string[] fields in UnicodeTables.Records(lines))
        {
            if (fields.Length != 2 || fields[1].Length == 0)
            {
                throw new FormatException($"{InputName}: '{string.Join(';', fields)}' is not a 'first..last; name' line");
            }

            (int first, int last) = UnicodeTables.Range(fields[0]);
            string name = fields[1];
            if (!name.All(letter => char.IsAsciiLetterOrDigit(letter) || letter is ' ' or '-'))
            {
                throw new FormatException($"{InputName}: block name '{name}' has an unexpected character");
            }

            if (first % ColumnSize != 0 || last % ColumnSize != ColumnSize - 1)
            {
                throw new FormatException($"{InputName}: block {name} does not cover whole columns");
            }

            if (blocks.Count != 0 && first <= blocks[^1].Last)
            {
                throw new FormatException($"{InputName}: block {name} overlaps or precedes {blocks[^1].Name}");
            }

            if (!names.Add(name))
            {
                throw new FormatException($"{InputName}: block {name} is listed twice");
            }

            blocks.Add((first, last, name));
        }

        return blocks.Count != 0 ? blocks : throw new FormatException($"{InputName}: no blocks");
    }
}
