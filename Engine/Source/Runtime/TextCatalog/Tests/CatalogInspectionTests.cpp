#include "TextServiceTestSupport.h"

#include <TextCatalog/CatalogInspection.h>

using namespace rocks;
namespace catalog_inspection_tests_file {

using namespace rocks::textcatalogtest;

// 검사용 읽기 시험이다(Docs/Design/Localization 7.7절 "LZ3i 구현 규칙" — 검사용 읽기, LZ3i1).

// file 경로가 suffix로 끝나는 언어 항목 가운데 key의 것이다. 없으면 nullptr다.
const TextEntryInspection* FindEntry(const TextCatalogInspection& inspection, StringView key,
                                     StringView suffix) noexcept {
    for (const TextEntryInspection& entry : inspection.entries) {
        if (entry.key == key &&
            inspection.files[entry.file].View().EndsWith(suffix, StringComparison::CaseSensitive)) {
            return &entry;
        }
    }

    return nullptr;
}

// severity이고 message에 needle이 있는 진단의 수다.
usize CountInspectionDiagnostics(const TextCatalogInspection& inspection,
                                 TextCatalogSeverity severity, StringView needle) noexcept {
    usize count = 0;
    for (const TextCatalogDiagnostic& diagnostic : inspection.diagnostics) {
        if (diagnostic.severity == severity &&
            diagnostic.message.View().Contains(needle, StringComparison::CaseSensitive)) {
            ++count;
        }
    }

    return count;
}

// 모든 발견의 수준이 종류의 표 수준(TranslatedTextIssueSeverity)과 같은지다.
bool HaveTableSeverities(const TextCatalogInspection& inspection) noexcept {
    for (const TextFindingInspection& finding : inspection.findings) {
        if (finding.severity != TranslatedTextIssueSeverity(finding.issue)) {
            return false;
        }
    }

    return true;
}

// 원문 목록과 항목 상태 여덟, 항목 검사 대상(현재·확정 전만), 발견이 진단이 아닌 findings에 있음,
// 확정 전 Warning 없음, 결과를 옮겨도 뷰가 유효함을 본다.
TEST(CatalogInspection_EntryStatuses) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Edit",
                         "    \"Edit.Copy\": { source: \"Copy\" },\n"
                         "    \"Edit.Paste\": { source: \"Paste\" },\n"
                         "    \"Edit.Cut\": { source: \"Cut {Name}\" },\n"
                         "    \"Edit.New\": { source: \"New\" },\n"
                         "    \"Edit.Old\": { source: \"Changed now\" },\n"
                         "    \"Edit.Hand\": { source: \"Hand\" },\n"
                         "    \"Edit.Bad\": { note: \"no source\" },\n"
                         "    \"Edit.Dup\": { source: \"Dup\" },\n"
                         "    \"Edit.Review\": { source: \"OK\" },\n"));
    REQUIRE(WriteCatalog(folder, "Project", "en", "en", "Game",
                         "    \"Game.Start\": { source: \"Start\" },\n"));

    SystemAllocator allocator;
    StringBuilder<4096> edit(allocator);
    AppendAcceptedEntry(edit, "Edit.Copy", "복사", "Copy");
    // 낡은 확정 항목은 검사하지 않는다(모르는 인자가 있어도 발견이 없다).
    AppendAcceptedEntry(edit, "Edit.Old", "옛 {Bogus}", "Old source");
    edit.Append("    \"Edit.Hand\": { text: \"손 {Nope}\", translatedFrom: \"Hand\" },\n"
                "    \"Edit.Cut\": { text: \"자르기\", translatedFrom: \"Cut\", accepted: "
                "\"00000000\" },\n"
                "    \"Edit.New\": { state: \"new\" },\n"
                "    \"Edit.Paste\": { text: 1, translatedFrom: \"Paste\" },\n");
    AppendAcceptedEntry(edit, "Ko.Unknown", "모름", "Unknown");
    AppendAcceptedEntry(edit, "Edit.Bad", "나쁨", "Bad");
    AppendAcceptedEntry(edit, "Edit.Dup", "중복", "Dup");
    edit.Append("    \"Edit.Review\": { text: \"OK\", translatedFrom: \"OK\", state: \"reviewed\", "
                "accepted: \"");
    edit.Append(TextAcceptanceHash("OK").View()).Append("\" },\n");
    REQUIRE(edit.Status());
    REQUIRE(WriteCatalog(folder, "Engine", "ko", "ko", "Edit", edit.View()));

    StringBuilder<1024> other(allocator);
    AppendAcceptedEntry(other, "Edit.Dup", "또 중복", "Dup");
    REQUIRE(WriteCatalog(folder, "Engine", "ko", "ko", "Other", other.View()));
    StringBuilder<1024> game(allocator);
    AppendAcceptedEntry(game, "Game.Start", "시작", "Start");
    REQUIRE(WriteCatalog(folder, "Project", "ko", "ko", "Game", game.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const String project = CatalogRootPath(folder, "Project");
    const StringView roots[] = {engine.View(), project.View()};
    auto inspected =
        InspectCultureFiles(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                            CultureTag::Parse("ko").Value());
    REQUIRE(inspected);
    const TextCatalogInspection moved = Move(inspected.Value());

    // 원문: 키 byte 순, 거부한 원문 항목(Edit.Bad)은 없다. 파일과 자리는 처음 정의한 곳이다.
    const StringView sourceKeys[] = {"Edit.Copy",  "Edit.Cut",    "Edit.Dup",
                                     "Edit.Hand",  "Edit.New",    "Edit.Old",
                                     "Edit.Paste", "Edit.Review", "Game.Start"};
    REQUIRE(moved.sources.Size() == sizeof(sourceKeys) / sizeof(sourceKeys[0]));
    for (usize index = 0; index < moved.sources.Size(); ++index) {
        CHECK(moved.sources[index].key == sourceKeys[index]);
    }

    // 거부한 원문 항목의 키는 따로 있다(옮긴 결과의 storage를 가리킨다).
    REQUIRE(moved.rejectedSources.Size() == 1);
    CHECK(moved.rejectedSources[0] == "Edit.Bad");

    CHECK(moved.sources[1].source == "Cut {Name}");
    CHECK(moved.files[moved.sources[0].file].View().EndsWith("Engine/en/Edit.json5",
                                                             StringComparison::CaseSensitive));
    // 파일 머리 다섯 줄 뒤 첫 항목이다.
    CHECK(moved.sources[0].line == 6);
    CHECK(moved.files[moved.sources[8].file].View().EndsWith("Project/en/Game.json5",
                                                             StringComparison::CaseSensitive));
    CHECK(moved.files.Size() == 5);

    const TextEntryInspection* copy = FindEntry(moved, "Edit.Copy", "ko/Edit.json5");
    REQUIRE(copy != nullptr);
    CHECK(copy->status == TextEntryStatus::Current);
    CHECK(copy->text == "복사");
    CHECK(copy->translatedFrom == "Copy");
    CHECK(copy->state == "translated");
    CHECK(copy->source == 0);
    CHECK(!copy->stale);
    CHECK(copy->findingCount == 0);
    CHECK(copy->line == 6);
    CHECK(copy->textLine == 6);
    CHECK(copy->textColumn > copy->column);

    const TextEntryInspection* old = FindEntry(moved, "Edit.Old", "ko/Edit.json5");
    REQUIRE(old != nullptr);
    CHECK(old->status == TextEntryStatus::Stale);
    CHECK(old->stale);
    CHECK(old->findingCount == 0);

    const TextEntryInspection* hand = FindEntry(moved, "Edit.Hand", "ko/Edit.json5");
    REQUIRE(hand != nullptr);
    CHECK(hand->status == TextEntryStatus::Unaccepted);
    CHECK(!hand->stale);
    CHECK(hand->state.IsEmpty());
    REQUIRE(hand->findingCount == 1);
    CHECK(hand->findingErrors == 1);
    const TextFindingInspection& handFinding = moved.findings[hand->firstFinding];
    CHECK(handFinding.issue == TranslatedTextIssue::UnknownArgument);
    CHECK(handFinding.severity == TextCatalogSeverity::Error);
    CHECK(handFinding.entry == usize(hand - moved.entries.Data()));
    CHECK(handFinding.message.View().StartsWith("text 'Edit.Hand' ",
                                                StringComparison::CaseSensitive));

    // 확정 해시가 틀린 항목은 확정 전이고, 옛 원문 위의 번역이라 stale이며, 지금 원문으로 검사한다.
    const TextEntryInspection* cut = FindEntry(moved, "Edit.Cut", "ko/Edit.json5");
    REQUIRE(cut != nullptr);
    CHECK(cut->status == TextEntryStatus::Unaccepted);
    CHECK(cut->stale);
    REQUIRE(cut->findingCount == 1);
    CHECK(cut->findingErrors == 0);
    CHECK(moved.findings[cut->firstFinding].issue == TranslatedTextIssue::MissingArgument);
    CHECK(moved.findings[cut->firstFinding].severity == TextCatalogSeverity::Warning);

    const TextEntryInspection* fresh = FindEntry(moved, "Edit.New", "ko/Edit.json5");
    REQUIRE(fresh != nullptr);
    CHECK(fresh->status == TextEntryStatus::NoText);
    CHECK(fresh->state == "new");
    CHECK(fresh->text.IsEmpty());
    CHECK(fresh->textLine == 0);

    const TextEntryInspection* paste = FindEntry(moved, "Edit.Paste", "ko/Edit.json5");
    REQUIRE(paste != nullptr);
    CHECK(paste->status == TextEntryStatus::Rejected);

    const TextEntryInspection* unknown = FindEntry(moved, "Ko.Unknown", "ko/Edit.json5");
    REQUIRE(unknown != nullptr);
    CHECK(unknown->status == TextEntryStatus::UnknownKey);
    CHECK(unknown->source == IndexNone);

    const TextEntryInspection* bad = FindEntry(moved, "Edit.Bad", "ko/Edit.json5");
    REQUIRE(bad != nullptr);
    CHECK(bad->status == TextEntryStatus::SourceRejected);
    CHECK(bad->source == IndexNone);

    const TextEntryInspection* dup = FindEntry(moved, "Edit.Dup", "ko/Edit.json5");
    const TextEntryInspection* dupOther = FindEntry(moved, "Edit.Dup", "ko/Other.json5");
    REQUIRE(dup != nullptr);
    REQUIRE(dupOther != nullptr);
    CHECK(dup->status == TextEntryStatus::Duplicate);
    CHECK(dupOther->status == TextEntryStatus::Duplicate);

    // 검수 끝 항목은 원문 복사 경고가 없다.
    const TextEntryInspection* review = FindEntry(moved, "Edit.Review", "ko/Edit.json5");
    REQUIRE(review != nullptr);
    CHECK(review->status == TextEntryStatus::Current);
    CHECK(review->state == "reviewed");
    CHECK(review->findingCount == 0);

    const TextEntryInspection* start = FindEntry(moved, "Game.Start", "Project/ko/Game.json5");
    REQUIRE(start != nullptr);
    CHECK(start->status == TextEntryStatus::Current);
    CHECK(start->source == 8);

    CHECK(moved.entries.Size() == 12);
    CHECK(moved.findings.Size() == 2);
    CHECK(moved.findingErrors == 1);

    // 진단은 실행 중 읽기와 같다(원문 거부·필드 거부·원문에 없는 키·원문 거부 키·중복 둘). 발견과
    // 확정 전 Warning은 진단에 없다.
    CHECK(moved.errorCount == 6);
    CHECK(CountInspectionDiagnostics(moved, TextCatalogSeverity::Warning, "") == 0);
    CHECK(CountInspectionDiagnostics(moved, TextCatalogSeverity::Error, "Edit.Hand") == 0);
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    CHECK(read.Value().errorCount == moved.errorCount);
    CHECK(CountDiagnostics(read.Value(), TextCatalogSeverity::Warning, "is not accepted") == 2);
    CHECK(HaveTableSeverities(moved));
}

// 현재 항목의 오류 발견은 상태를 바꾸지 않고(실행 중 읽기는 거부한다) 경고 발견도 진단에 없다. 파일
// 진단은 실행 중 읽기의 진단에서 발견·확정 전 진단을 뺀 것과 원소마다 같고, 머리에서 거부한 파일의
// 항목은 없다.
TEST(CatalogInspection_CurrentFindingsAndFileDiagnostics) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Edit",
                         "    \"Edit.Copy\": { source: \"Copy\" },\n"
                         "    \"Edit.Open\": { source: \"Open file\" },\n"
                         "    \"Edit.Paste\": { source: \"Paste\" },\n"
                         "    \"Edit.Cut\": { source: \"Cut\" },\n"));
    SystemAllocator allocator;
    StringBuilder<1024> edit(allocator);
    AppendAcceptedEntry(edit, "Edit.Copy", "복사 {Bogus}", "Copy");
    AppendAcceptedEntry(edit, "Edit.Open", "Open file", "Open file");
    edit.Append("    \"Edit.Cut\": { text: \"자르기\", translatedFrom: \"Cut\" },\n");
    REQUIRE(edit.Status());
    REQUIRE(WriteCatalog(folder, "Engine", "ko", "ko", "Edit", edit.View()));
    // culture가 폴더와 달라 파일 전체를 거부한다.
    StringBuilder<1024> broken(allocator);
    AppendAcceptedEntry(broken, "Edit.Paste", "붙여넣기", "Paste");
    REQUIRE(broken.Status());
    REQUIRE(WriteCatalog(folder, "Engine", "ko", "ja", "Broken", broken.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto inspected =
        InspectCultureFiles(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                            CultureTag::Parse("ko").Value());
    REQUIRE(inspected);
    const TextCatalogInspection& inspection = inspected.Value();
    REQUIRE(inspection.entries.Size() == 3);
    CHECK(FindEntry(inspection, "Edit.Paste", "") == nullptr);

    const TextEntryInspection* copy = FindEntry(inspection, "Edit.Copy", "ko/Edit.json5");
    REQUIRE(copy != nullptr);
    CHECK(copy->status == TextEntryStatus::Current);
    CHECK(copy->hasText);
    CHECK(copy->findingErrors == 1);
    REQUIRE(copy->findingCount == 1);
    CHECK(inspection.findings[copy->firstFinding].issue == TranslatedTextIssue::UnknownArgument);

    const TextEntryInspection* open = FindEntry(inspection, "Edit.Open", "ko/Edit.json5");
    REQUIRE(open != nullptr);
    CHECK(open->status == TextEntryStatus::Current);
    CHECK(open->findingErrors == 0);
    REQUIRE(open->findingCount == 1);
    CHECK(inspection.findings[open->firstFinding].issue == TranslatedTextIssue::UntranslatedCopy);
    CHECK(inspection.findings[open->firstFinding].severity == TextCatalogSeverity::Warning);
    CHECK(inspection.findingErrors == 1);
    CHECK(HaveTableSeverities(inspection));

    // 발견은 진단에 없고, 진단은 거부한 파일 하나뿐이다.
    CHECK(CountInspectionDiagnostics(inspection, TextCatalogSeverity::Warning, "") == 0);
    REQUIRE(inspection.diagnostics.Size() == 1);
    CHECK(inspection.diagnostics[0].fileRejected);
    CHECK(inspection.errorCount == 1);

    // 실행 중 읽기는 오류 발견이 있는 항목을 거부해 원문을 보이고, 진단에 발견·확정 전 경고가 더
    // 있다. 그것을 빼면 원소마다 같다.
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    CHECK(ShowText(read.Value().catalog, "Edit.Copy", "Copy").value.View() == "Copy");
    Array<const TextCatalogDiagnostic*> files(TextAllocator());
    for (const TextCatalogDiagnostic& diagnostic : read.Value().diagnostics) {
        bool finding =
            diagnostic.message.View().Contains("is not accepted", StringComparison::CaseSensitive);
        for (const TextFindingInspection& found : inspection.findings) {
            finding = finding || diagnostic.message.View() == found.message.View();
        }

        if (!finding) {
            REQUIRE(files.TryPushBack(&diagnostic));
        }
    }

    REQUIRE(files.Size() == inspection.diagnostics.Size());
    for (usize index = 0; index < files.Size(); ++index) {
        const TextCatalogDiagnostic& left = *files[index];
        const TextCatalogDiagnostic& right = inspection.diagnostics[index];
        CHECK(left.severity == right.severity);
        CHECK(left.file.View() == right.file.View());
        CHECK(left.line == right.line);
        CHECK(left.column == right.column);
        CHECK(left.message.View() == right.message.View());
        CHECK(left.fileRejected == right.fileRejected);
    }

    CHECK(read.Value().diagnostics.Size() == files.Size() + 3);
}

// 인자 오류, 폴더 없음, 다른 원문을 본다.
TEST(CatalogInspection_ArgumentsAndFailures) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Edit",
                         "    \"Edit.Copy\": { source: \"Copy\" },\n"));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    const CultureTag ko = CultureTag::Parse("ko").Value();

    CHECK(InspectCultureFiles(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                              CultureTag())
              .Error() == ErrorCode::InvalidArgument);
    CHECK(InspectCultureFiles(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                              CultureTag::Parse("en").Value())
              .Error() == ErrorCode::InvalidArgument);
    CHECK(InspectCultureFiles(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                              CultureTag::Parse("en-XA").Value())
              .Error() == ErrorCode::InvalidArgument);
    const StringView emptyRoots[] = {engine.View(), StringView()};
    CHECK(
        InspectCultureFiles(platform::PhysicalFileSystem(), Span<const StringView>(emptyRoots), ko)
            .Error() == ErrorCode::InvalidArgument);

    // 언어 폴더가 없으면 항목이 없고 원문은 있다.
    auto noCulture =
        InspectCultureFiles(platform::PhysicalFileSystem(), Span<const StringView>(roots), ko);
    REQUIRE(noCulture);
    CHECK(noCulture.Value().sources.Size() == 1);
    CHECK(noCulture.Value().entries.IsEmpty());
    CHECK(noCulture.Value().diagnostics.IsEmpty());

    const String missing = CatalogRootPath(folder, "Missing");
    const StringView missingRoots[] = {missing.View()};
    auto nothing = InspectCultureFiles(platform::PhysicalFileSystem(),
                                       Span<const StringView>(missingRoots), ko);
    REQUIRE(nothing);
    CHECK(nothing.Value().sources.IsEmpty());
    CHECK(nothing.Value().files.IsEmpty());

    REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Clash",
                         "    \"Edit.Copy\": { source: \"Copy all\" },\n"));
    CHECK(InspectCultureFiles(platform::PhysicalFileSystem(), Span<const StringView>(roots), ko)
              .Error() == ErrorCode::AlreadyExists);
}

