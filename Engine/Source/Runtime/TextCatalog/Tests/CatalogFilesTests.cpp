#include "TextCatalogTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextAllocatorOverride.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
namespace catalog_files_tests_file {

using namespace rocks::textcatalogtest;

// 번역 파일 읽기 시험이다(Docs/Design/Localization 7.2절 "실행 중 읽기", LZ3c1). 시험 파일의
// 항목은 6행부터다(AppendCatalogFile — 머리 다섯 줄 뒤).
constexpr uint32 FirstEntryLine = 6;

// 원문 언어 파일 하나와 언어 파일 하나를 root 아래에 쓴다.
bool WritePair(const CatalogScratchDirectory& folder, StringView root, StringView culture,
               StringView domain, StringView sourceEntries, StringView languageEntries) noexcept {
    SystemAllocator allocator;
    StringBuilder<256> sourceFolder(allocator);
    StringBuilder<256> languageFolder(allocator);
    StringBuilder<256> sourcePath(allocator);
    StringBuilder<256> languagePath(allocator);
    sourceFolder.Append(root).Append("/en");
    languageFolder.Append(root).Append("/").Append(culture);
    sourcePath.Append(sourceFolder.View()).Append("/").Append(domain).Append(".json5");
    languagePath.Append(languageFolder.View()).Append("/").Append(domain).Append(".json5");
    StringBuilder<1024> source(allocator);
    StringBuilder<1024> language(allocator);
    AppendCatalogFile(source, "en", domain, sourceEntries);
    AppendCatalogFile(language, culture, domain, languageEntries);
    return folder.MakeFolders(sourceFolder.View()) && folder.MakeFolders(languageFolder.View()) &&
           folder.Write(sourcePath.View(), source.View()) &&
           folder.Write(languagePath.View(), language.View());
}

TEST(TextCatalog_AcceptanceHashIsBlake3Prefix) {
    // BLAKE3 공식 시험 값의 앞 4 byte다.
    CHECK(TextAcceptanceHash("").View() == "af1349b9");
    CHECK(TextAcceptanceHash("abc").View() == "6437b3ac");
    CHECK(TextAcceptanceHash("복사").View().ByteCount() == TextAcceptanceHashChars);
    CHECK(TextAcceptanceHash("복사").View() != TextAcceptanceHash("복사 ").View());
}

TEST(TextCatalog_ReadsAcceptedTranslations) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);

    StringBuilder<1024> entries(allocator);
    AppendAcceptedEntry(entries, "Edit.Copy", "복사", "Copy");
    AppendAcceptedEntry(entries, "Edit.Paste", "붙여넣기", "Paste");
    entries.Append("    \"Edit.Cut\": { state: \"new\" },\n");
    // 옛 원문으로 확정한 번역(낡음): revision이 옛 원문이라 해석이 지금 원문을 보인다.
    AppendAcceptedEntry(entries, "Shell.Exit", "창을 닫습니다.", "Close the window.");
    REQUIRE(WritePair(folder, "Engine", "ko", "Edit",
                      "    \"Edit.Copy\": { source: \"Copy\" },\n"
                      "    \"Edit.Paste\": { source: \"Paste\", note: \"Verb.\" },\n"
                      "    \"Edit.Cut\": { source: \"Cut\" },\n"
                      "    \"Shell.Exit\": { source: \"Close the editor.\" },\n",
                      entries.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Preview);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(result.diagnostics.IsEmpty());
    CHECK(result.errorCount == 0);
    CHECK(result.omittedDiagnostics == 0);
    REQUIRE(result.catalog.IsValid());
    CHECK(result.catalog.Culture() == "ko");
    CHECK(result.catalog.EntryCount() == 3);

    CHECK(ShowText(result.catalog, "Edit.Copy", "Copy").value.View() == "복사");
    CHECK(ShowText(result.catalog, "Edit.Paste", "Paste").value.View() == "붙여넣기");
    const ResolvedText cut = ShowText(result.catalog, "Edit.Cut", "Cut");
    CHECK(cut.value.View() == "Cut");
    CHECK(cut.diagnostics.missingTranslations == 1);
    const ResolvedText exit = ShowText(result.catalog, "Shell.Exit", "Close the editor.");
    CHECK(exit.value.View() == "Close the editor.");
    CHECK(exit.diagnostics.staleTranslations == 1);
}

TEST(TextCatalog_UnacceptedEntriesFollowReadMode) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    // 손으로 고친 번역(accepted가 다름)과 확정한 적 없는 번역(accepted 없음)이다.
    REQUIRE(
        WritePair(folder, "Engine", "ko", "Edit",
                  "    \"Edit.Copy\": { source: \"Copy\" },\n"
                  "    \"Edit.Paste\": { source: \"Paste\" },\n",
                  "    \"Edit.Copy\": { text: \"복사하기\", translatedFrom: \"Copy\", "
                  "state: \"translated\", accepted: \"00000000\" },\n"
                  "    \"Edit.Paste\": { text: \"붙여넣기\", translatedFrom: \"Old paste\" },\n"));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};

    // 미리보기는 확정 전 항목을 지금 원문의 revision으로 넣는다(translatedFrom이 달라도 보인다).
    auto preview = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Preview);
    REQUIRE(preview);
    CHECK(preview.Value().diagnostics.IsEmpty());
    CHECK(preview.Value().catalog.EntryCount() == 2);
    CHECK(ShowText(preview.Value().catalog, "Edit.Copy", "Copy").value.View() == "복사하기");
    CHECK(ShowText(preview.Value().catalog, "Edit.Paste", "Paste").value.View() == "붙여넣기");

    // 확정 방식은 넣지 않고 항목마다 Warning이다.
    auto accepted = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(accepted);
    CHECK(accepted.Value().catalog.EntryCount() == 0);
    CHECK(accepted.Value().errorCount == 0);
    CHECK(accepted.Value().diagnostics.Size() == 2);
    CHECK(CountDiagnostics(accepted.Value(), TextCatalogSeverity::Warning, "is not accepted") == 2);
    CHECK(CountDiagnostics(accepted.Value(), TextCatalogSeverity::Warning,
                           "'Edit.Copy' is not accepted ('accepted' does not match") == 1);
    CHECK(CountDiagnostics(accepted.Value(), TextCatalogSeverity::Warning,
                           "'Edit.Paste' is not accepted (no 'accepted')") == 1);
    const TextCatalogDiagnostic* copy = FindDiagnostic(accepted.Value(), "'Edit.Copy'");
    REQUIRE(copy != nullptr);
    CHECK(copy->line == FirstEntryLine);
    CHECK(copy->file.View().EndsWith("Engine/ko/Edit.json5", StringComparison::CaseSensitive));
}

