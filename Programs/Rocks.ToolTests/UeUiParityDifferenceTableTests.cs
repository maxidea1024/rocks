using Rocks.Tooling.Checks;

namespace Rocks.ToolTests;

/// <summary>
/// UI UE 기준값 차이 표 대조(<see cref="UeUiParityDifferenceTable"/> — Docs/Design/UiToolkit/47-UeParityDump.ko.md 47.8절 UP4a)의
/// 시험이다. 맞는 표(줄을 넘은 항목 포함)는 통과하고, 빠진 행·남는 행·중복 짝·이름 없는 행·읽지 못한 항목 줄·표식이 없거나 둘이거나 47.6절 밖인 차이 표는
/// 그 파일과 줄로 실패한다. 저장소의 실제 두 표도 맞아야 한다.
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
        "<!-- ue-ui-parity-differences -->",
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
        suite.Add("UeParity.DifferenceTableReadsWrappedEntriesAndRejectsUnreadLines", () =>
        {
            // clang-format이 장면과 항목 사이를 나눈 항목도 읽고, 장면 칸의 backtick은 벗긴다.
            string[] header = [.. Header.Take(4), "    {\"Delta\",", "     \"layout.d\", \"1\", \"2\", Reason},", .. Header.Skip(4)];
            string[] document = [.. Document.Take(6), "| `Delta` | `layout.d` | `1` | `2` | 이유 |", .. Document.Skip(6)];
            Verify.Equal(0, UeUiParityDifferenceTable.Compare(header, document).Count, "a wrapped entry matches its row");
            // 이어 붙인 문자열처럼 항목 모양을 벗어난 줄은 행이 없어도 조용히 빠지지 않는다.
            string[] joined = [.. Header.Take(4), "    {\"Epsilon\", \"layout.\" \"e\", \"1\", \"2\", Reason},", .. Header.Skip(4)];
            IReadOnlyList<CheckFailure> failures = UeUiParityDifferenceTable.Compare(joined, Document);
            Verify.Equal(1, failures.Count, "the unread entry fails");
            Verify.Equal(UeUiParityDifferenceTable.HeaderPath, failures[0].Path, "points at the header");
            Verify.Equal(5, failures[0].Line, "points at the unread line");
        });
        suite.Add("UeParity.DifferenceTableNeedsOneMarkedTableInsideTheSection", () =>
        {
            // 다른 절의 표와 47.6절 안의 표식 없는 표(UE에 맞춰 고친 차이 표 등)는 보지 않는다.
            string[] before = ["### 47.3 장면", "| 장면 | 항목 | 설명 |", "|---|---|---|", "| Alpha | `layout.a` | 다른 표 |", "", .. Document];
            Verify.Equal(0, UeUiParityDifferenceTable.Compare(Header, before).Count, "a table in another section is ignored");
            string[] unmarked = [.. Document.Take(1), "| 단계 | 항목 | 고친 곳 |", "|---|---|---|", "| UP0 | 순서 | 고침 |", "", .. Document.Skip(1)];
            Verify.Equal(0, UeUiParityDifferenceTable.Compare(Header, unmarked).Count, "an unmarked table in the section is ignored");
            string[] second = [.. Document, "", "<!-- ue-ui-parity-differences -->", "| 장면 | 항목 | 설명 |", "|---|---|---|",
                "| Alpha | `layout.a` | 다른 표 |"];
            IReadOnlyList<CheckFailure> failures = UeUiParityDifferenceTable.Compare(Header, second);
            Verify.That(failures.Any(failure => failure.Path == UeUiParityDifferenceTable.DocumentPath &&
                failure.Message.Contains("inside section 47.6 (found 2)", StringComparison.Ordinal)), "a second marked table fails");
            string[] outside = [.. Document.Take(1), "### 47.7 다른 절", .. Document.Skip(1)];
            failures = UeUiParityDifferenceTable.Compare(Header, outside);
            Verify.That(failures.Any(failure => failure.Message.Contains("inside section 47.6 (found 1)", StringComparison.Ordinal)),
                "a marked table outside section 47.6 fails");
            string[] unmarkedOnly = [.. Document.Where(line => !line.StartsWith("<!--", StringComparison.Ordinal))];
            failures = UeUiParityDifferenceTable.Compare(Header, unmarkedOnly);
            Verify.That(failures.Any(failure => failure.Message.Contains("(found 0)", StringComparison.Ordinal)), "a missing marker fails");
            string[] detached = [.. Document.Take(2), "", .. Document.Skip(2)];
            failures = UeUiParityDifferenceTable.Compare(Header, detached);
            Verify.That(failures.Any(failure => failure.Line == 2 && failure.Message.Contains("right above", StringComparison.Ordinal)),
                "a marker away from the table header fails");
            string[] narrow = [.. Document.Take(2), "| 장면 | 항목 | 설명 |", "|---|---|---|", "| Alpha | `layout.a` | 다른 표 |"];
            failures = UeUiParityDifferenceTable.Compare(Header, narrow);
            Verify.That(failures.Any(failure => failure.Line == 3 && failure.Message.Contains("needs 5 columns", StringComparison.Ordinal)),
                "a table of another shape under the marker fails");
        });
        suite.Add("UeParity.DifferenceTableMatchesRepository", () =>
        {
            Verify.Equal(0, UeUiParityDifferenceTable.Check(options.Root).Count, "repository tables match");
        });
    }
}