// 발견 종류마다 이름이 있고 이름에서 되돌아오며, 수준은 종류마다 정해져 있다.
TEST(CatalogInspection_IssueNames) {
    const TranslatedTextIssue warnings[] = {
        TranslatedTextIssue::MissingArgument,      TranslatedTextIssue::JosaOutsideKorean,
        TranslatedTextIssue::Whitespace,           TranslatedTextIssue::UntranslatedCopy,
        TranslatedTextIssue::UnusedPluralCategory, TranslatedTextIssue::ScriptMismatch};
    for (usize value = 0; value < TranslatedTextIssueCount; ++value) {
        const TranslatedTextIssue issue = TranslatedTextIssue(value);
        const StringView name = TranslatedTextIssueName(issue);
        CHECK(!name.IsEmpty());
        TranslatedTextIssue parsed = TranslatedTextIssue::TooLong;
        CHECK(TryParseTranslatedTextIssue(name, parsed));
        CHECK(parsed == issue);

        bool warning = false;
        for (const TranslatedTextIssue candidate : warnings) {
            warning = warning || candidate == issue;
        }

        CHECK(TranslatedTextIssueSeverity(issue) ==
              (warning ? TextCatalogSeverity::Warning : TextCatalogSeverity::Error));
    }

    CHECK(TranslatedTextIssueName(TranslatedTextIssue::UntranslatedCopy) == "untranslated-copy");
    CHECK(TranslatedTextIssueName(TranslatedTextIssue::InvalidUtf8) == "invalid-utf8");
    TranslatedTextIssue unchanged = TranslatedTextIssue::Whitespace;
    CHECK(!TryParseTranslatedTextIssue("Untranslated-Copy", unchanged));
    CHECK(!TryParseTranslatedTextIssue("", unchanged));
    CHECK(unchanged == TranslatedTextIssue::Whitespace);
}

} // namespace catalog_inspection_tests_file