TEST(TextCatalog_RootsMergeSourcesAndRejectConflicts) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<512> gameEntries(allocator);
    AppendAcceptedEntry(gameEntries, "Edit.Copy", "복사", "Copy");
    AppendAcceptedEntry(gameEntries, "Game.Start", "시작", "Start");
    // 엔진 루트는 ko 폴더가 없다(번역이 없는 루트는 정상).
    REQUIRE(folder.MakeFolders("Engine/en"));
    StringBuilder<512> engineSource(allocator);
    AppendCatalogFile(engineSource, "en", "Edit", "    \"Edit.Copy\": { source: \"Copy\" },\n");
    REQUIRE(folder.Write("Engine/en/Edit.json5", engineSource.View()));
    // 게임 루트가 같은 키를 같은 원문으로 다시 적는다 — 하나로 합친다.
    REQUIRE(WritePair(folder, "Game", "ko", "Game",
                      "    \"Edit.Copy\": { source: \"Copy\" },\n"
                      "    \"Game.Start\": { source: \"Start\" },\n",
                      gameEntries.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const String game = CatalogRootPath(folder, "Game");
    const StringView roots[] = {engine.View(), game.View()};
    auto merged = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(merged);
    CHECK(merged.Value().diagnostics.IsEmpty());
    CHECK(merged.Value().catalog.EntryCount() == 2);
    CHECK(ShowText(merged.Value().catalog, "Game.Start", "Start").value.View() == "시작");

    // 같은 키 다른 원문은 읽기 전체가 AlreadyExists다(4.3절).
    StringBuilder<512> conflict(allocator);
    AppendCatalogFile(conflict, "en", "Other", "    \"Edit.Copy\": { source: \"Copy all\" },\n");
    REQUIRE(folder.Write("Game/en/Other.json5", conflict.View()));
    auto failed = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::AlreadyExists);
}

TEST(TextCatalog_DuplicateLanguageKeysRejectAll) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<512> first(allocator);
    AppendAcceptedEntry(first, "Edit.Copy", "복사", "Copy");
    AppendAcceptedEntry(first, "Edit.Paste", "붙여넣기", "Paste");
    REQUIRE(WritePair(folder, "Engine", "ko", "Edit",
                      "    \"Edit.Copy\": { source: \"Copy\" },\n"
                      "    \"Edit.Paste\": { source: \"Paste\" },\n",
                      first.View()));
    // 다른 루트의 언어 파일이 같은 키를 또 번역한다 — 둘 다 거부한다. Edit.Paste는 한쪽이 필드
    // 검사에서 이미 거부됐어도 남은 쪽이 중복으로 거부된다.
    StringBuilder<512> second(allocator);
    AppendAcceptedEntry(second, "Edit.Copy", "복사본", "Copy");
    second.Append(
        "    \"Edit.Paste\": { text: \"붙임\", translatedFrom: \"Paste\", bogus: \"1\" },\n");
    StringBuilder<512> secondFile(allocator);
    AppendCatalogFile(secondFile, "ko", "Extra", second.View());
    REQUIRE(folder.MakeFolders("Game/ko"));
    REQUIRE(folder.Write("Game/ko/Extra.json5", secondFile.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const String game = CatalogRootPath(folder, "Game");
    const StringView roots[] = {engine.View(), game.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    CHECK(read.Value().catalog.EntryCount() == 0);
    CHECK(read.Value().errorCount == 4);
    CHECK(CountDiagnostics(read.Value(), TextCatalogSeverity::Error, "'Edit.Copy' is also in") ==
          2);
    CHECK(CountDiagnostics(read.Value(), TextCatalogSeverity::Error, "unknown field 'bogus'") == 1);
    const TextCatalogDiagnostic* paste = FindDiagnostic(read.Value(), "'Edit.Paste' is also in");
    REQUIRE(paste != nullptr);
    CHECK(paste->file.View().EndsWith("Engine/ko/Edit.json5", StringComparison::CaseSensitive));
    CHECK(paste->message.View().EndsWith("Game/ko/Extra.json5", StringComparison::CaseSensitive));
    CHECK(ShowText(read.Value().catalog, "Edit.Copy", "Copy").value.View() == "Copy");
    CHECK(ShowText(read.Value().catalog, "Edit.Paste", "Paste").value.View() == "Paste");
}

TEST(TextCatalog_RejectsInvalidLanguageEntries) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<2048> entries(allocator);
    entries.Append("    \"Edit.Unknown\": { state: \"new\" },\n")
        .Append("    \"Edit.A\": { text: \"가\", translatedFrom: \"A\", state: \"new\" },\n")
        .Append("    \"Edit.B\": { text: \"나\", state: \"translated\" },\n")
        .Append("    \"Edit.C\": { text: \"다\", translatedFrom: \"C\", state: \"done\" },\n")
        .Append("    \"Edit.D\": { text: \"라\", translatedFrom: \"D\", reviewer: \"kim\" },\n")
        .Append("    \"Edit.E\": { text: 5, translatedFrom: \"E\" },\n")
        .Append("    \"Edit.F\": \"바\",\n")
        .Append("    \"\": { state: \"new\" },\n");
    AppendAcceptedEntry(entries, "Edit.G", "사", "G");
    REQUIRE(WritePair(folder, "Engine", "ko", "Edit",
                      "    \"Edit.A\": { source: \"A\" },\n"
                      "    \"Edit.B\": { source: \"B\" },\n"
                      "    \"Edit.C\": { source: \"C\" },\n"
                      "    \"Edit.D\": { source: \"D\" },\n"
                      "    \"Edit.E\": { source: \"E\" },\n"
                      "    \"Edit.F\": { source: \"F\" },\n"
                      "    \"Edit.G\": { source: \"G\" },\n",
                      entries.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Preview);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(result.catalog.EntryCount() == 1);
    CHECK(result.errorCount == 8);
    CHECK(result.diagnostics.Size() == 8);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "has 'state: new' but also") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "without 'translatedFrom'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "unknown 'state'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "unknown field 'reviewer'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "invalid 'text'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "'Edit.F' must be an object") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "must not be empty") == 1);

    // 원문에 없는 키는 판정 단계의 진단이라 마지막이다. 위치는 그 항목 값이다.
    const TextCatalogDiagnostic& unknown = result.diagnostics[result.diagnostics.Size() - 1];
    CHECK(unknown.message.View() == "text 'Edit.Unknown' is not in the source language files");
    CHECK(unknown.line == FirstEntryLine);
    CHECK(unknown.column == 21); // `    "Edit.Unknown": {`의 '{'
    CHECK(ShowText(result.catalog, "Edit.G", "G").value.View() == "사");
}

