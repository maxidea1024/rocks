#include "TextServiceTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextAllocatorOverride.h>
#include <Localization/TextKeyView.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TextCatalog/TextCatalogTrace.h>
#include <TextCatalog/TextService.h>
#include <string.h>

using namespace rocks;
namespace text_service_tests_file {

using namespace rocks::textcatalogtest;

// TextService 시험이다(Docs/Design/Localization 8.3절, LZ3d1).

constexpr const char* DiagnosticTemplate = "{File}:{Line}:{Column}: {Message}";
constexpr const char* NotTagTemplate =
    "Localization folder '{Folder}' in '{Root}' is not a culture tag ({Error}); it is skipped";
constexpr const char* NotCanonicalTemplate =
    "Localization folder '{Folder}' in '{Root}' is not in canonical form (expected "
    "'{Expected}'); it is skipped";
constexpr const char* OutsideTablesTemplate =
    "Localization folder '{Folder}' in '{Root}' names a culture outside the CLDR tables; it is "
    "skipped";
constexpr const char* CaseOnlyTemplate =
    "Localization folder '{Folder}' in '{Root}' differs from the culture tag '{Expected}' only in "
    "letter case; rename the folder to the tag";
constexpr const char* TooManyFoldersTemplate =
    "Localization root '{Root}' has {Count} folders, more than the limit {Limit}";
constexpr const char* NoCldrNumbersTemplate =
    "Culture {Culture} has no CLDR number data; numbers use the CLDR root format";

// 알림을 받은 revision을 모은다.
struct RevisionJournal {
    static constexpr usize MaxRevisions = 16;

    uint64 revisions[MaxRevisions]{};
    usize count = 0;

    void Record(uint64 revision) noexcept {
        if (count < MaxRevisions) {
            revisions[count] = revision;
        }

        ++count;
    }
};

TEST(TextService_StartsInSourceCulture) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    CHECK(service->Culture() == "en");
    const TextContextSnapshot context = service->Acquire();
    CHECK(context.IsValid());
    CHECK(context.Revision() == SourceTextContextRevision);
    CHECK(context.Chain().IsEmpty());
    CHECK(context.Culture() == SourceTextCulture);
    CHECK(ShowWith(context, "Edit.Copy", "Copy").View() == "Copy");
}

TEST(TextService_PublishesCultureAndNotifies) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    RevisionJournal journal;
    REQUIRE(service->OnTextRevisionChanged().TryAddLambda(
        [&journal](uint64 revision) noexcept { journal.Record(revision); }));

    // 원문 이름도 받는다(정규화 — KO는 ko).
    REQUIRE(service->SetCulture("KO"));
    CHECK(service->Culture() == "ko");
    const TextContextSnapshot first = service->Acquire();
    REQUIRE(first.Chain().Size() == 1);
    CHECK(first.Chain()[0].Culture() == "ko");
    CHECK(first.Culture() == "ko");
    CHECK(first.Revision() > SourceTextContextRevision);
    REQUIRE(journal.count == 1);
    CHECK(journal.revisions[0] == first.Revision());
    CHECK(ShowWith(first, "Edit.Copy", "Copy").View() == "복사");
    CHECK(ShowWith(first, "Edit.Paste", "Paste").View() == "붙여넣기");

    // 같은 언어로 다시 부르면 다시 읽어 새 revision으로 게시한다. 이전 문맥은 그대로 쓸 수 있다.
    REQUIRE(service->SetCulture("ko"));
    const TextContextSnapshot second = service->Acquire();
    CHECK(second.Revision() > first.Revision());
    REQUIRE(journal.count == 2);
    CHECK(journal.revisions[1] == second.Revision());
    CHECK(ShowWith(first, "Edit.Copy", "Copy").View() == "복사");

    // 문맥 언어는 고른 폴더가 아니라 요청한 태그다(9.3절 LZ3f1 — 글꼴·서식이 따른다).
    REQUIRE(service->SetCulture("ko-KR"));
    const TextContextSnapshot region = service->Acquire();
    REQUIRE(region.Chain().Size() == 1);
    CHECK(region.Chain()[0].Culture() == "ko");
    CHECK(region.Culture() == "ko-KR");
}

// 사슬: ko-KR 요청은 ko-KR 폴더 다음 ko 폴더다. ko-KR의 낡은 번역이 ko의 맞는 번역을 가리지
// 않는다. ko 요청도 확장형 ko-Kore-KR에서 시작하므로 같은 순서다(8.2절).
TEST(TextService_ChainPrefersRegionThenLanguage) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Menu",
                         "    \"Menu.Open\": { source: \"Open\" },\n"
                         "    \"Menu.Save\": { source: \"Save\" },\n"));
    StringBuilder<1024> region(allocator);
    AppendAcceptedEntry(region, "Menu.Open", "열기(옛)", "Open file");
    AppendAcceptedEntry(region, "Menu.Save", "저장(지역)", "Save");
    StringBuilder<1024> language(allocator);
    AppendAcceptedEntry(language, "Menu.Open", "열기", "Open");
    AppendAcceptedEntry(language, "Menu.Save", "저장", "Save");
    REQUIRE(WriteCatalog(folder, "Engine", "ko-KR", "ko-KR", "Menu", region.View()));
    REQUIRE(WriteCatalog(folder, "Engine", "ko", "ko", "Menu", language.View()));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));

    const StringView requests[] = {"ko-KR", "ko"};
    for (const StringView requested : requests) {
        REQUIRE(service->SetCulture(requested));
        CHECK(service->Culture() == requested);
        const TextContextSnapshot context = service->Acquire();
        REQUIRE(context.Chain().Size() == 2);
        CHECK(context.Chain()[0].Culture() == "ko-KR");
        CHECK(context.Chain()[1].Culture() == "ko");
        CHECK(ShowWith(context, "Menu.Open", "Open").View() == "열기");
        CHECK(ShowWith(context, "Menu.Save", "Save").View() == "저장(지역)");
    }
}

