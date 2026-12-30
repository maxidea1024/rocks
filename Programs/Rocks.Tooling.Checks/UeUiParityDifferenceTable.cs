using System.Text;
using System.Text.RegularExpressions;

namespace Rocks.Tooling.Checks;

/// <summary>
/// UI UE 기준값의 알려진 차이 표(<see cref="HeaderPath"/>)와 문서 차이 표(Docs/Design/UiToolkit/47-UeParityDump.ko.md 47.6절)가
/// 같은 (장면, 항목) 짝을 갖는지 본다(47.8절 UP4a). 헤더는 <c>KnownDifferenceTable</c> 본문의 <c>{"장면", "항목",</c> 항목을 줄을
/// 넘어서도 읽고, 읽지 못한 <c>{</c> 줄은 실패로 본다. 문서는 47.6절 안의 표식 줄
/// (<c>&lt;!-- ue-ui-parity-differences --&gt;</c>) 바로 아래 표의 행에서 장면 칸(<c>·</c>로 나눈 이름, backtick은 벗김)과
/// 항목 칸(backtick으로 감싼 이름)의 곱을 짝으로 본다. 값 문자열과 사유는 대조하지 않는다.
/// </summary>
public static class UeUiParityDifferenceTable
{
    public const string HeaderPath = "Engine/Source/Runtime/UiFramework/Tests/UeParity/UeParityDifferences.h";
    public const string DocumentPath = "Docs/Design/UiToolkit/47-UeParityDump.ko.md";

    private const string RuleId = "ue-ui-parity-differences";
    private const string TableName = "KnownDifferenceTable[]";
    private const char TableOpen = '{';
    private const string TableEnd = "};";
    private const string SectionHeading = "### 47.6";
    private const string HeadingPrefix = "### ";
    private const string TableMarker = "<!-- ue-ui-parity-differences -->";
    private const string RowStart = "|";
    private const string SeparatorRowStart = "|---";
    private const char CellSeparator = '|';
    private const char Escape = '\\';
    private const char Backtick = '`';
    private const char NewLine = '\n';
    private const string SceneSeparator = "·";
    private const int SceneCell = 1;
    private const int ItemCell = 2;
    private const int MinimumCells = 3;
    // 차이 표 칸 수와, 행 앞뒤 '|' 바깥의 빈 칸 수다.
    private const int DifferenceColumns = 5;
    private const int RowEdgeCells = 2;

    private static readonly Regex EntryPattern = new("\\{\\s*\"(?<scene>[^\"]+)\"\\s*,\\s*\"(?<item>[^\"]+)\"\\s*,");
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

        // 47장을 장별 폴더로 나누면 이 경로와 47.6절 찾기 규칙을 함께 고친다(47.8절 UP4 상세).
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
        int name = IndexOf(lines, line => line.Contains(TableName, StringComparison.Ordinal), 0, lines.Count);
        // 여는 중괄호는 이름 줄이나 그 뒤 줄에 있다. 본문은 그 다음 줄부터 닫는 줄 앞까지다.
        int open = name < 0 ? -1 : IndexOf(lines, line => line.Contains(TableOpen), name, lines.Count);
        if (open < 0)
        {
            failures.Add(new(HeaderPath, 0, RuleId, "KnownDifferenceTable was not found"));
            return entries;
        }

        int first = open + 1;
        int end = IndexOf(lines, line => line.Trim() == TableEnd, first, lines.Count);
        if (end < 0)
        {
            failures.Add(new(HeaderPath, open + 1, RuleId, "KnownDifferenceTable is not closed"));
            return entries;
        }

        // 항목이 줄을 넘어도 읽도록 본문을 이어 붙이고, 일치 위치에서 줄 번호를 센다.
        string body = string.Join(NewLine, lines.Skip(first).Take(end - first));
        HashSet<int> readLines = [];
        foreach (Match match in EntryPattern.Matches(body))
        {
            int line = first + 1 + body.AsSpan(0, match.Index).Count(NewLine);
            readLines.Add(line);
            (string, string) pair = (match.Groups["scene"].Value, match.Groups["item"].Value);
            if (!entries.TryAdd(pair, line))
            {
                failures.Add(new(HeaderPath, line, RuleId,
                    $"difference {pair.Item1} {pair.Item2} is listed twice (also line {entries[pair]})"));
            }
        }