TEST(TextCatalog_RejectsInvalidSourceEntries) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<512> entries(allocator);
    AppendAcceptedEntry(entries, "Edit.Full", "전부", "Full {Count}");
    AppendAcceptedEntry(entries, "Edit.NoSource", "원문 없음", "x");
    REQUIRE(WritePair(
        folder, "Engine", "ko", "Edit",
        "    \"Edit.Full\": { source: \"Full {Count}\", note: \"n\", args: { Count: \"number\", "
        "Name: \"text\" }, maxChars: 12 },\n"
        "    \"Edit.NoSource\": { note: \"n\" },\n"
        // 에셋 문맥은 Assets 파일에만 있다(LZ5c3b1 — 코드 문구에는 모르는 필드다).
        "    \"Edit.Asset\": { source: \"x\", asset: \"a\", field: \"f\" },\n"
        "    \"Edit.BadArg\": { source: \"x\", args: { Count: \"integer\" } },\n"
        "    \"Edit.ArgsList\": { source: \"x\", args: [\"Count\"] },\n"
        "    \"Edit.Zero\": { source: \"x\", maxChars: 0 },\n"
        "    \"Edit.Fraction\": { source: \"x\", maxChars: 1.5 },\n"
        "    \"Edit.Note\": { source: \"x\", note: 3 },\n"
        "    \"Edit.Extra\": { source: \"x\", context: \"c\" },\n"
        "    \"Edit.Number\": { source: 7 },\n"
        "    \"Edit.Plain\": \"x\",\n"
        "    \"\": { source: \"x\" },\n",
        entries.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    // 거부한 원문 키의 번역은 넣지 않고 원인(원문 거부)을 진단한다.
    CHECK(result.catalog.EntryCount() == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "'Edit.NoSource' has no 'source'") ==
          1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "invalid 'args'") == 2);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "invalid 'maxChars'") == 2);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "invalid 'note'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "unknown field 'context'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "'Edit.Asset' has unknown field 'asset'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "'Edit.Asset' has unknown field 'field'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "invalid 'source'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "'Edit.Plain' must be an object") ==
          1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "must not be empty") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "'Edit.NoSource' has no usable source entry") == 1);
    CHECK(result.errorCount == 13);
    CHECK(ShowText(result.catalog, "Edit.Full", "Full {Count}").value.View() == "전부");
}