// 원문 언어: en은 catalog 없이 원문 문맥(새 revision)이다. 폴더가 없는 en-GB도 원문이고, 폴더가
// 있는 en-GB는 그 catalog를 쓴다.
TEST(TextService_SourceLanguageNeedsNoFolder) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    RevisionJournal journal;
    REQUIRE(service->OnTextRevisionChanged().TryAddLambda(
        [&journal](uint64 revision) noexcept { journal.Record(revision); }));

    REQUIRE(service->SetCulture("ko"));
    REQUIRE(service->SetCulture("en"));
    CHECK(service->Culture() == "en");
    TextContextSnapshot context = service->Acquire();
    CHECK(context.Chain().IsEmpty());
    CHECK(context.Revision() > SourceTextContextRevision);
    REQUIRE(journal.count == 2);
    CHECK(journal.revisions[1] == context.Revision());
    CHECK(ShowWith(context, "Edit.Copy", "Copy").View() == "Copy");

    REQUIRE(service->SetCulture("en_gb"));
    CHECK(service->Culture() == "en-GB");
    CHECK(service->Acquire().Chain().IsEmpty());
    CHECK(service->Acquire().Culture() == "en-GB");

    StringBuilder<512> british(allocator);
    AppendAcceptedEntry(british, "Edit.Copy", "Copy (GB)", "Copy");
    REQUIRE(WriteCatalog(folder, "Engine", "en-GB", "en-GB", "Edit", british.View()));
    REQUIRE(service->SetCulture("en-GB"));
    context = service->Acquire();
    REQUIRE(context.Chain().Size() == 1);
    CHECK(context.Chain()[0].Culture() == "en-GB");
    CHECK(ShowWith(context, "Edit.Copy", "Copy").View() == "Copy (GB)");
}

// pseudo 언어(8.5절 — LZ3g): pseudo·en-XA는 폴더를 찾거나 읽지 않고 pseudo 문맥을 게시한다(en-XA
// 폴더가 있어도 읽지 않는다). 출시 빌드는 Unsupported이고 지금 언어가 그대로다.
TEST(TextService_PseudoNeedsNoFolder) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    StringBuilder<512> pseudoFolder(allocator);
    AppendAcceptedEntry(pseudoFolder, "Edit.Copy", "Copy (XA)", "Copy");
    REQUIRE(WriteCatalog(folder, "Engine", "en-XA", "en-XA", "Edit", pseudoFolder.View()));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    RevisionJournal journal;
    REQUIRE(service->OnTextRevisionChanged().TryAddLambda(
        [&journal](uint64 revision) noexcept { journal.Record(revision); }));

    REQUIRE(service->SetCulture("ko"));
    REQUIRE(journal.count == 1);
    if (IsReleaseBuild) {
        CHECK(service->SetCulture("pseudo").Error() == ErrorCode::Unsupported);
        CHECK(service->SetCulture("en-XA").Error() == ErrorCode::Unsupported);
        CHECK(service->Culture() == "ko");
        CHECK(journal.count == 1);
        return;
    }

    // "Copy"는 [Çöpý!!] 다.
    constexpr StringView PseudoCopy = "[\xC3\x87"
                                      "\xC3\xB6"
                                      "p\xC3\xBD"
                                      "!!]";
    // ko에서 못 찾은 번역이 카운터에 있다가 pseudo에서 0이 된다(원문 언어처럼 진단하지 않는다).
    CHECK(ShowWith(service->Acquire(), "Edit.Missing", "Missing").View() == "Missing");
    CHECK(MissingTranslationsCounter.Value() == 1);

    constexpr usize RequestCount = 2;
    const StringView requests[RequestCount] = {"PSEUDO", "en_xa"};
    const StringView expected[RequestCount] = {"pseudo", "en-XA"};
    for (usize index = 0; index < RequestCount; ++index) {
        REQUIRE(service->SetCulture(requests[index]));
        CHECK(MissingTranslationsCounter.Value() == 0);
        CHECK(StaleTranslationsCounter.Value() == 0);
        CHECK(service->Culture() == expected[index]);
        const TextContextSnapshot context = service->Acquire();
        CHECK(context.IsPseudo());
        CHECK(context.Culture() == expected[index]);
        CHECK(context.Chain().IsEmpty());
        REQUIRE(journal.count == index + 2);
        CHECK(journal.revisions[index + 1] == context.Revision());
        CHECK(ShowWith(context, "Edit.Copy", "Copy").View() == PseudoCopy);
    }

    // pseudo에서 다른 언어로 돌아간다.
    REQUIRE(service->SetCulture("ko"));
    CHECK(!service->Acquire().IsPseudo());
    CHECK(ShowWith(service->Acquire(), "Edit.Copy", "Copy").View() == "복사");
}

