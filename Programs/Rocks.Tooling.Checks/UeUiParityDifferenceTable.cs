using System.Text;
using System.Text.RegularExpressions;

namespace Rocks.Tooling.Checks;

/// <summary>
/// UI UE 기준값의 알려진 차이 표(<see cref="HeaderPath"/>)와 문서 차이 표(Docs/Design/UiToolkit/47-UeParityDump.ko.md 47.6절)가
/// 같은 (장면, 항목) 짝을 갖는지 본다(47.8절 UP4a). 헤더는 <c>KnownDifferenceTable</c> 안의 <c>{"장면", "항목",</c>으로 시작하는
/// 줄을 읽고, 문서는 <c>| 장면 | 항목 |</c> 머리 줄 아래 행의 장면 칸(<c>·</c>로 나눈 이름)과 항목 칸(backtick으로 감싼 이름)의
/// 곱을 짝으로 본다. 값 문자열과 사유는 대조하지 않는다.
/// </summary>
public static class UeUiParityDifferenceTable
{
    public const string HeaderPath = "Engine/Source/Runtime/UiFramework/Tests/UeParity/UeParityDifferences.h";
    public const string DocumentPath = "Docs/Design/UiToolkit/47-UeParityDump.ko.md";

    private const string RuleId = "ue-ui-parity-tables";
    private const string TableStart = "KnownDifferenceTable[] = {";
    private const string TableEnd = "};";
    private const string DocumentTableHeader = "| 장면 | 항목 |";
    private const string RowStart = "|";
    private const string SeparatorRowStart = "|---";
    private const char CellSeparator = '|';
    private const char Escape = '\\';
    private const string SceneSeparator = "·";
    private const int SceneCell = 1;
    private const int ItemCell = 2;
    private const int MinimumCells = 3;

    private static readonly Regex EntryPattern = new("^\\s*\\{\"(?<scene>[^\"]+)\", \"(?<item>[^\"]+)\",");
    private static readonly Regex ItemPattern = new("`(?<item>[^`]+)`");

    /// <summary>저장소의 두 표를 대조한다. 헤더가 없으면(도구가 없는 저장소) 아무것도 보지 않는다.</summary>
    public static IReadOnlyList<CheckFailure> Check(string root)
    {
        string full = Path.GetFullPath(root);
        string header = Path.Combine(full, HeaderPath);
        if (!File.Exists(header))
        {
            return [];
        }

        string document = Path.Combine(full, DocumentPath);
        if (!File.Exists(document))
        {
            return [new(DocumentPath, 0, RuleId, "the UE parity difference document is missing")];
        }

        UTF8Encoding encoding = new(false);
        return Compare(File.ReadAllLines(header, encoding), File.ReadAllLines(document, encoding));
    }

    /// <summary>헤더 줄과 문서 줄을 대조한다. 실패의 줄 번호는 1부터다.</summary>
    public static IReadOnlyList<CheckFailure> Compare(IReadOnlyList<string> headerLines, IReadOnlyList<string> documentLines)
    {
        List<CheckFailure> failures = [];
        Dictionary<(string Scene, string Item), int> entries = ReadEntries(headerLines, failures);
        Dictionary<(string Scene, string Item), int> rows = ReadRows(documentLines, failures);
        foreach (((string scene, string item), int line) in entries)
        {
            if (!rows.ContainsKey((scene, item)))
            {
                failures.Add(new(HeaderPath, line, RuleId,
                    $"difference {scene} {item} has no row in the 47.6 table of {DocumentPath}"));
            }
        }

        foreach (((string scene, string item), int line) in rows)
        {
            if (!entries.ContainsKey((scene, item)))
            {
                failures.Add(new(DocumentPath, line, RuleId,
                    $"the 47.6 table lists {scene} {item} but {HeaderPath} has no such difference"));
            }
        }

        return failures;
    }

    private static Dictionary<(string Scene, string Item), int> ReadEntries(IReadOnlyList<string> lines,
        List<CheckFailure> failures)
    {
        Dictionary<(string Scene, string Item), int> entries = [];
        int start = IndexOf(lines, line => line.Contains(TableStart, StringComparison.Ordinal), 0);
        if (start < 0)
        {
            failures.Add(new(HeaderPath, 0, RuleId, "KnownDifferenceTable was not found"));
            return entries;
        }

        for (int i = start + 1; i < lines.Count && lines[i].Trim() != TableEnd; ++i)
        {
            Match match = EntryPattern.Match(lines[i]);
            if (!match.Success)
            {
                continue;
            }

            (string, string) pair = (match.Groups["scene"].Value, match.Groups["item"].Value);
            if (!entries.TryAdd(pair, i + 1))
            {
                failures.Add(new(HeaderPath, i + 1, RuleId,
                    $"difference {pair.Item1} {pair.Item2} is listed twice (also line {entries[pair]})"));
            }
        }

        return entries;
    }

    private static Dictionary<(string Scene, string Item), int> ReadRows(IReadOnlyList<string> lines,
        List<CheckFailure> failures)
    {
        Dictionary<(string Scene, string Item), int> rows = [];
        int header = IndexOf(lines, line => line.StartsWith(DocumentTableHeader, StringComparison.Ordinal), 0);
        if (header < 0)
        {
            failures.Add(new(DocumentPath, 0, RuleId, "the 47.6 difference table header was not found"));
            return rows;
        }

        for (int i = header + 1; i < lines.Count && lines[i].StartsWith(RowStart, StringComparison.Ordinal); ++i)
        {
            if (lines[i].StartsWith(SeparatorRowStart, StringComparison.Ordinal))
            {
                continue;
            }

            List<string> cells = SplitCells(lines[i]);
            string[] scenes = cells.Count < MinimumCells
                ? []
                : [.. cells[SceneCell].Split(SceneSeparator).Select(name => name.Trim()).Where(name => name.Length > 0)];
            string[] items = cells.Count < MinimumCells
                ? []
                : [.. ItemPattern.Matches(cells[ItemCell]).Select(match => match.Groups["item"].Value)];
            if (scenes.Length == 0 || items.Length == 0)
            {
                failures.Add(new(DocumentPath, i + 1, RuleId, "a 47.6 table row needs scene names and backticked items"));
                continue;
            }

            foreach (string scene in scenes)
            {
                foreach (string item in items)
                {
                    if (!rows.TryAdd((scene, item), i + 1))
                    {
                        failures.Add(new(DocumentPath, i + 1, RuleId,
                            $"the 47.6 table lists {scene} {item} twice (also line {rows[(scene, item)]})"));
                    }
                }
            }
        }

        return rows;
    }

    // 표 행을 칸으로 나눈다. 역슬래시로 막은 '|'는 칸 안의 글자다. 첫 칸은 행 앞의 빈 칸이다.
    private static List<string> SplitCells(string row)
    {
        List<string> cells = [];
        StringBuilder cell = new();
        for (int i = 0; i < row.Length; ++i)
        {
            if (row[i] == Escape && i + 1 < row.Length && row[i + 1] == CellSeparator)
            {
                cell.Append(CellSeparator);
                ++i;
            }
            else if (row[i] == CellSeparator)
            {
                cells.Add(cell.ToString());
                cell.Clear();
            }
            else
            {
                cell.Append(row[i]);
            }
        }

        cells.Add(cell.ToString());
        return cells;
    }

    private static int IndexOf(IReadOnlyList<string> lines, Func<string, bool> predicate, int start)
    {
        for (int i = start; i < lines.Count; ++i)
        {
            if (predicate(lines[i]))
            {
                return i;
            }
        }

        return -1;
    }
}