TEST(TextCatalog_RejectsBadFilesAndReadsTheRest) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<512> good(allocator);
    AppendAcceptedEntry(good, "Edit.Copy", "복사", "Copy");
    REQUIRE(WritePair(folder, "Engine", "ko", "Good", "    \"Edit.Copy\": { source: \"Copy\" },\n",
                      good.View()));
    const StringView copy = "    \"Edit.Copy\": { state: \"new\" },\n";
    // line은 진단 위치다(생성한 파일은 culture가 3행, domain이 4행).
    struct BadFile {
        StringView name;
        StringView text;
        StringView message;
        uint32 line;
    };

    StringBuilder<512> wrongCulture(allocator);
    AppendCatalogFile(wrongCulture, "ja", "Culture", copy);
    StringBuilder<512> wrongDomain(allocator);
    AppendCatalogFile(wrongDomain, "ko", "Other", copy);
    const BadFile files[] = {
        {"Format.json5", "{ format: 2, culture: \"ko\", domain: \"Format\", texts: {} }",
         "'format' must be 1", 1},
        {"Culture.json5", wrongCulture.View(), "'culture' must name the folder culture 'ko'", 3},
        {"Domain.json5", wrongDomain.View(), "'domain' must be the file name 'Domain'", 4},
        {"Texts.json5", "{ format: 1, culture: \"ko\", domain: \"Texts\", texts: [] }",
         "'texts' must be an object", 1},
        {"Field.json5",
         "{ format: 1, culture: \"ko\", domain: \"Field\", texts: {}, owner: \"x\" }",
         "unknown file field 'owner'", 1},
        {"Missing.json5", "{ format: 1, culture: \"ko\", domain: \"Missing\" }",
         "missing file field 'texts'", 1},
        {"Syntax.json5", "{ format: 1,, }", "invalid JSON5", 1},
        {"Twice.json5", "{ format: 1, culture: \"ko\", domain: \"Twice\", texts: {}, texts: {} }",
         "invalid JSON5", 1},
        {"Array.json5", "[]", "must be an object with 'format'", 1},
    };
    for (const BadFile& file : files) {
        StringBuilder<192> path(allocator);
        path.Append("Engine/ko/").Append(file.name);
        REQUIRE(folder.Write(path.View(), file.text));
    }

    // 정규화하면 같은 culture(대소문자)는 받는다.
    StringBuilder<512> upper(allocator);
    AppendCatalogFile(upper, "KO", "Upper", "");
    REQUIRE(folder.Write("Engine/ko/Upper.json5", upper.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(result.catalog.EntryCount() == 1);
    CHECK(result.errorCount == 9);
    for (const BadFile& file : files) {
        // 파일마다 진단이 하나다(Syntax·Twice는 같은 "invalid JSON5"라 파일로 찾는다).
        const TextCatalogDiagnostic* diagnostic = nullptr;
        usize inFile = 0;
        for (const TextCatalogDiagnostic& candidate : result.diagnostics) {
            if (candidate.file.View().EndsWith(file.name, StringComparison::CaseSensitive)) {
                diagnostic = &candidate;
                ++inFile;
            }
        }

        CHECK(inFile == 1);
        REQUIRE(diagnostic != nullptr);
        CHECK(diagnostic->severity == TextCatalogSeverity::Error);
        CHECK(diagnostic->message.View().Contains(file.message, StringComparison::CaseSensitive));
        CHECK(diagnostic->line == file.line);
    }

    // JSON5 오류 위치는 잘못된 글자다(`{ format: 1,, }`의 두 번째 쉼표).
    const TextCatalogDiagnostic* syntax = FindDiagnostic(result, "invalid JSON5");
    REQUIRE(syntax != nullptr);
    CHECK(syntax->file.View().EndsWith("Syntax.json5", StringComparison::CaseSensitive));
    CHECK(syntax->column == 13);

    // 거부한 파일의 항목은 읽지 않는다(Culture·Domain 파일의 Edit.Copy가 중복으로 잡히지 않는다).
    CHECK(ShowText(result.catalog, "Edit.Copy", "Copy").value.View() == "복사");
}

TEST(TextCatalog_RejectsOversizedFile) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(folder.MakeFolders("Engine/ko"));
    char path[256]{};
    FixedStringBuilder builder{Span<char>(path)};
    REQUIRE(builder.TryAppendFormat("{}/Engine/ko/Huge.json5", folder.View()));
    {
        platform::File file;
        REQUIRE(file.Open(platform::PhysicalFileSystem(), path, builder.ByteCount(),
                          platform::FileOpenMode::CreateAlways));
        constexpr usize ChunkBytes = 1024 * 1024;
        static char chunk[ChunkBytes];
        for (usize index = 0; index < ChunkBytes; ++index) {
            chunk[index] = ' ';
        }

        for (uint64 written = 0; written <= MaxTextCatalogFileBytes; written += ChunkBytes) {
            const platform::FileTransfer transfer = file.WriteAll(chunk, ChunkBytes);
            REQUIRE(static_cast<bool>(transfer.status));
        }

        REQUIRE(file.Close());
    }

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    REQUIRE(read.Value().diagnostics.Size() == 1);
    const TextCatalogDiagnostic& diagnostic = read.Value().diagnostics[0];
    CHECK(diagnostic.message.View().Contains("larger than", StringComparison::CaseSensitive));
    CHECK(diagnostic.line == 0);
    CHECK(diagnostic.column == 0);
    CHECK(read.Value().errorCount == 1);
}

TEST(TextCatalog_MissingFoldersAndOtherFilesAreIgnored) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    // Meta·Assets 말고 다른 하위 폴더(Meta·Assets 아래 폴더 포함)와 다른 확장자는 읽지 않는다.
    REQUIRE(folder.MakeFolders("Engine/ko/Assets/Draft"));
    REQUIRE(folder.MakeFolders("Engine/ko/Meta/Draft"));
    REQUIRE(folder.MakeFolders("Engine/ko/Old"));
    REQUIRE(folder.MakeFolders("Engine/en"));
    REQUIRE(folder.Write("Engine/ko/Assets/Draft/Broken.json5", "{ broken"));
    REQUIRE(folder.Write("Engine/ko/Assets/Notes.txt", "{ broken"));
    REQUIRE(folder.Write("Engine/ko/Old/Broken.json5", "{ broken"));
    REQUIRE(folder.Write("Engine/ko/Meta/Draft/Broken.json5", "{ broken"));
    REQUIRE(folder.Write("Engine/ko/Meta/Notes.txt", "{ broken"));
    REQUIRE(folder.Write("Engine/ko/Notes.txt", "{ broken"));
    REQUIRE(folder.Write("Engine/ko/Upper.JSON5", "{ broken"));

    const String engine = CatalogRootPath(folder, "Engine");
    const String absent = CatalogRootPath(folder, "Absent");
    const StringView roots[] = {absent.View(), engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Preview);
    REQUIRE(read);
    CHECK(read.Value().diagnostics.IsEmpty());
    CHECK(read.Value().catalog.IsValid());
    CHECK(read.Value().catalog.EntryCount() == 0);

    // 루트가 없어도 빈 catalog다.
    auto none = ReadCatalog(Span<const StringView>(), "fr", TextCatalogReadMode::Preview);
    REQUIRE(none);
    CHECK(none.Value().catalog.Culture() == "fr");
    CHECK(none.Value().catalog.EntryCount() == 0);
}