// 실패하면 언어·문맥이 그대로이고 알리지 않는다.
TEST(TextService_FailuresKeepCurrentCulture) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    RevisionJournal journal;
    REQUIRE(service->OnTextRevisionChanged().TryAddLambda(
        [&journal](uint64 revision) noexcept { journal.Record(revision); }));
    REQUIRE(service->SetCulture("ko"));
    const uint64 revision = service->Acquire().Revision();

    CHECK(service->SetCulture("").Error() == ErrorCode::InvalidArgument);
    CHECK(service->SetCulture("ko-").Error() == ErrorCode::InvalidArgument);
    CHECK(service->SetCulture("ko-x-private").Error() == ErrorCode::InvalidArgument);
    // 표에 없는 언어는 폴더가 없어도 Unsupported다.
    CHECK(service->SetCulture("xx").Error() == ErrorCode::Unsupported);
    // 언어 폴더가 없다.
    CHECK(service->SetCulture("fr").Error() == ErrorCode::NotFound);
    CHECK(service->SetCulture("ja-JP").Error() == ErrorCode::NotFound);
    // 태그가 MaxCultureTagBytes를 넘는다.
    const StringView longTag =
        "ko-variant1-variant2-variant3-variant4-variant5-variant6-variant7-variant8";
    REQUIRE(longTag.ByteCount() > MaxCultureTagBytes);
    CHECK(service->SetCulture(longTag).Error() == ErrorCode::CapacityExceeded);

    CHECK(service->Culture() == "ko");
    CHECK(service->Acquire().Revision() == revision);
    CHECK(journal.count == 1);
}

// 같은 키가 두 루트의 원문 파일에서 다른 원문이면 AlreadyExists이고 언어는 그대로다.
TEST(TextService_SourceConflictFails) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    REQUIRE(WriteCatalog(folder, "Game", "en", "en", "Edit",
                         "    \"Edit.Copy\": { source: \"Copy it\" },\n"));
    const String engine = CatalogRootPath(folder, "Engine");
    const String game = CatalogRootPath(folder, "Game");
    const StringView roots[] = {engine.View(), game.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    RevisionJournal journal;
    REQUIRE(service->OnTextRevisionChanged().TryAddLambda(
        [&journal](uint64 revision) noexcept { journal.Record(revision); }));
    CHECK(service->SetCulture("ko").Error() == ErrorCode::AlreadyExists);
    CHECK(service->Culture() == "en");
    CHECK(service->Acquire().Revision() == SourceTextContextRevision);
    CHECK(journal.count == 0);
}

// 정규화 표기와 대소문자만 다른 폴더는 건너뛸 수 없다(대소문자를 가리지 않는 파일 시스템에서는
// 읽기가 그 폴더를 연다) — Error 로그와 InvalidArgument이고 언어는 그대로다.
TEST(TextService_CaseOnlyFolderFails) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    REQUIRE(folder.MakeFolders("Game/Ko"));
    const String engine = CatalogRootPath(folder, "Engine");
    const String game = CatalogRootPath(folder, "Game");
    const StringView roots[] = {engine.View(), game.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    CHECK(service->SetCulture("ko").Error() == ErrorCode::InvalidArgument);
    CHECK(service->Culture() == "en");
    CHECK(logs.Count(LogLevel::Error, CaseOnlyTemplate) == 1);

    // 원문 언어 폴더도 같다(EN).
    CatalogScratchDirectory other;
    REQUIRE(other.created);
    REQUIRE(other.MakeFolders("Engine/EN"));
    const String upper = CatalogRootPath(other, "Engine");
    const StringView upperRoots[] = {upper.View()};
    UniquePtr<TextService> source = MakeService(Span<const StringView>(upperRoots));
    CHECK(source->SetCulture("en").Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, CaseOnlyTemplate) == 2);
}

// 루트 하나 바로 아래 폴더가 MaxTextCatalogRootFolders를 넘으면 CapacityExceeded다.
TEST(TextService_RootFolderLimit) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    for (usize index = 0; index + 2 < MaxTextCatalogRootFolders; ++index) {
        char name[32]{};
        FixedStringBuilder builder{Span<char>(name)};
        REQUIRE(builder.TryAppendFormat("Engine/_extra{}", index));
        REQUIRE(folder.MakeFolders(builder.View()));
    }

    // en·ko와 합쳐 한도 그대로면 읽는다(태그가 아닌 폴더는 Warning).
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    REQUIRE(service->SetCulture("ko"));

    REQUIRE(folder.MakeFolders("Engine/_overflow"));
    CHECK(service->SetCulture("en").Error() == ErrorCode::CapacityExceeded);
    CHECK(service->Culture() == "ko");
    CHECK(logs.Count(LogLevel::Error, TooManyFoldersTemplate) == 1);
}

