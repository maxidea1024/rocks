#include "TextServiceTestSupport.h"

#include <Localization/CodeTextRegistry.h>
#include <Localization/Loc.h>

using namespace rocks;
namespace code_text_fill_tests_file {

using namespace rocks::textcatalogtest;

// 원문 언어 파일 읽기와 코드 문구 등록부 채우기 시험이다(Docs/Design/Localization 7.3절 "코드 문구
// 등록부 채우기", LZ3h4).

constexpr const char* FillFailedTemplate =
    "The code text registry could not be filled from the source text files ({Error}); saved code "
    "texts show their stored source";

constexpr const char* DiagnosticTemplate = "{File}:{Line}:{Column}: {Message}";

// message에 needle이 있는 Error 진단의 수다.
usize CountFillErrors(const TextSourceReadResult& result, StringView needle) noexcept {
    usize count = 0;
    for (const TextCatalogDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.severity == TextCatalogSeverity::Error &&
            diagnostic.message.View().Contains(needle, StringComparison::CaseSensitive)) {
            ++count;
        }
    }

    return count;
}

// Engine 루트의 en/Edit.json5를 Edit.Copy 원문 source 하나로 쓴다.
bool WriteCopySource(const CatalogScratchDirectory& folder, StringView source) noexcept {
    SystemAllocator allocator;
    StringBuilder<256> entries(allocator);
    entries.Append("    \"Edit.Copy\": { source: \"").Append(source).Append("\" },\n");
    return WriteCatalog(folder, "Engine", "en", "en", "Edit", entries.View());
}

// 두 루트의 원문 파일을 키로 합친다: 키 byte 순, 같은 선언은 하나, 거부한 원문 항목·하위 폴더·
// 언어 폴더는 빠진다. 결과를 옮겨도 뷰가 유효하다. 폴더가 없으면 빈 결과, 빈 루트는
// InvalidArgument, 다른 원문은 AlreadyExists다.
TEST(CodeTextFill_ReadSourceTextsMergesRoots) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Edit",
                         "    \"Edit.Paste\": { source: \"Paste\" },\n"
                         "    \"Edit.Copy\": { source: \"Copy {Count}\", note: \"n\", "
                         "args: { Count: \"number\" } },\n"
                         "    \"Edit.Bad\": { note: \"no source\" },\n"));
    REQUIRE(WriteCatalog(folder, "Engine/en", "Sub", "en", "Deep",
                         "    \"Deep.Text\": { source: \"Deep\" },\n"));
    REQUIRE(WriteCatalog(folder, "Engine", "ko", "ko", "Edit",
                         "    \"Ko.Only\": { text: \"한국어\" },\n"));
    REQUIRE(WriteCatalog(folder, "Project", "en", "en", "Game",
                         "    \"Game.Start\": { source: \"Start\" },\n"
                         "    \"Edit.Copy\": { source: \"Copy {Count}\", args: { Count: "
                         "\"number\" } },\n"));
    const String engine = CatalogRootPath(folder, "Engine");
    const String project = CatalogRootPath(folder, "Project");
    const StringView roots[] = {engine.View(), project.View()};
    auto read = ReadSourceTexts(platform::PhysicalFileSystem(), Span<const StringView>(roots));
    REQUIRE(read);
    const TextSourceReadResult moved = Move(read.Value());
    REQUIRE(moved.texts.Size() == 3);
    CHECK(moved.texts[0].key == "Edit.Copy");
    CHECK(moved.texts[0].source == "Copy {Count}");
    CHECK(moved.texts[1].key == "Edit.Paste");
    CHECK(moved.texts[1].source == "Paste");
    CHECK(moved.texts[2].key == "Game.Start");
    CHECK(moved.texts[2].source == "Start");
    CHECK(moved.sourceFiles == 2);
    CHECK(moved.errorCount == 1);
    REQUIRE(moved.diagnostics.Size() == 1);
    CHECK(moved.diagnostics[0].message.View().Contains("'Edit.Bad' has no 'source'",
                                                       StringComparison::CaseSensitive));
    CHECK(moved.diagnostics[0].file.View().EndsWith("Engine/en/Edit.json5",
                                                    StringComparison::CaseSensitive));

    const String missing = CatalogRootPath(folder, "Missing");
    const StringView missingRoots[] = {missing.View()};
    auto empty =
        ReadSourceTexts(platform::PhysicalFileSystem(), Span<const StringView>(missingRoots));
    REQUIRE(empty);
    CHECK(empty.Value().texts.IsEmpty());
    CHECK(empty.Value().diagnostics.IsEmpty());
    CHECK(empty.Value().sourceFiles == 0);

    const StringView emptyRoots[] = {engine.View(), StringView()};
    CHECK(ReadSourceTexts(platform::PhysicalFileSystem(), Span<const StringView>(emptyRoots))
              .Error() == ErrorCode::InvalidArgument);

    REQUIRE(WriteCatalog(folder, "Project", "en", "en", "Clash",
                         "    \"Edit.Paste\": { source: \"Paste here\" },\n"));
    CHECK(ReadSourceTexts(platform::PhysicalFileSystem(), Span<const StringView>(roots)).Error() ==
          ErrorCode::AlreadyExists);
}