TEST(TextCatalog_RejectsInvalidArguments) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    const StringView emptyRoots[] = {engine.View(), ""};

    auto source = ReadCatalog(Span<const StringView>(roots), "en", TextCatalogReadMode::Preview);
    REQUIRE(!source);
    CHECK(source.Error() == ErrorCode::InvalidArgument);

    auto empty = ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                                    CultureTag(), TextCatalogReadMode::Preview);
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);

    auto emptyRoot =
        ReadCatalog(Span<const StringView>(emptyRoots), "ko", TextCatalogReadMode::Preview);
    REQUIRE(!emptyRoot);
    CHECK(emptyRoot.Error() == ErrorCode::InvalidArgument);

    // 의사 culture는 번역 파일이 없다(그 글은 실행 중 만든다).
    auto pseudo = ReadCatalog(Span<const StringView>(roots), "en-XA", TextCatalogReadMode::Preview);
    REQUIRE(!pseudo);
    CHECK(pseudo.Error() == ErrorCode::InvalidArgument);

    // 원문 언어의 지역 변형(en-US)은 따로 번역할 수 있는 언어 폴더다.
    auto english =
        ReadCatalog(Span<const StringView>(roots), "en-US", TextCatalogReadMode::Preview);
    REQUIRE(english);
    CHECK(english.Value().catalog.Culture() == "en-US");
}

TEST(TextCatalog_NormalizedCultureFolder) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<512> entries(allocator);
    AppendAcceptedEntry(entries, "Edit.Copy", "複製", "Copy");
    REQUIRE(WritePair(folder, "Engine", "zh-Hant-TW", "Edit",
                      "    \"Edit.Copy\": { source: \"Copy\" },\n", entries.View()));
    // 파일의 culture는 정규화해 비교한다.
    StringBuilder<512> lower(allocator);
    AppendCatalogFile(lower, "zh-hant-tw", "Lower", "");
    REQUIRE(folder.Write("Engine/zh-Hant-TW/Lower.json5", lower.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read =
        ReadCatalog(Span<const StringView>(roots), "zh-hant-tw", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    CHECK(read.Value().diagnostics.IsEmpty());
    CHECK(read.Value().catalog.Culture() == "zh-Hant-TW");
    CHECK(ShowText(read.Value().catalog, "Edit.Copy", "Copy").value.View() == "複製");
}

TEST(TextCatalog_DiagnosticsAreCapped) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    constexpr usize Entries = MaxTextCatalogDiagnostics + 76;
    StringBuilder<4096> entries(allocator);
    for (usize index = 0; index < Entries; ++index) {
        REQUIRE(entries.TryAppendFormat("    \"Missing.{}\"", index));
        entries.Append(": { state: \"new\" },\n");
    }

    REQUIRE(WritePair(folder, "Engine", "ko", "Edit", "", entries.View()));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Preview);
    REQUIRE(read);
    CHECK(read.Value().diagnostics.Size() == MaxTextCatalogDiagnostics);
    CHECK(read.Value().omittedDiagnostics == 76);
    CHECK(read.Value().errorCount == Entries);
}

TEST(TextCatalog_EachReadHasNewRevision) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto first = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Preview);
    auto second = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Preview);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first.Value().catalog.Revision() != 0);
    CHECK(second.Value().catalog.Revision() > first.Value().catalog.Revision());
}

TEST(TextCatalog_RejectedSourceFileKeysAreUnknown) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    // 원문 언어 파일의 머리가 틀리면(culture가 en이 아님) 그 파일의 키는 원문이 아니다.
    StringBuilder<512> entries(allocator);
    AppendAcceptedEntry(entries, "Edit.Copy", "복사", "Copy");
    REQUIRE(WritePair(folder, "Engine", "ko", "Edit", "", entries.View()));
    StringBuilder<512> wrong(allocator);
    AppendCatalogFile(wrong, "ko", "Edit", "    \"Edit.Copy\": { source: \"Copy\" },\n");
    REQUIRE(folder.Write("Engine/en/Edit.json5", wrong.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Preview);
    REQUIRE(read);
    CHECK(read.Value().catalog.EntryCount() == 0);
    CHECK(read.Value().errorCount == 2);
    const TextCatalogDiagnostic* header =
        FindDiagnostic(read.Value(), "'culture' must name the folder culture 'en'");
    REQUIRE(header != nullptr);
    CHECK(header->file.View().EndsWith("Engine/en/Edit.json5", StringComparison::CaseSensitive));
    CHECK(CountDiagnostics(read.Value(), TextCatalogSeverity::Error,
                           "'Edit.Copy' is not in the source language files") == 1);
}

// 이름으로 고른 파일의 열기를 바꾸는 전달 파일 시스템이다: Gone.json5는 목록 뒤 사라진 파일
// (NotFound), Locked.json5는 읽기 IO 오류(AccessDenied)다.
class CatalogHookFileSystem final : public platform::FileSystem {
public:
    platform::FileStatus Open(const char* path, usize pathBytes, platform::FileOpenMode mode,
                              platform::FileHandle*& out) noexcept override {
        const StringView name(path, pathBytes);
        if (name.EndsWith("Gone.json5", StringComparison::CaseSensitive)) {
            return platform::FileStatus{platform::FileCode::NotFound};
        }

        if (name.EndsWith("Locked.json5", StringComparison::CaseSensitive)) {
            return platform::FileStatus{platform::FileCode::AccessDenied};
        }

        return inner.Open(path, pathBytes, mode, out);
    }

    platform::FileStatus FileExists(const char* path, usize pathBytes,
                                    bool& exists) noexcept override {
        return inner.FileExists(path, pathBytes, exists);
    }

    platform::FileStatus Delete(const char* path, usize pathBytes) noexcept override {
        return inner.Delete(path, pathBytes);
    }