// 언어 폴더 찾기: 정규화 표기가 아닌 폴더·태그가 아닌 폴더·표에 없는 언어 폴더는 Warning 뒤 뺀다.
// 두 루트의 같은 언어 폴더는 한 언어로 합쳐 읽는다.
TEST(TextService_SkipsBadFoldersAndMergesRoots) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    REQUIRE(WriteCatalog(folder, "Game", "en", "en", "Hud",
                         "    \"Hud.Health\": { source: \"Health\" },\n"));
    StringBuilder<512> hud(allocator);
    AppendAcceptedEntry(hud, "Hud.Health", "체력", "Health");
    REQUIRE(WriteCatalog(folder, "Game", "ko", "ko", "Hud", hud.View()));
    REQUIRE(folder.MakeFolders("Game/ko_KR"));
    REQUIRE(folder.MakeFolders("Game/_old"));
    REQUIRE(folder.MakeFolders("Game/xx"));
    const String engine = CatalogRootPath(folder, "Engine");
    const String game = CatalogRootPath(folder, "Game");
    const StringView roots[] = {engine.View(), game.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));

    REQUIRE(service->SetCulture("ko-KR"));
    const TextContextSnapshot context = service->Acquire();
    REQUIRE(context.Chain().Size() == 1);
    CHECK(context.Chain()[0].Culture() == "ko");
    CHECK(ShowWith(context, "Edit.Copy", "Copy").View() == "복사");
    CHECK(ShowWith(context, "Hud.Health", "Health").View() == "체력");
    CHECK(logs.Count(LogLevel::Warning, NotCanonicalTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, NotTagTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, OutsideTablesTemplate) == 1);
}

// 번역이 있는 언어 목록이다(8.4절 LZ5e1 — UE GetLocalizedCultureNames). 원문 폴더(en)는 빼고 원문
// 변형(en-GB)은 넣으며, 두 루트의 같은 언어는 한 번, 바이트 순이다. 태그가 아닌 폴더는 Warning
// 뒤 뺀다. 대소문자만 다른 폴더는 InvalidArgument이고 out은 비어 있다.
TEST(TextService_LocalizedCultures) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    REQUIRE(folder.MakeFolders("Game/ko"));
    REQUIRE(folder.MakeFolders("Game/de"));
    REQUIRE(folder.MakeFolders("Game/en-GB"));
    REQUIRE(folder.MakeFolders("Game/_old"));
    const String engine = CatalogRootPath(folder, "Engine");
    const String game = CatalogRootPath(folder, "Game");
    const StringView roots[] = {engine.View(), game.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));

    Array<CultureTag> cultures(allocator);
    REQUIRE(service->LocalizedCultures(cultures));
    REQUIRE(cultures.Size() == 3);
    CHECK(cultures[0].View() == "de");
    CHECK(cultures[1].View() == "en-GB");
    CHECK(cultures[2].View() == "ko");
    CHECK(logs.Count(LogLevel::Warning, NotTagTemplate) == 1);

    // 다시 부르면 out을 비우고 다시 채운다.
    REQUIRE(service->LocalizedCultures(cultures));
    CHECK(cultures.Size() == 3);

    // 대소문자만 다른 폴더(fr 자리의 FR)는 건너뛸 수 없다.
    REQUIRE(folder.MakeFolders("Game/FR"));
    CHECK(service->LocalizedCultures(cultures).Error() == ErrorCode::InvalidArgument);
    CHECK(cultures.IsEmpty());
    CHECK(logs.Count(LogLevel::Error, CaseOnlyTemplate) == 1);
}

// CLDR 숫자 데이터가 없는 언어(mt — 넣은 modern 범위 밖)는 번역은 게시하고 숫자만 root 표기이며,
// 그 culture 태그를 처음 게시할 때 Warning 한 번이다(5.6절 "LZ4b 구현 규칙"). 원문 언어의 다른
// 문자 체계(en-Dsrt)도 알린다.
TEST(TextService_WarnsOnceForCultureWithoutCldrNumbers) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    StringBuilder<512> maltese(allocator);
    AppendAcceptedEntry(maltese, "Edit.Copy", "Ikkopja", "Copy");
    REQUIRE(WriteCatalog(folder, "Engine", "mt", "mt", "Edit", maltese.View()));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));

    REQUIRE(service->SetCulture("ko"));
    CHECK(!service->Acquire().UsesRootNumbers());
    CHECK(logs.Count(LogLevel::Warning, NoCldrNumbersTemplate) == 0);

    REQUIRE(service->SetCulture("mt"));
    const TextContextSnapshot context = service->Acquire();
    CHECK(context.UsesRootNumbers());
    CHECK(context.Rules().Cardinal(TextNumber::Signed(2)) == PluralCategory::Two);
    CHECK(ShowWith(context, "Edit.Copy", "Copy").View() == "Ikkopja");
    CHECK(logs.Count(LogLevel::Warning, NoCldrNumbersTemplate) == 1);

    // 같은 언어를 다시 게시하거나 다른 언어 뒤에 돌아와도 다시 남기지 않는다.
    REQUIRE(service->SetCulture("mt"));
    REQUIRE(service->SetCulture("ko"));
    REQUIRE(service->SetCulture("mt"));
    CHECK(service->Acquire().UsesRootNumbers());
    CHECK(logs.Count(LogLevel::Warning, NoCldrNumbersTemplate) == 1);

    // 다시 읽기(번역 파일 변경)도 다시 남기지 않는다.
    StringBuilder<512> changed(allocator);
    AppendAcceptedEntry(changed, "Edit.Copy", "Kopja", "Copy");
    REQUIRE(WriteCatalog(folder, "Engine", "mt", "mt", "Edit", changed.View()));
    service->NoteFileChange(MakeChange(platform::DirectoryChangeKind::Modified, "mt/Edit.json5"));
    auto reloaded = service->ReloadChangedFiles();
    REQUIRE(reloaded);
    CHECK(reloaded.Value());
    CHECK(ShowWith(service->Acquire(), "Edit.Copy", "Copy").View() == "Kopja");
    CHECK(logs.Count(LogLevel::Warning, NoCldrNumbersTemplate) == 1);

    // 태그마다 한 번이다(숫자 profile은 지역까지 본 사슬로 정한다): mt-MT는 따로 한 번.
    REQUIRE(service->SetCulture("mt-MT"));
    CHECK(logs.Count(LogLevel::Warning, NoCldrNumbersTemplate) == 2);

    // 원문 언어의 다른 문자 체계도 숫자가 root 표기라 알린다(복수형은 en 규칙).
    REQUIRE(service->SetCulture("en-Dsrt"));
    CHECK(service->Acquire().UsesRootNumbers());
    CHECK(service->Acquire().Rules().Cardinal(TextNumber::Signed(1)) == PluralCategory::One);
    CHECK(logs.Count(LogLevel::Warning, NoCldrNumbersTemplate) == 3);
}