        // 항목 모양을 벗어난 줄(이어 붙인 문자열 등)은 조용히 빠지지 않게 실패로 본다.
        for (int i = first; i < end; ++i)
        {
            if (lines[i].TrimStart().StartsWith(TableOpen) && !readLines.Contains(i + 1))
            {
                failures.Add(new(HeaderPath, i + 1, RuleId,
                    "a KnownDifferenceTable entry must start with {\"scene\", \"item\", (one string literal each)"));
            }
        }

        return entries;
    }

    private static Dictionary<(string Scene, string Item), int> ReadRows(IReadOnlyList<string> lines,
        List<CheckFailure> failures)
    {
        Dictionary<(string Scene, string Item), int> rows = [];
        int section = IndexOf(lines, line => line.StartsWith(SectionHeading, StringComparison.Ordinal), 0, lines.Count);
        if (section < 0)
        {
            failures.Add(new(DocumentPath, 0, RuleId, "section 47.6 was not found"));
            return rows;
        }

        int sectionEnd = IndexOf(lines, line => line.StartsWith(HeadingPrefix, StringComparison.Ordinal), section + 1, lines.Count);
        sectionEnd = sectionEnd < 0 ? lines.Count : sectionEnd;
        // 47.6절에는 표가 둘 이상 있을 수 있다(UE에 맞춰 고친 차이 표 등). 차이 표는 바로 위 표식 주석 줄로 찾는다
        // (머리글 문구는 한국어라 소스 문자열로 두지 않는다).
        List<int> markers = [.. Enumerable.Range(0, lines.Count).Where(i => lines[i].Trim() == TableMarker)];
        if (markers.Count != 1 || markers[0] < section || markers[0] >= sectionEnd)
        {
            int line = markers.Count == 0 ? section + 1 : markers[^1] + 1;
            failures.Add(new(DocumentPath, line, RuleId,
                $"the document needs exactly one '{TableMarker}' line, inside section 47.6 (found {markers.Count})"));
            return rows;
        }

        int tableHeader = markers[0] + 1;
        if (tableHeader + 1 >= sectionEnd || !lines[tableHeader].StartsWith(RowStart, StringComparison.Ordinal) ||
            !lines[tableHeader + 1].StartsWith(SeparatorRowStart, StringComparison.Ordinal))
        {
            failures.Add(new(DocumentPath, markers[0] + 1, RuleId,
                $"the '{TableMarker}' line must sit right above the difference table header"));
            return rows;
        }

        // 표식 아래 표가 차이 표 모양(장면·항목·UE·Rocks·사유 다섯 칸)인지 본다 — 다른 표가 놓여도
        // 장면·항목 칸으로 잘못 읽지 않게.
        int columns = SplitCells(lines[tableHeader]).Count - RowEdgeCells;
        if (columns != DifferenceColumns)
        {
            failures.Add(new(DocumentPath, tableHeader + 1, RuleId,
                $"the difference table needs {DifferenceColumns} columns (scene, item, UE, Rocks, reason), found {columns}"));
            return rows;
        }

        for (int i = tableHeader + 1; i < sectionEnd && lines[i].StartsWith(RowStart, StringComparison.Ordinal); ++i)
        {
            if (lines[i].StartsWith(SeparatorRowStart, StringComparison.Ordinal))
            {
                continue;
            }

            List<string> cells = SplitCells(lines[i]);
            string[] scenes = cells.Count < MinimumCells
                ? []
                : [.. cells[SceneCell].Split(SceneSeparator).Select(scene => scene.Trim().Trim(Backtick)).Where(scene => scene.Length > 0)];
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

    private static int IndexOf(IReadOnlyList<string> lines, Func<string, bool> predicate, int start, int end)
    {
        for (int i = start; i < end; ++i)
        {
            if (predicate(lines[i]))
            {
                return i;
            }
        }

        return -1;
    }
}