    platform::FileStatus Stat(const char* path, usize pathBytes,
                              platform::FileInfo& info) noexcept override {
        return inner.Stat(path, pathBytes, info);
    }

    platform::FileStatus DirectoryExists(const char* path, usize pathBytes,
                                         bool& exists) noexcept override {
        return inner.DirectoryExists(path, pathBytes, exists);
    }

    platform::FileStatus EnumerateDirectory(const char* path, usize pathBytes,
                                            platform::DirectoryVisitor visitor,
                                            void* context) noexcept override {
        return inner.EnumerateDirectory(path, pathBytes, visitor, context);
    }

    platform::FileSystem& inner = platform::PhysicalFileSystem();
};

TEST(TextCatalog_VanishedFileWarnsAndReadErrorsFail) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<512> entries(allocator);
    AppendAcceptedEntry(entries, "Edit.Copy", "복사", "Copy");
    REQUIRE(WritePair(folder, "Engine", "ko", "Edit", "    \"Edit.Copy\": { source: \"Copy\" },\n",
                      entries.View()));
    REQUIRE(folder.Write("Engine/ko/Gone.json5", "{}"));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto ko = CultureTag::Parse("ko");
    REQUIRE(ko);
    CatalogHookFileSystem files;
    auto read = ReadCultureCatalog(files, Span<const StringView>(roots), ko.Value(),
                                   TextCatalogReadMode::Accepted);
    REQUIRE(read);
    CHECK(read.Value().catalog.EntryCount() == 1);
    CHECK(read.Value().errorCount == 0);
    REQUIRE(read.Value().diagnostics.Size() == 1);
    const TextCatalogDiagnostic& gone = read.Value().diagnostics[0];
    CHECK(gone.severity == TextCatalogSeverity::Warning);
    CHECK(gone.message.View().Contains("disappeared", StringComparison::CaseSensitive));
    CHECK(gone.file.View().EndsWith("Gone.json5", StringComparison::CaseSensitive));
    CHECK(gone.line == 0);
    CHECK(gone.column == 0);

    // 없음 밖의 읽기 오류는 읽기 전체의 실패다(파일 오류 대응 — AccessDenied는 DependencyFailed).
    REQUIRE(folder.Write("Engine/ko/Locked.json5", "{}"));
    auto locked = ReadCultureCatalog(files, Span<const StringView>(roots), ko.Value(),
                                     TextCatalogReadMode::Accepted);
    REQUIRE(!locked);
    CHECK(locked.Error() == ErrorCode::DependencyFailed);
}

TEST(TextCatalog_AllocationFailuresAreReported) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<1024> entries(allocator);
    AppendAcceptedEntry(entries, "Edit.Copy", "복사", "Copy");
    entries.Append("    \"Edit.Missing\": { state: \"new\" },\n");
    REQUIRE(WritePair(folder, "Engine", "ko", "Edit",
                      "    \"Edit.Copy\": { source: \"Copy\" },\n"
                      "    \"Edit.Bad\": { source: 3 },\n",
                      entries.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto ko = CultureTag::Parse("ko");
    REQUIRE(ko);
    // n번째 할당을 실패시키며 끝까지 성공할 때까지 늘린다. 실패는 언제나 OutOfMemory이고 성공한
    // 결과는 실패 주입이 없을 때와 같다(조용히 빠진 항목·진단이 없다).
    constexpr uint64 MaxAttempts = 10000;
    bool succeeded = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !succeeded; ++attempt) {
        test::NFailAllocator failing(allocator);
        failing.FailOnAttempt(attempt);
        ScopedTextAllocatorOverride scope(failing);
        auto read =
            ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                               ko.Value(), TextCatalogReadMode::Accepted);
        if (!read) {
            CHECK(read.Error() == ErrorCode::OutOfMemory);
            continue;
        }

        succeeded = true;
        CHECK(read.Value().catalog.EntryCount() == 1);
        CHECK(read.Value().errorCount == 2);
        CHECK(read.Value().diagnostics.Size() == 2);
    }

    CHECK(succeeded);
}

// 7.9절 항목 검사(LZ3c2c): 오류 항목은 넣지 않고 진단, 경고만이면 넣고, 낡은 확정 항목은 검사하지
// 않는다.
TEST(TextCatalog_ItemCheckRejectsAndWarns) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);

    StringBuilder<2048> entries(allocator);
    AppendAcceptedEntry(entries, "A.Ok", "{Count}개 파일을 지울까요?", "Delete {Count} files?");
    AppendAcceptedEntry(entries, "A.Bad", "{Amount}개", "{Count} files");
    AppendAcceptedEntry(entries, "A.Warn", "이름:", "Name: ");
    // 낡은 확정 항목: 원문이 보이므로 검사하지 않는다(틀린 인자여도 진단 없음).
    AppendAcceptedEntry(entries, "A.Stale", "{Amount}", "Old {Count}");
    AppendAcceptedEntry(entries, "Hud.Ok", "확인됨", "OK");
    // 확정 전 항목도 Preview에서 넣으므로 검사한다.
    entries.Append("    \"A.Draft\": { text: \"<b>초안</>\", translatedFrom: \"Draft\", state: "
                   "\"translated\" },\n");
    REQUIRE(WritePair(folder, "Engine", "ko", "Check",
                      "    \"A.Ok\": { source: \"Delete {Count} files?\", args: { Count: "
                      "\"number\" } },\n"
                      "    \"A.Bad\": { source: \"{Count} files\" },\n"
                      "    \"A.Warn\": { source: \"Name: \" },\n"
                      "    \"A.Stale\": { source: \"New {Count}\" },\n"
                      "    \"Hud.Ok\": { source: \"OK\", maxChars: 2 },\n"
                      "    \"A.Draft\": { source: \"Draft\" },\n",
                      entries.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Preview);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(result.catalog.EntryCount() == 3);
    CHECK(result.errorCount == 3);
    CHECK(result.diagnostics.Size() == 5);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text 'A.Bad' uses argument 'Amount'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Warning,
                           "text 'A.Bad' does not use argument 'Count'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Warning, "text 'A.Warn' has 0 leading") ==
          1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "text 'Hud.Ok' has 3 characters") ==
          1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text 'A.Draft' has rich text tag") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "A.Stale") == 0);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Warning, "A.Stale") == 0);

    // 위치는 그 항목의 text 필드다.
    for (const TextCatalogDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.message.View().Contains("'A.Bad' uses", StringComparison::CaseSensitive)) {
            CHECK(diagnostic.line == FirstEntryLine + 1);
            CHECK(diagnostic.column == 22);
        }
    }

    CHECK(ShowText(result.catalog, "A.Warn", "Name: ").value.View() == "이름:");
    CHECK(ShowText(result.catalog, "A.Draft", "Draft").value.View() == "Draft");
    CHECK(ShowText(result.catalog, "Hud.Ok", "OK").value.View() == "OK");
}