// 서식 언어만 바꾸기(8.8절 LZ10c): 사슬과 번역은 그대로이고 표기만 바뀐다. 같은 값이면 게시하지
// 않고, 실패하면 문맥이 그대로다. 빈 값은 화면 언어를 따른다.
TEST(TextService_SetsTheFormatCulture) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    CHECK(service->FormatCulture() == "en");
    REQUIRE(service->SetCulture("ko"));
    CHECK(service->FormatCulture() == "ko");
    RevisionJournal journal;
    REQUIRE(service->OnTextRevisionChanged().TryAddLambda(
        [&journal](uint64 revision) noexcept { journal.Record(revision); }));

    REQUIRE(service->SetFormatCulture("DE"));
    const TextContextSnapshot german = service->Acquire();
    CHECK(service->Culture() == "ko");
    CHECK(service->FormatCulture() == "de");
    CHECK(german.Culture() == "ko");
    CHECK(german.FormatCulture() == "de");
    REQUIRE(german.Chain().Size() == 1);
    CHECK(german.Chain()[0].Culture() == "ko");
    CHECK(ShowWith(german, "Edit.Copy", "Copy").View() == "복사");
    REQUIRE(journal.count == 1);
    CHECK(journal.revisions[0] == german.Revision());

    // 같은 값은 게시하지 않는다.
    REQUIRE(service->SetFormatCulture("de"));
    CHECK(journal.count == 1);

    CHECK(service->SetFormatCulture("de-").Error() == ErrorCode::InvalidArgument);
    CHECK(service->SetFormatCulture("en-XA").Error() == ErrorCode::InvalidArgument);
    CHECK(service->SetFormatCulture("xx").Error() == ErrorCode::Unsupported);
    CHECK(journal.count == 1);
    CHECK(service->Acquire().Revision() == german.Revision());

    REQUIRE(service->SetFormatCulture(""));
    CHECK(journal.count == 2);
    CHECK(service->FormatCulture() == "ko");

    // 따르는 중에 같은 언어를 고르면 표기가 그대로라 게시하지 않고, 다음 SetCulture가 지킨다.
    REQUIRE(service->SetFormatCulture("ko"));
    CHECK(journal.count == 2);
    REQUIRE(service->SetCulture("en"));
    CHECK(service->FormatCulture() == "ko");
    CHECK(journal.count == 3);
}

// SetCulture는 고른 서식 언어를 지키고 OS에서 온 것은 버린다. SetCultures는 한 번만 게시하고,
// 어느 쪽이든 실패하면 둘 다 그대로다.
TEST(TextService_CulturesChangeTogether) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    RevisionJournal journal;
    REQUIRE(service->OnTextRevisionChanged().TryAddLambda(
        [&journal](uint64 revision) noexcept { journal.Record(revision); }));

    TextCultureSelection selection;
    selection.culture = "ko";
    selection.formatCulture = "de";
    REQUIRE(service->SetCultures(selection));
    CHECK(journal.count == 1);
    REQUIRE(service->SetCulture("en"));
    CHECK(service->FormatCulture() == "de");

    selection.formatIsDefault = true;
    REQUIRE(service->SetCultures(selection));
    CHECK(service->FormatCulture() == "de");
    // 같은 값을 분명히 고르면 게시 없이 출처만 바뀌어 다음 SetCulture가 지킨다.
    REQUIRE(service->SetFormatCulture("de"));
    CHECK(journal.count == 3);
    REQUIRE(service->SetCulture("en"));
    CHECK(service->FormatCulture() == "de");
    REQUIRE(service->SetCultures(selection));
    REQUIRE(service->SetCulture("en"));
    CHECK(service->FormatCulture() == "en");
    CHECK(journal.count == 6);

    // 실패하면 둘 다 그대로다.
    selection.culture = "fr";
    CHECK(service->SetCultures(selection).Error() == ErrorCode::NotFound);
    selection.culture = "ko";
    selection.formatCulture = "xx";
    CHECK(service->SetCultures(selection).Error() == ErrorCode::Unsupported);
    CHECK(service->Culture() == "en");
    CHECK(service->FormatCulture() == "en");
    CHECK(journal.count == 6);

    // pseudo 화면 언어의 표기는 원문 언어이고 따로 고를 수 있다.
    if (!IsReleaseBuild) {
        REQUIRE(service->SetCulture("en-XA"));
        CHECK(service->FormatCulture() == "en");
        REQUIRE(service->SetFormatCulture("de"));
        CHECK(service->Culture() == "en-XA");
        CHECK(service->Acquire().IsPseudo());
        CHECK(service->FormatCulture() == "de");
    }
}