// 등록부에 들어갈 수 없는 원문 항목(키 문법·빈 원문·NUL·MaxTextLiteralBytes 초과)은 Error 진단 뒤
// 빠지고 나머지는 들어간다(항목 하나 때문에 등록부 전체가 거부되지 않는다).
TEST(CodeTextFill_InvalidCodeTextsAreDiagnosed) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    SystemAllocator allocator;
    StringBuilder<8192> entries(allocator);
    entries.Append("    \"Edit.Copy\": { source: \"Copy\" },\n"
                   "    \"Menu-Quit\": { source: \"Quit\" },\n"
                   "    \"Edit.Empty\": { source: \"\" },\n"
                   "    \"Edit.Nul\": { source: \"a\\u0000b\" },\n"
                   "    \"Edit.Long\": { source: \"");
    for (usize index = 0; index <= MaxTextLiteralBytes; ++index) {
        entries.Append("x");
    }

    entries.Append("\" },\n");
    REQUIRE(entries.Status());
    REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Edit", entries.View()));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    auto read = ReadSourceTexts(platform::PhysicalFileSystem(), Span<const StringView>(roots));
    REQUIRE(read);
    REQUIRE(read.Value().texts.Size() == 1);
    CHECK(read.Value().texts[0].key == "Edit.Copy");
    CHECK(CountFillErrors(read.Value(), "text 'Menu-Quit' cannot be a code text: the key is not a "
                                        "valid code text key") == 1);
    CHECK(CountFillErrors(read.Value(), "'Edit.Empty'") == 1);
    CHECK(CountFillErrors(read.Value(), "'Edit.Nul'") == 1);
    CHECK(CountFillErrors(read.Value(), "'Edit.Long'") == 1);

    // 서비스는 남은 항목으로 등록부를 채우고 진단을 파일:행:열 Error로 남긴다.
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    UniquePtr<TextService> owner = MakeService(Span<const StringView>(roots));
    REQUIRE(owner->FillCodeTextRegistry());
    CHECK(CodeTextRegistrySize() == 1);
    CHECK(RegisteredSource("Edit.Copy").View() == "Copy");
    CHECK(logs.Count(LogLevel::Error, DiagnosticTemplate) == read.Value().errorCount);
    CHECK(logs.Count(LogLevel::Error, FillFailedTemplate) == 0);
}