// 규칙 13(LZ4d1): 그 언어 복수 범주가 빠진 번역은 오류라 넣지 않는다.
TEST(TextCatalog_ItemCheckRejectsMissingPluralCategories) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    constexpr StringView Files = "{Count, plural, one {# file} other {# files}}";
    StringBuilder<1024> entries(allocator);
    AppendAcceptedEntry(entries, "A.Short", "{Count, plural, one {# файл} other {# файлов}}",
                        Files);
    AppendAcceptedEntry(entries, "A.Full",
                        "{Count, plural, one {# файл} few {# файла} many {# файлов} other {# "
                        "файла}}",
                        Files);
    REQUIRE(
        WritePair(folder, "Engine", "ru", "Check",
                  "    \"A.Short\": { source: \"{Count, plural, one {# file} other {# files}}\" "
                  "},\n"
                  "    \"A.Full\": { source: \"{Count, plural, one {# file} other {# files}}\" "
                  "},\n",
                  entries.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ru", TextCatalogReadMode::Preview);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(result.catalog.EntryCount() == 1);
    CHECK(result.errorCount == 2);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text 'A.Short' has no 'few' case in the plural of 'Count'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text 'A.Short' has no 'many' case") == 1);
}

// 규칙 14(LZ4d2b): 다른 문자 체계의 번역은 경고만 하고 넣는다.
TEST(TextCatalog_ItemCheckWarnsScriptMismatch) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<1024> entries(allocator);
    AppendAcceptedEntry(entries, "A.Open", "파일 열기", "Open file");
    // 검수 끝 항목은 경고하지 않는다(다른 문자 체계의 이름을 일부러 둔 글).
    entries
        .Append("    \"A.Name\": { text: \"김철수\", translatedFrom: \"Kim\", state: \"reviewed\", "
                "accepted: \"")
        .Append(TextAcceptanceHash("김철수").View())
        .Append("\" },\n");
    REQUIRE(WritePair(folder, "Engine", "ja", "Check",
                      "    \"A.Open\": { source: \"Open file\" },\n"
                      "    \"A.Name\": { source: \"Kim\" },\n",
                      entries.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ja", TextCatalogReadMode::Preview);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(result.catalog.EntryCount() == 2);
    CHECK(result.errorCount == 0);
    CHECK(result.diagnostics.Size() == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Warning,
                           "text 'A.Open' has 4 letters in other scripts (most in Hang)") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Warning, "A.Name") == 0);
    CHECK(ShowText(result.catalog, "A.Open", "Open file").value.View() == "파일 열기");
}

TEST(TextCatalog_RejectsSourcePatternErrors) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<1024> entries(allocator);
    AppendAcceptedEntry(entries, "A.Broken", "{Count", "{Count");
    REQUIRE(WritePair(folder, "Engine", "ko", "Check",
                      "    \"A.Broken\": { source: \"{Count\" },\n", entries.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Preview);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(result.catalog.EntryCount() == 0);
    CHECK(result.errorCount == 2);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text 'A.Broken' has a source text pattern error (unclosed argument") ==
          1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "has no usable source entry") == 1);
}

// 원문 args 선언(둘째 항목의 구간)·reviewed·언어 태그가 항목 검사에 닿는다.
TEST(TextCatalog_ItemCheckUsesEntryContext) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<2048> entries(allocator);
    AppendAcceptedEntry(entries, "A.First", "{Count}개", "{Count} a");
    AppendAcceptedEntry(entries, "A.Second", "{Name, plural, other {#}} 나", "{Name} b");
    AppendAcceptedEntry(entries, "A.Copy", "open", "Open");
    entries
        .Append(
            "    \"A.Review\": { text: \"Close\", translatedFrom: \"Close\", state: \"reviewed\", "
            "accepted: \"")
        .Append(TextAcceptanceHash("Close").View())
        .Append("\" },\n");
    REQUIRE(WritePair(folder, "Engine", "ko", "Check",
                      "    \"A.First\": { source: \"{Count} a\", args: { Count: \"number\" } },\n"
                      "    \"A.Second\": { source: \"{Name} b\", args: { Name: \"text\" } },\n"
                      "    \"A.Copy\": { source: \"Open\" },\n"
                      "    \"A.Review\": { source: \"Close\" },\n",
                      entries.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(result.catalog.EntryCount() == 3);
    CHECK(result.errorCount == 1);
    CHECK(result.diagnostics.Size() == 2);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text 'A.Second' uses text argument 'Name' as a number") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Warning, "text 'A.Copy' is the same") == 1);

    // 언어 태그: ja 번역문의 josa는 경고다(넣는다).
    StringBuilder<1024> japanese(allocator);
    AppendAcceptedEntry(japanese, "A.Josa", "{Name, josa, 을}保存", "Save {Name}");
    REQUIRE(WritePair(folder, "Engine", "ja", "Josa",
                      "    \"A.Josa\": { source: \"Save {Name}\" },\n", japanese.View()));
    auto ja = ReadCatalog(Span<const StringView>(roots), "ja", TextCatalogReadMode::Accepted);
    REQUIRE(ja);
    CHECK(ja.Value().catalog.EntryCount() == 1);
    CHECK(CountDiagnostics(ja.Value(), TextCatalogSeverity::Warning, "text 'A.Josa' uses josa") ==
          1);
}

// Accepted의 확정 전 항목은 넣지 않으므로 검사하지 않는다.
TEST(TextCatalog_ItemCheckSkipsUnacceptedEntriesWhenAccepted) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WritePair(folder, "Engine", "ko", "Check", "    \"A.Draft\": { source: \"Draft\" },\n",
                      "    \"A.Draft\": { text: \"<b>초안</>\", translatedFrom: \"Draft\", state: "
                      "\"translated\" },\n"));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    CHECK(read.Value().errorCount == 0);
    REQUIRE(read.Value().diagnostics.Size() == 1);
    CHECK(CountDiagnostics(read.Value(), TextCatalogSeverity::Warning, "is not accepted") == 1);
}