// 숫자 데이터가 없는 서식 언어는 화면 언어처럼 한 번 경고하고, 번역이 있는지는 폴더만 본다.
TEST(TextService_FormatCultureRootNumbersAndTranslations) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    REQUIRE(service->SetFormatCulture("mt"));
    CHECK(service->Acquire().UsesRootNumbers());
    REQUIRE(service->SetFormatCulture("de"));
    CHECK(!service->Acquire().UsesRootNumbers());
    REQUIRE(service->SetFormatCulture("mt"));
    CHECK(logs.Count(LogLevel::Warning, NoCldrNumbersTemplate) == 1);

    struct TranslationCase {
        StringView culture;
        bool translated;
    };

    const TranslationCase cases[] = {
        {"ko", true},     {"ko-KR", true},           {"en", true}, {"en-GB", true}, {"de", false},
        {"ja-JP", false}, {"en-XA", !IsReleaseBuild}};
    for (const TranslationCase& row : cases) {
        auto found = service->HasTranslation(row.culture);
        REQUIRE(found);
        CHECK(found.Value() == row.translated);
    }

    CHECK(service->HasTranslation("ko-").Error() == ErrorCode::InvalidArgument);
    CHECK(service->HasTranslation("xx").Error() == ErrorCode::Unsupported);
}

// 읽기 진단은 그 무게로 로그에 남는다(파일:행:열: 메시지).
TEST(TextService_LogsReadDiagnostics) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Edit",
                         "    \"Edit.Copy\": { source: \"Copy\" },\n"
                         "    \"Edit.Cut\": { source: \"Cut\" },\n"));
    StringBuilder<1024> entries(allocator);
    AppendAcceptedEntry(entries, "Edit.Copy", "복사", "Copy");
    // 원문에 없는 키는 Error 진단이다.
    AppendAcceptedEntry(entries, "Edit.Gone", "없음", "Gone");
    // 확정 전 항목은 Accepted 읽기에서 Warning 진단이다.
    entries.Append("    \"Edit.Cut\": { text: \"잘라내기\", translatedFrom: \"Cut\", state: "
                   "\"translated\" },\n");
    REQUIRE(WriteCatalog(folder, "Engine", "ko", "ko", "Edit", entries.View()));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    TextServiceDesc desc;
    desc.roots = Span<const StringView>(roots);
    desc.mode = TextCatalogReadMode::Accepted;
    auto service = TextService::Create(desc);
    REQUIRE(service);

    REQUIRE(service.Value()->SetCulture("ko"));
    CHECK(logs.Count(LogLevel::Error, DiagnosticTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, DiagnosticTemplate) == 1);
    const TextContextSnapshot context = service.Value()->Acquire();
    CHECK(ShowWith(context, "Edit.Copy", "Copy").View() == "복사");
    CHECK(ShowWith(context, "Edit.Cut", "Cut").View() == "Cut");
}

TEST(TextService_CreateRejectsBadRoots) {
    const StringView empty[] = {"Engine/Content/Localization", ""};
    TextServiceDesc desc;
    desc.roots = Span<const StringView>(empty);
    CHECK(TextService::Create(desc).Error() == ErrorCode::InvalidArgument);

    StringView many[MaxTextCatalogRoots + 1];
    for (StringView& root : many) {
        root = "Engine/Content/Localization";
    }

    desc.roots = Span<const StringView>(many);
    CHECK(TextService::Create(desc).Error() == ErrorCode::CapacityExceeded);
    desc.roots = Span<const StringView>(many, MaxTextCatalogRoots);
    CHECK(TextService::Create(desc));
    // root가 없으면 원문 언어만 쓸 수 있다.
    desc.roots = {};
    auto bare = TextService::Create(desc);
    REQUIRE(bare);
    CHECK(bare.Value()->SetCulture("en"));
    CHECK(bare.Value()->SetCulture("ko").Error() == ErrorCode::NotFound);
}

// 다른 스레드의 Acquire는 게시 중에도 늘 유효한 문맥 하나를 받는다(원문 또는 ko 한 단계). 읽는
// 스레드가 읽기 시작했다고 알린 뒤에 게시하고, 게시를 다 마쳤다고 알릴 때까지 읽으므로 둘이 반드시
// 겹친다(시간에 기대지 않는 gate).
struct AcquireReader {
    const TextService* service = nullptr;
    uint32 started = 0;
    uint32 done = 0;
    uint64 reads = 0;
    uint64 invalid = 0;
    uint64 backwards = 0;
};

