using Rocks.Tooling.Checks;

namespace Rocks.ToolTests;

/// <summary>
/// UI UE 기준값 차이 표 대조(<see cref="UeUiParityDifferenceTable"/> — Docs/Design/UiToolkit/47-UeParityDump.ko.md 47.8절 UP4a)의
/// 시험이다. 맞는 표는 통과하고, 빠진 행·남는 행·중복 짝·이름 없는 행은 그 파일과 줄로 실패한다. 저장소의 실제 두 표도 맞아야 한다.
/// </summary>
internal static class UeUiParityDifferenceTableTests
{
    private static readonly string[] Header =
    [
        "inline constexpr ParityDifference KnownDifferenceTable[] = {",
        "    {\"Alpha\", \"layout.a\", \"1\", \"2\",",
        "     NegativeReason},",
        "    {\"Beta\", \"focus.x.0\", \"a\", \"b\", Reason},",
        "    {\"Gamma\", \"focus.x.0\", \"a\", \"b\", Reason},",
        "};",
        "    {\"Outside\", \"layout.z\", \"1\", \"2\", Reason},",
    ];

    private static readonly string[] Document =
    [
        "### 47.6 차이 처리",
        "",
        "| 장면 | 항목 | UE | Rocks | 사유·근거 |",
        "|---|---|---|---|---|",
        "| Alpha | `layout.a` | `1` | `2` | 이유 \\| 막은 칸 |",
        "| Beta·Gamma | `focus.x.0` | `a` | `b` | 같은 원인 |",
        "",
        "| Other | `layout.z` | 표 밖 |",
    ];

    public static void Register(TestSuite suite, Options options)
    {
        suite.Add("UeParity.DifferenceTableMatches", () =>
        {
            Verify.Equal(0, UeUiParityDifferenceTable.Compare(Header, Document).Count, "matching tables pass");
        });
        suite.Add("UeParity.DifferenceTableReportsMissingRow", () =>
        {
            string[] document = [.. Document.Where(line => !line.StartsWith("| Alpha", StringComparison.Ordinal))];
            IReadOnlyList<CheckFailure> failures = UeUiParityDifferenceTable.Compare(Header, document);
            Verify.Equal(1, failures.Count, "one missing row");
            Verify.Equal(UeUiParityDifferenceTable.HeaderPath, failures[0].Path, "points at the header");
            Verify.Equal(2, failures[0].Line, "points at the entry line");
            Verify.That(failures[0].Message.Contains("Alpha layout.a", StringComparison.Ordinal), "names the pair");
        });
        suite.Add("UeParity.DifferenceTableReportsExtraRowPair", () =>
        {
            string[] header = [.. Header.Where(line => !line.Contains("\"Gamma\"", StringComparison.Ordinal))];
            IReadOnlyList<CheckFailure> failures = UeUiParityDifferenceTable.Compare(header, Document);
            Verify.Equal(1, failures.Count, "one extra pair");
            Verify.Equal(UeUiParityDifferenceTable.DocumentPath, failures[0].Path, "points at the document");
            Verify.Equal(6, failures[0].Line, "points at the row line");
            Verify.That(failures[0].Message.Contains("Gamma focus.x.0", StringComparison.Ordinal), "names the pair");
        });
        suite.Add("UeParity.DifferenceTableReportsDuplicates", () =>
        {
            string[] header = [.. Header.Take(4), "    {\"Beta\", \"focus.x.0\", \"a\", \"b\", Reason},", .. Header.Skip(4)];
            string[] document = [.. Document.Take(6), "| Beta | `focus.x.0` | `a` | `b` | 다시 |", .. Document.Skip(6)];
            IReadOnlyList<CheckFailure> failures = UeUiParityDifferenceTable.Compare(header, document);
            Verify.Equal(2, failures.Count, "one duplicate on each side");
            Verify.That(failures.Any(failure => failure.Path == UeUiParityDifferenceTable.HeaderPath && failure.Line == 5),
                "the second header entry fails");
            Verify.That(failures.Any(failure => failure.Path == UeUiParityDifferenceTable.DocumentPath && failure.Line == 7),
                "the second row fails");
        });
        suite.Add("UeParity.DifferenceTableRejectsRowsWithoutNames", () =>
        {
            string[] document = [.. Document.Take(6), "| Delta | 항목 없음 | 1 | 2 | 이유 |", .. Document.Skip(6)];
            IReadOnlyList<CheckFailure> failures = UeUiParityDifferenceTable.Compare(Header, document);
            Verify.Equal(1, failures.Count, "the unnamed row fails");
            Verify.Equal(7, failures[0].Line, "points at the row line");
            IReadOnlyList<CheckFailure> missing = UeUiParityDifferenceTable.Compare(["no table"], ["no table"]);
            Verify.Equal(2, missing.Count, "missing tables fail on both sides");
        });
        suite.Add("UeParity.DifferenceTableMatchesRepository", () =>
        {
            Verify.Equal(0, UeUiParityDifferenceTable.Check(options.Root).Count, "repository tables match");
        });
    }
}