TEST(TextCatalog_RejectsSourceDeclarationConflicts) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<1024> entries(allocator);
    AppendAcceptedEntry(entries, "A.Conflict", "{Count}개", "{Count, plural, other {# files}}");
    AppendAcceptedEntry(entries, "A.When", "{When, date, long} 저장", "Saved {When, date}");
    AppendAcceptedEntry(entries, "A.Took", "{Took, duration} 걸림", "Took {Took, duration}");
    AppendAcceptedEntry(entries, "A.Price", "값 {Price, number, currency}",
                        "Price {Price, number, currency}");
    REQUIRE(WritePair(folder, "Engine", "ko", "Check",
                      "    \"A.Conflict\": { source: \"{Count, plural, other {# files}}\", args: { "
                      "Count: \"text\" } },\n"
                      "    \"A.Dated\": { source: \"{When, date}\", args: { When: \"number\" } },\n"
                      "    \"A.Counted\": { source: \"{N, number}\", args: { N: \"date\" } },\n"
                      "    \"A.Paid\": { source: \"{P, number, currency}\", args: { P: \"number\" "
                      "} },\n"
                      "    \"A.Spent\": { source: \"{T, duration}\", args: { T: \"date\" } },\n"
                      "    \"A.Took\": { source: \"Took {Took, duration}\", args: { Took: "
                      "\"duration\" } },\n"
                      "    \"A.Price\": { source: \"Price {Price, number, currency}\", args: { "
                      "Price: \"currency\" } },\n"
                      "    \"A.When\": { source: \"Saved {When, date}\", args: { When: \"date\" } "
                      "},\n",
                      entries.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    CHECK(read.Value().catalog.EntryCount() == 3);
    CHECK(CountDiagnostics(read.Value(), TextCatalogSeverity::Error,
                           "text 'A.Conflict' declares argument 'Count' as \"text\"") == 1);
    CHECK(CountDiagnostics(read.Value(), TextCatalogSeverity::Error,
                           "text 'A.Dated' declares argument 'When' as \"number\"") == 1);
    CHECK(CountDiagnostics(read.Value(), TextCatalogSeverity::Error,
                           "text 'A.Counted' declares argument 'N' as \"date\"") == 1);
    CHECK(CountDiagnostics(read.Value(), TextCatalogSeverity::Error,
                           "text 'A.Paid' declares argument 'P' as \"number\"") == 1);
    CHECK(CountDiagnostics(read.Value(), TextCatalogSeverity::Error,
                           "text 'A.Spent' declares argument 'T' as \"date\"") == 1);
    CHECK(CountDiagnostics(read.Value(), TextCatalogSeverity::Error,
                           "has no usable source entry") == 1);
}

// 같은 원문이어도 args·maxChars가 다르면 합치지 않는다(조용히 한쪽을 버리지 않게).
TEST(TextCatalog_MergeRequiresSameDeclarations) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WritePair(folder, "Engine", "ko", "Hud",
                      "    \"Hud.Ok\": { source: \"OK\", maxChars: 2 },\n", ""));
    REQUIRE(WritePair(folder, "Game", "ko", "Hud",
                      "    \"Hud.Ok\": { source: \"OK\", maxChars: 4 },\n", ""));
    const String engine = CatalogRootPath(folder, "Engine");
    const String game = CatalogRootPath(folder, "Game");
    const StringView roots[] = {engine.View(), game.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(!read);
    CHECK(read.Error() == ErrorCode::AlreadyExists);

    REQUIRE(WritePair(
        folder, "Game", "ko", "Hud",
        "    \"Hud.Ok\": { source: \"OK\", maxChars: 2, args: { Count: \"number\" } },\n", ""));
    auto args = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(!args);
    CHECK(args.Error() == ErrorCode::AlreadyExists);

    // args 순서만 다르면 같다.
    REQUIRE(WritePair(folder, "Engine", "ko", "Hud",
                      "    \"Hud.Ok\": { source: \"OK\", maxChars: 2, args: { A: \"text\", B: "
                      "\"number\" } },\n",
                      ""));
    REQUIRE(WritePair(folder, "Game", "ko", "Hud",
                      "    \"Hud.Ok\": { source: \"OK\", maxChars: 2, args: { B: \"number\", A: "
                      "\"text\" } },\n",
                      ""));
    CHECK(ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted));
}

} // namespace catalog_files_tests_file