void ReadOnceDuringPublication(AcquireReader& reader, uint64& last) noexcept {
    const TextContextSnapshot context = reader.service->Acquire();
    if (!context.IsValid() || context.Chain().Size() > 1) {
        ++reader.invalid;
    }

    if (context.Revision() < last) {
        ++reader.backwards;
    }

    last = context.Revision();
    ++reader.reads;
}

void ReadServiceDuringPublication(void* raw) noexcept {
    auto& reader = *static_cast<AcquireReader*>(raw);
    uint64 last = 0;
    ReadOnceDuringPublication(reader, last);
    platform::AtomicStore<platform::MemoryOrder::Release>(&reader.started, 1u);
    while (platform::AtomicLoad<platform::MemoryOrder::Acquire>(&reader.done) == 0) {
        ReadOnceDuringPublication(reader, last);
    }

    // 마지막 게시 뒤의 문맥도 한 번 본다.
    ReadOnceDuringPublication(reader, last);
}

TEST(TextService_AcquireDuringPublication) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    AcquireReader reader;
    reader.service = service.Get();
    platform::Thread thread;
    REQUIRE(thread.Start(&ReadServiceDuringPublication, &reader) ==
            platform::ThreadStatus::Success);
    while (platform::AtomicLoad<platform::MemoryOrder::Acquire>(&reader.started) == 0) {
    }

    constexpr usize Publications = 20;
    for (usize index = 0; index < Publications; ++index) {
        CHECK(service->SetCulture(index % 2 == 0 ? StringView("ko") : StringView("en")));
    }

    const uint64 lastRevision = service->Acquire().Revision();
    platform::AtomicStore<platform::MemoryOrder::Release>(&reader.done, 1u);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(reader.reads >= 2);
    CHECK(reader.invalid == 0);
    CHECK(reader.backwards == 0);
    // 읽는 쪽의 마지막 문맥은 마지막 게시다(게시가 끝난 뒤 읽었다).
    CHECK(service->Acquire().Revision() == lastRevision);
}

// 할당 실패: n번째 할당을 실패시키며 끝까지 성공할 때까지 늘린다. 실패는 언제나 OutOfMemory이고
// SetCulture가 실패하면 언어가 그대로다.
TEST(TextService_AllocationFailure) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    TextServiceDesc desc;
    desc.roots = Span<const StringView>(roots);
    constexpr uint64 MaxAttempts = 10000;
    bool succeeded = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !succeeded; ++attempt) {
        test::NFailAllocator failing(allocator);
        failing.FailOnAttempt(attempt);
        ScopedTextAllocatorOverride scope(failing);
        auto service = TextService::Create(desc);
        if (!service) {
            CHECK(service.Error() == ErrorCode::OutOfMemory);
            continue;
        }

        auto changed = service.Value()->SetCulture("ko");
        if (!changed) {
            CHECK(changed.Error() == ErrorCode::OutOfMemory);
            CHECK(service.Value()->Culture() == "en");
            CHECK(service.Value()->Acquire().Revision() == SourceTextContextRevision);
            continue;
        }

        // 주입한 회차까지 가지 않고 끝났어야 성공이다(주입한 실패를 삼킨 경로가 없다). 여기서는
        // 문구를 풀지 않는다(풀기의 할당이 주입 회차에 걸리면 도우미가 Fatal이다).
        CHECK(failing.Attempts() < attempt);
        succeeded = true;
        CHECK(service.Value()->Culture() == "ko");
        const TextContextSnapshot context = service.Value()->Acquire();
        REQUIRE(context.Chain().Size() == 1);
        CHECK(context.Chain()[0].Culture() == "ko");
        CHECK(context.Chain()[0].EntryCount() == 2);
    }

    CHECK(succeeded);
}