// 처음 부른 서비스가 등록부를 채워 소유한다: CodeLiteral·FindCodeText가 파일의 원문을 보고, 다른
// 서비스는 AlreadyRegistered(등록부 그대로)다. 소유자는 en 파일 변경 뒤 다시 채우고(en-GB·언어
// 폴더·하위 폴더 변경은 아니다, 소유하지 않은 서비스의 변경도 아니다), 파괴될 때 비운다 — 그 뒤
// 다른 서비스가 소유할 수 있다.
TEST(CodeTextFill_ServiceOwnsAndRefillsTheRegistry) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteCopySource(folder, "Copy"));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    UniquePtr<TextService> owner = MakeService(Span<const StringView>(roots));
    UniquePtr<TextService> other = MakeService(Span<const StringView>(roots));
    REQUIRE(owner->FillCodeTextRegistry());
    CHECK(CodeTextRegistrySize() == 1);
    CHECK(RegisteredSource("Edit.Copy").View() == "Copy");
    auto stored = Text::CodeLiteral("Edit.Copy", "Old copy");
    REQUIRE(stored);
    auto shown = ResolveText(stored.Value(), TextContextSnapshot::Source());
    REQUIRE(shown);
    CHECK(shown.Value().value.View() == "Copy");

    CHECK(other->FillCodeTextRegistry().Error() == ErrorCode::AlreadyRegistered);
    CHECK(RegisteredSource("Edit.Copy").View() == "Copy");

    using Kind = platform::DirectoryChangeKind;
    REQUIRE(WriteCopySource(folder, "Copy all"));
    owner->NoteFileChange(MakeChange(Kind::Modified, "en/Edit.json5"));
    REQUIRE(owner->ReloadChangedFiles());
    CHECK(RegisteredSource("Edit.Copy").View() == "Copy all");

    // 소유하지 않은 서비스와 원문 폴더가 아닌 변경은 다시 채우지 않는다.
    REQUIRE(WriteCopySource(folder, "Copy more"));
    other->NoteFileChange(MakeChange(Kind::Modified, "en/Edit.json5"));
    REQUIRE(other->ReloadChangedFiles());
    // en/Meta는 메타데이터 원문이라 등록부에 없다(LZ5a2b).
    const StringView unrelated[] = {"en-GB/Edit.json5",  "ko/Edit.json5",      "en/Sub/Edit.json5",
                                    "en/Edit.json5.bak", "en/Meta/Edit.json5", "en/Meta"};
    for (const StringView path : unrelated) {
        owner->NoteFileChange(MakeChange(Kind::Modified, path));
        REQUIRE(owner->ReloadChangedFiles());
    }

    CHECK(RegisteredSource("Edit.Copy").View() == "Copy all");

    // 폴더 자체(대소문자 무시), 원문 파일에서 다른 이름으로 바뀜(옛 경로만 원문 파일), en 폴더
    // 이름 바뀜, Overflow·RootRemoved는 다시 채운다.
    owner->NoteFileChange(MakeChange(Kind::Added, "EN"));
    REQUIRE(owner->ReloadChangedFiles());
    CHECK(RegisteredSource("Edit.Copy").View() == "Copy more");
    struct Refill {
        Kind kind;
        StringView path;
        StringView oldPath;
        StringView source;
    };

    const Refill refills[] = {
        {Kind::Renamed, "en/Edit.bak", "en/Edit.json5", "Copy 1"},
        {Kind::Renamed, "Draft", "en", "Copy 2"},
        {Kind::Overflow, "", "", "Copy 3"},
        {Kind::RootRemoved, "", "", "Copy most"},
    };
    for (const Refill& refill : refills) {
        REQUIRE(WriteCopySource(folder, refill.source));
        owner->NoteFileChange(MakeChange(refill.kind, refill.path, refill.oldPath));
        REQUIRE(owner->ReloadChangedFiles());
        CHECK(RegisteredSource("Edit.Copy").View() == refill.source);
    }

    owner.Reset();
    CHECK(CodeTextRegistrySize() == 0);
    REQUIRE(other->FillCodeTextRegistry());
    CHECK(RegisteredSource("Edit.Copy").View() == "Copy most");
    other.Reset();
    CHECK(CodeTextRegistrySize() == 0);
}

// 원문 충돌은 Error 하나 뒤 이전 등록부가 그대로이고(재게시는 계속), 고치면 다음 변경에서 다시
// 채운다. 처음 채우기가 실패해도 소유는 유지한다(등록부는 비어 있다).
TEST(CodeTextFill_FailureKeepsTheRegistry) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteCopySource(folder, "Copy"));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    {
        UniquePtr<TextService> owner = MakeService(Span<const StringView>(roots));
        REQUIRE(owner->FillCodeTextRegistry());

        using Kind = platform::DirectoryChangeKind;
        REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Clash",
                             "    \"Edit.Copy\": { source: \"Other\" },\n"));
        owner->NoteFileChange(MakeChange(Kind::Added, "en/Clash.json5"));
        auto reloaded = owner->ReloadChangedFiles();
        REQUIRE(reloaded);
        CHECK(reloaded.Value());
        CHECK(logs.Count(LogLevel::Error, FillFailedTemplate) == 1);
        CHECK(RegisteredSource("Edit.Copy").View() == "Copy");
        CHECK(owner->FillCodeTextRegistry().Error() == ErrorCode::AlreadyExists);
        CHECK(logs.Count(LogLevel::Error, FillFailedTemplate) == 2);

        REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Clash",
                             "    \"Edit.Other\": { source: \"Other\" },\n"));
        owner->NoteFileChange(MakeChange(Kind::Modified, "en/Clash.json5"));
        REQUIRE(owner->ReloadChangedFiles());
        CHECK(CodeTextRegistrySize() == 2);
        CHECK(RegisteredSource("Edit.Other").View() == "Other");
    }

    REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Clash",
                         "    \"Edit.Copy\": { source: \"Other\" },\n"));
    UniquePtr<TextService> first = MakeService(Span<const StringView>(roots));
    CHECK(first->FillCodeTextRegistry().Error() == ErrorCode::AlreadyExists);
    CHECK(CodeTextRegistrySize() == 0);
    UniquePtr<TextService> second = MakeService(Span<const StringView>(roots));
    CHECK(second->FillCodeTextRegistry().Error() == ErrorCode::AlreadyRegistered);
}

} // namespace code_text_fill_tests_file