// 키 보기의 상태(7.8절 "키 보기 구현 규칙"): 미리보기 읽기가 확정 전 항목(accepted 없음·손으로
// 고쳐 기록과 다른 항목)을 catalog에 표시해 넣고, 상태는 지금 게시한 문맥(Acquire)으로 가른다.
// 사슬 앞 단계의 확정 번역이 뒤 단계의 확정 전을 가리고, 원문 언어·pseudo·다른 언어·엄격 읽기는
// 확정 전이 아니며, 파일을 고쳐 다시 고르면 바뀐다.
TEST(TextService_DescribesUnacceptedTexts) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Menu",
                         "    \"Menu.Open\": { source: \"Open\" },\n"
                         "    \"Menu.Save\": { source: \"Save\" },\n"
                         "    \"Menu.Close\": { source: \"Close\" },\n"
                         "    \"Menu.Find\": { source: \"Find\" },\n"
                         "    \"Menu.Edit\": { source: \"Edit\" },\n"
                         "    \"Menu.Print\": { source: \"Print\" },\n"
                         "    \"Menu.Quit\": { source: \"Quit\" },\n"));
    StringBuilder<2048> language(allocator);
    AppendAcceptedEntry(language, "Menu.Open", "열기", "Open");
    AppendAcceptedEntry(language, "Menu.Close", "닫기", "Close it");
    language.Append("    \"Menu.Save\": { text: \"저장\", translatedFrom: \"Save\" },\n");
    language.Append("    \"Menu.Edit\": { text: \"편집\", translatedFrom: \"Edit\" },\n");
    language.Append("    \"Menu.Quit\": { text: \"끝내기\", translatedFrom: \"Quit\" },\n");
    // 손으로 고친 낡은 항목이다(기록은 고치기 전 번역의 것 — 지금 원문으로 보인다).
    language
        .Append("    \"Menu.Print\": { text: \"인쇄하기\", translatedFrom: \"Print it\", "
                "state: \"translated\", accepted: \"")
        .Append(TextAcceptanceHash("인쇄").View())
        .Append("\" },\n");
    REQUIRE(WriteCatalog(folder, "Engine", "ko", "ko", "Menu", language.View()));
    StringBuilder<1024> region(allocator);
    region.Append("    \"Menu.Find\": { text: \"찾기\", translatedFrom: \"Find\" },\n");
    AppendAcceptedEntry(region, "Menu.Edit", "편집(지역)", "Edit");
    // ko는 확장형 ko-KR로 사슬을 고르므로(ko-KR 폴더가 ko 단독 확인을 가린다) 지역은 ko-KP다.
    REQUIRE(WriteCatalog(folder, "Engine", "ko-KP", "ko-KP", "Menu", region.View()));
    StringBuilder<1024> french(allocator);
    AppendAcceptedEntry(french, "Menu.Save", "Enregistrer", "Save");
    REQUIRE(WriteCatalog(folder, "Engine", "fr", "fr", "Menu", french.View()));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));

    auto stateIn = [](const TextContextProvider& provider, StringView key, StringView source) {
        auto part = Text::Localized(CodeKeyTextId(key), CodeTextSourceRevision(source), source);
        if (!part) {
            platform::Fatal("The key view test text could not be created");
        }

        auto described = DescribeTextKeyPart(part.Value(), provider.Acquire());
        if (!described) {
            platform::Fatal("The key view test text could not be described");
        }

        return described.Value();
    };
    auto state = [&service, &stateIn](StringView key, StringView source) {
        return stateIn(*service, key, source);
    };

    REQUIRE(service->SetCulture("ko"));
    CHECK(state("Menu.Open", "Open") == TextKeyState::Translated);
    CHECK(state("Menu.Save", "Save") == TextKeyState::Unaccepted);
    CHECK(state("Menu.Edit", "Edit") == TextKeyState::Unaccepted);
    CHECK(state("Menu.Quit", "Quit") == TextKeyState::Unaccepted);
    CHECK(state("Menu.Print", "Print") == TextKeyState::Unaccepted);
    CHECK(state("Menu.Close", "Close") == TextKeyState::Stale);
    CHECK(state("Menu.Find", "Find") == TextKeyState::Missing);

    // 사슬(ko-KP → ko): 두 단계의 확정 전이 다 보이고, 앞 단계의 확정 번역이 뒤 단계의 확정 전을
    // 가린다.
    REQUIRE(service->SetCulture("ko-KP"));
    CHECK(state("Menu.Find", "Find") == TextKeyState::Unaccepted);
    CHECK(state("Menu.Save", "Save") == TextKeyState::Unaccepted);
    CHECK(state("Menu.Edit", "Edit") == TextKeyState::Translated);
    CHECK(state("Menu.Open", "Open") == TextKeyState::Translated);

    // 다른 언어·원문 언어·pseudo는 확정 전이 아니다.
    REQUIRE(service->SetCulture("fr"));
    CHECK(state("Menu.Save", "Save") == TextKeyState::Translated);
    CHECK(state("Menu.Find", "Find") == TextKeyState::Missing);
    REQUIRE(service->SetCulture("en"));
    CHECK(state("Menu.Save", "Save") == TextKeyState::Source);
    if constexpr (!IsReleaseBuild) {
        REQUIRE(service->SetCulture("pseudo"));
        CHECK(state("Menu.Save", "Save") == TextKeyState::Pseudo);
    }

    // 확정하고 다시 고르면 translated다.
    StringBuilder<1024> accepted(allocator);
    AppendAcceptedEntry(accepted, "Menu.Open", "열기", "Open");
    AppendAcceptedEntry(accepted, "Menu.Save", "저장", "Save");
    REQUIRE(WriteCatalog(folder, "Engine", "ko", "ko", "Menu", accepted.View()));
    REQUIRE(service->SetCulture("ko"));
    CHECK(state("Menu.Save", "Save") == TextKeyState::Translated);
    CHECK(state("Menu.Edit", "Edit") == TextKeyState::Missing);

    // 엄격 읽기는 확정 전 항목을 넣지 않는다(ko-KP의 Find는 없는 번역이다).
    TextServiceDesc strictDesc;
    strictDesc.roots = Span<const StringView>(roots);
    strictDesc.mode = TextCatalogReadMode::Accepted;
    auto strict = TextService::Create(strictDesc);
    REQUIRE(strict);
    REQUIRE(strict.Value()->SetCulture("ko-KP"));
    CHECK(stateIn(*strict.Value(), "Menu.Find", "Find") == TextKeyState::Missing);
    CHECK(stateIn(*strict.Value(), "Menu.Edit", "Edit") == TextKeyState::Translated);
    CHECK(stateIn(*strict.Value(), "Menu.Save", "Save") == TextKeyState::Translated);
}

} // namespace text_service_tests_file
