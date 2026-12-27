#include "TextServiceTestSupport.h"
#include "../Private/TextCatalogSettings.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Config/CVar.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <TextCatalog/HostTextService.h>
#include <TextCatalog/StartupCulture.h>

using namespace rocks;
namespace catalog_reload_tests_file {

using namespace rocks::textcatalogtest;
using rocks::test::config::ConfigFixture;
using rocks::test::config::DevelopmentRules;

// 번역 파일 감시와 재게시 시험이다(Docs/Design/Localization 7.8절, 8.3절 "파일 감시와 재게시",
// LZ3e). 설정 따르기(8.3절 "설정 따르기", LZ3f2)도 여기서 본다.

constexpr StringView PreviousContentText = "the previous content of the file is used";
constexpr StringView InvalidJsonText = "invalid JSON5";
constexpr StringView WrongCultureText = "'culture' must name the folder culture";
constexpr const char* ReloadFailedTemplate =
    "The culture '{Culture}' could not be reloaded ({Error}); the previous text stays";
constexpr const char* RootMissingTemplate =
    "Localization root '{Root}' does not exist; it is not watched";
constexpr const char* DiagnosticErrorTemplate = "{File}:{Line}:{Column}: {Message}";
constexpr const char* SettingChangedTemplate = "The culture setting changed to '{Culture}'";
constexpr const char* SettingClearedTemplate = "The culture setting was cleared";
constexpr const char* FormatChangedTemplate = "The format culture setting changed to '{Culture}'";
constexpr const char* FormatClearedTemplate = "The format culture setting was cleared";
constexpr const char* FormatRejectedTemplate =
    "The format culture '{Culture}' from the setting cannot be used ({Error}); trying the next "
    "choice";
constexpr const char* CultureUnavailableTemplate =
    "The culture '{Culture}' from the {Source} is not available ({Error}); trying the next "
    "choice";
constexpr const char* CultureLoadFailedTemplate =
    "The culture '{Culture}' from the {Source} could not be loaded ({Error})";

// 언어 설정과 무관한 설정이다(Sync 변경 목록에 다른 변수만 있을 때 다시 고르지 않는지 본다).
constinit CVar<int32> ReloadUnrelatedSettingVar =
    cvar::Var("internationalization.reloadtestunrelated", 1)
        .Help("Test setting that is not the culture")
        .UserSetting();

// 이름으로 따르는 언어 설정이다(LZ5e5a1 — Strata 에디터 UI의 internationalization.editor_culture
// 자리). 게임 설정 internationalization.culture와 따로다.
constexpr StringView NamedCultureSettingName = "internationalization.reloadtestnamed";
constinit CVar<String> NamedCultureSettingVar = cvar::Var(NamedCultureSettingName, "")
                                                    .Help("Test culture setting followed by name")
                                                    .UserSetting();

// 문법이 깨진 ko 번역 파일이다(번역자가 저장 중 실수한 꼴 — 3행에서 끊김).
constexpr StringView BrokenKoreanFile = "{\n  format: 1,\n  culture: \"ko\",\n  texts: {\n";
constexpr StringView KoreanFilePath = "Engine/ko/Edit.json5";

// memory로 Engine 루트의 ko를 읽는다.
Result<TextCatalogReadResult> ReadWithMemory(const String& root,
                                             TextCatalogFileMemory& memory) noexcept {
    auto ko = CultureTag::Parse("ko");
    if (!ko) {
        platform::Fatal("The test culture tag is not valid");
    }

    const StringView roots[] = {root.View()};
    return ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                              ko.Value(), TextCatalogReadMode::Preview, &memory);
}

// Engine 루트의 ko 파일을 Copy·Paste 번역으로 다시 쓴다.
bool WriteKoreanTexts(const CatalogScratchDirectory& folder, StringView copy,
                      StringView paste) noexcept {
    SystemAllocator allocator;
    StringBuilder<1024> entries(allocator);
    AppendAcceptedEntry(entries, "Edit.Copy", copy, "Copy");
    AppendAcceptedEntry(entries, "Edit.Paste", paste, "Paste");
    return WriteCatalog(folder, "Engine", "ko", "ko", "Edit", entries.View());
}

// culture와 게임의 서식 언어 설정을 따르는 이름이다. OS 언어는 보지 않는다(시험 결과가 기계의 OS
// 언어에 따라 달라지지 않게).
TextCultureSettings FollowNames(StringView culture) noexcept {
    TextCultureSettings names;
    names.culture = culture;
    names.formatCulture = FormatCultureSettingName;
    return names;
}

// 재게시 알림과 파일 거부 알림을 센다.
struct ReloadWatch {
    explicit ReloadWatch(TextService& watched) noexcept : service(watched) {
        auto revision = service.OnTextRevisionChanged().TryAddLambda([this](uint64 value) noexcept {
            ++revisions;
            lastRevision = value;
        });
        auto rejection = service.OnFileRejected().TryAddLambda(
            [this](const TextCatalogDiagnostic& diagnostic) noexcept {
                ++rejected;
                lastLine = diagnostic.line;
                lastFileIsKorean = diagnostic.file.View().EndsWith("ko/Edit.json5",
                                                                   StringComparison::CaseSensitive);
            });
        if (!revision || !rejection) {
            platform::Fatal("The test reload listeners could not be added");
        }

        revisionHandle = revision.Value();
        rejectedHandle = rejection.Value();
    }

    ~ReloadWatch() noexcept {
        service.OnTextRevisionChanged().Remove(revisionHandle);
        service.OnFileRejected().Remove(rejectedHandle);
    }

    TextService& service;
    DelegateHandle revisionHandle;
    DelegateHandle rejectedHandle;
    uint32 revisions = 0;
    uint64 lastRevision = 0;
    uint32 rejected = 0;
    uint32 lastLine = 0;
    bool lastFileIsKorean = false;
};

// 파일 거부(문법·파일 머리)는 기억한 이전 내용으로 읽고, 기억이 없으면 그 파일의 항목이 없다.
TEST(CatalogMemory_KeepsPreviousOnRejectedFile) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    TextCatalogFileMemory memory;
    auto first = ReadWithMemory(root, memory);
    REQUIRE(first);
    CHECK(first.Value().catalog.EntryCount() == 2);
    CHECK(memory.Size() == 2);

    REQUIRE(folder.Write(KoreanFilePath, BrokenKoreanFile));
    auto kept = ReadWithMemory(root, memory);
    REQUIRE(kept);
    CHECK(kept.Value().catalog.EntryCount() == 2);
    CHECK(ShowText(kept.Value().catalog, "Edit.Copy", "Copy").value.View() == "복사");
    const TextCatalogDiagnostic* broken = FindDiagnostic(kept.Value(), InvalidJsonText);
    REQUIRE(broken != nullptr);
    CHECK(broken->severity == TextCatalogSeverity::Error);
    CHECK(broken->fileRejected);
    CHECK(broken->usedPreviousContent);
    CHECK(broken->line > 0);
    const TextCatalogDiagnostic* previous = FindDiagnostic(kept.Value(), PreviousContentText);
    REQUIRE(previous != nullptr);
    CHECK(previous->severity == TextCatalogSeverity::Warning);
    CHECK(!previous->fileRejected);

    // 기억 없이 읽으면(도구·쿠킹) 그 파일의 항목이 없고 이전 내용 진단도 없다.
    auto bare = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Preview);
    REQUIRE(bare);
    CHECK(bare.Value().catalog.EntryCount() == 0);
    REQUIRE(FindDiagnostic(bare.Value(), InvalidJsonText) != nullptr);
    CHECK(FindDiagnostic(bare.Value(), InvalidJsonText)->fileRejected);
    CHECK(!FindDiagnostic(bare.Value(), InvalidJsonText)->usedPreviousContent);
    CHECK(FindDiagnostic(bare.Value(), PreviousContentText) == nullptr);

    // 파일 머리 거부(culture가 폴더와 다름)도 이전 내용이다.
    SystemAllocator allocator;
    StringBuilder<1024> entries(allocator);
    AppendAcceptedEntry(entries, "Edit.Copy", "コピー", "Copy");
    StringBuilder<2048> wrongCulture(allocator);
    AppendCatalogFile(wrongCulture, "ja", "Edit", entries.View());
    REQUIRE(folder.Write(KoreanFilePath, wrongCulture.View()));
    auto header = ReadWithMemory(root, memory);
    REQUIRE(header);
    CHECK(ShowText(header.Value().catalog, "Edit.Paste", "Paste").value.View() == "붙여넣기");
    REQUIRE(FindDiagnostic(header.Value(), WrongCultureText) != nullptr);
    CHECK(FindDiagnostic(header.Value(), WrongCultureText)->fileRejected);
    CHECK(CountDiagnostics(header.Value(), TextCatalogSeverity::Warning, PreviousContentText) == 1);
}

// 받은 파일은 기억을 새 내용으로 바꾼다. 항목 검사 실패는 그 항목만 원문이고 파일은 받는다.
TEST(CatalogMemory_UpdatesOnAcceptedFile) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String root = CatalogRootPath(folder, "Engine");
    TextCatalogFileMemory memory;
    REQUIRE(ReadWithMemory(root, memory));

    REQUIRE(WriteKoreanTexts(folder, "복사하기", "붙여넣기"));
    auto fixed = ReadWithMemory(root, memory);
    REQUIRE(fixed);
    CHECK(ShowText(fixed.Value().catalog, "Edit.Copy", "Copy").value.View() == "복사하기");
    CHECK(FindDiagnostic(fixed.Value(), PreviousContentText) == nullptr);

    REQUIRE(folder.Write(KoreanFilePath, BrokenKoreanFile));
    auto kept = ReadWithMemory(root, memory);
    REQUIRE(kept);
    CHECK(ShowText(kept.Value().catalog, "Edit.Copy", "Copy").value.View() == "복사하기");

    // 원문에 없는 인자를 쓴 번역은 그 항목만 거부한다(원문이 보인다). 파일은 받았으므로 다음 파일
    // 거부는 이 내용을 쓴다.
    REQUIRE(WriteKoreanTexts(folder, "{Count} 복사", "붙이기"));
    auto item = ReadWithMemory(root, memory);
    REQUIRE(item);
    CHECK(ShowText(item.Value().catalog, "Edit.Copy", "Copy").value.View() == "Copy");
    CHECK(ShowText(item.Value().catalog, "Edit.Paste", "Paste").value.View() == "붙이기");
    CHECK(item.Value().errorCount >= 1);
    CHECK(FindDiagnostic(item.Value(), PreviousContentText) == nullptr);
    for (const TextCatalogDiagnostic& diagnostic : item.Value().diagnostics) {
        CHECK(!diagnostic.fileRejected);
    }

    REQUIRE(folder.Write(KoreanFilePath, BrokenKoreanFile));
    auto afterItem = ReadWithMemory(root, memory);
    REQUIRE(afterItem);
    CHECK(ShowText(afterItem.Value().catalog, "Edit.Copy", "Copy").value.View() == "Copy");
    CHECK(ShowText(afterItem.Value().catalog, "Edit.Paste", "Paste").value.View() == "붙이기");
}

// 처음부터 거부된 파일은 기억이 없어 항목이 없다. 원문 언어 파일도 이전 내용을 쓴다.
TEST(CatalogMemory_FirstReadAndSourceFiles) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    REQUIRE(folder.Write(KoreanFilePath, BrokenKoreanFile));
    const String root = CatalogRootPath(folder, "Engine");
    TextCatalogFileMemory memory;
    auto first = ReadWithMemory(root, memory);
    REQUIRE(first);
    CHECK(first.Value().catalog.EntryCount() == 0);
    CHECK(FindDiagnostic(first.Value(), PreviousContentText) == nullptr);
    CHECK(memory.Size() == 1);

    String koreanPath(TextAllocator());
    REQUIRE(koreanPath.TryAssign(root.View()));
    REQUIRE(koreanPath.TryAppend("/ko/Edit.json5"));
    CHECK(!memory.Contains(koreanPath.View()));

    REQUIRE(WriteKoreanTexts(folder, "복사", "붙여넣기"));
    REQUIRE(ReadWithMemory(root, memory));
    CHECK(memory.Contains(koreanPath.View()));

    // 원문 언어 파일이 깨지면 이전 원문으로 키를 맞춘다(기억이 없으면 언어 항목이 모르는 키다).
    REQUIRE(folder.Write("Engine/en/Edit.json5", "{ format: 1, culture: \"en\""));
    auto source = ReadWithMemory(root, memory);
    REQUIRE(source);
    CHECK(source.Value().catalog.EntryCount() == 2);
    CHECK(CountDiagnostics(source.Value(), TextCatalogSeverity::Warning, PreviousContentText) == 1);

    TextCatalogFileMemory fresh;
    auto unknown = ReadWithMemory(root, fresh);
    REQUIRE(unknown);
    CHECK(unknown.Value().catalog.EntryCount() == 0);
}

// 지금 언어·원문 언어의 번역 파일과 언어 폴더만 재게시를 부른다.
TEST(TextServiceWatch_RelevantChanges) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    REQUIRE(service->SetCulture("ko"));
    ReloadWatch watch(*service);

    auto idle = service->ReloadChangedFiles();
    REQUIRE(idle);
    CHECK(!idle.Value());

    using Kind = platform::DirectoryChangeKind;
    const platform::DirectoryChange unrelated[] = {
        MakeChange(Kind::Modified, "ja/Edit.json5"),
        MakeChange(Kind::Modified, "ko/Old/Edit.json5"),
        MakeChange(Kind::Modified, "ko/Edit.json5.bak"),
        MakeChange(Kind::Modified, "ko/Assets/Old/Edit.json5"),
        MakeChange(Kind::Modified, "ko/Assets/Edit.txt"),
        MakeChange(Kind::Modified, "ja/Assets/Edit.json5"),
        MakeChange(Kind::Modified, "ko/Meta/Old/Edit.json5"),
        MakeChange(Kind::Modified, "ko/Meta/Edit.txt"),
        MakeChange(Kind::Modified, "ko/Metadata/Edit.json5"),
        MakeChange(Kind::Modified, "ja/Meta/Edit.json5"),
        MakeChange(Kind::Added, "ja/Meta"),
        MakeChange(Kind::Added, "ja"),
        MakeChange(Kind::Added, "kor"),
        MakeChange(Kind::Renamed, "ja/A.json5", "ja/B.json5"),
    };
    for (const platform::DirectoryChange& change : unrelated) {
        service->NoteFileChange(change);
        auto reloaded = service->ReloadChangedFiles();
        REQUIRE(reloaded);
        CHECK(!reloaded.Value());
    }

    CHECK(watch.revisions == 0);

    const platform::DirectoryChange related[] = {
        MakeChange(Kind::Modified, "ko/Edit.json5"),
        MakeChange(Kind::Added, "en/Menu.json5"),
        MakeChange(Kind::Removed, "KO/Edit.json5"),
        MakeChange(Kind::Added, "ko-KR"),
        MakeChange(Kind::Renamed, "ja/Edit.json5", "ko/Edit.json5"),
        MakeChange(Kind::Renamed, "ko/Edit.json5", "ja/Edit.json5"),
        MakeChange(Kind::Renamed, "ko-KR", "Draft"),
        MakeChange(Kind::Modified, "ko-KP/Edit.json5"),
        // Meta 하위 폴더 자체와 그 바로 아래 번역 파일(LZ5a2b — 폴더 이름은 대소문자 무시).
        MakeChange(Kind::Modified, "ko/Meta/Engine.json5"),
        MakeChange(Kind::Added, "en/meta/Engine.json5"),
        MakeChange(Kind::Removed, "ko/Meta"),
        // Assets 하위 폴더 자체와 그 바로 아래 번역 파일(LZ5c3b1 — 대소문자 무시).
        MakeChange(Kind::Modified, "ko/Assets/UI.json5"),
        MakeChange(Kind::Added, "en/assets/_Root.json5"),
        MakeChange(Kind::Removed, "ko/Assets"),
        MakeChange(Kind::Overflow, ""),
        MakeChange(Kind::RootRemoved, ""),
    };
    uint32 expected = 0;
    for (const platform::DirectoryChange& change : related) {
        const uint64 before = service->Acquire().Revision();
        service->NoteFileChange(change);
        auto reloaded = service->ReloadChangedFiles();
        REQUIRE(reloaded);
        CHECK(reloaded.Value());
        ++expected;
        CHECK(watch.revisions == expected);
        CHECK(service->Acquire().Revision() != before);
        CHECK(watch.lastRevision == service->Acquire().Revision());
    }

    // 바뀐 번역이 재게시 뒤 보인다. 대기 표시는 한 번 쓰면 지워진다.
    REQUIRE(WriteKoreanTexts(folder, "복사됨", "붙여넣기"));
    service->NoteFileChange(MakeChange(Kind::Modified, "ko/Edit.json5"));
    REQUIRE(service->ReloadChangedFiles());
    CHECK(ShowWith(service->Acquire(), "Edit.Copy", "Copy").View() == "복사됨");
    auto again = service->ReloadChangedFiles();
    REQUIRE(again);
    CHECK(!again.Value());

    // 원문 언어 서비스는 en 폴더만 본다.
    UniquePtr<TextService> source = MakeService(Span<const StringView>(roots));
    source->NoteFileChange(MakeChange(Kind::Modified, "ko/Edit.json5"));
    auto ignored = source->ReloadChangedFiles();
    REQUIRE(ignored);
    CHECK(!ignored.Value());
    source->NoteFileChange(MakeChange(Kind::Modified, "en/Edit.json5"));
    auto sourceReloaded = source->ReloadChangedFiles();
    REQUIRE(sourceReloaded);
    CHECK(sourceReloaded.Value());
}

// 사슬의 다른 언어 부모(nb → no) 폴더도 관련이다.
TEST(TextServiceWatch_ParentLanguageFolder) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    SystemAllocator allocator;
    StringBuilder<1024> entries(allocator);
    AppendAcceptedEntry(entries, "Edit.Copy", "Kopier", "Copy");
    REQUIRE(WriteCatalog(folder, "Engine", "no", "no", "Edit", entries.View()));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    REQUIRE(service->SetCulture("nb"));
    CHECK(ShowWith(service->Acquire(), "Edit.Copy", "Copy").View() == "Kopier");

    service->NoteFileChange(MakeChange(platform::DirectoryChangeKind::Modified, "da/Edit.json5"));
    auto unrelated = service->ReloadChangedFiles();
    REQUIRE(unrelated);
    CHECK(!unrelated.Value());
    service->NoteFileChange(MakeChange(platform::DirectoryChangeKind::Modified, "no/Edit.json5"));
    auto parent = service->ReloadChangedFiles();
    REQUIRE(parent);
    CHECK(parent.Value());
}

// 두 단계 사슬(ko-KR·ko)은 원문 파일을 단계마다 읽지만 같은 거부는 로그·알림 한 번이다. 처음
// 읽기의 거부는 FileRejections로 본다.
TEST(TextServiceWatch_RejectionsOncePerPublish) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    SystemAllocator allocator;
    StringBuilder<1024> entries(allocator);
    AppendAcceptedEntry(entries, "Edit.Copy", "복사(한국)", "Copy");
    REQUIRE(WriteCatalog(folder, "Engine", "ko-KR", "ko-KR", "Edit", entries.View()));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    REQUIRE(service->SetCulture("ko-KR"));
    CHECK(service->Acquire().Chain().Size() == 2);
    CHECK(service->FileRejections().IsEmpty());
    ReloadWatch watch(*service);
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);

    REQUIRE(folder.Write("Engine/en/Edit.json5", "{ format: 1, culture: \"en\""));
    service->NoteFileChange(MakeChange(platform::DirectoryChangeKind::Modified, "en/Edit.json5"));
    auto reloaded = service->ReloadChangedFiles();
    REQUIRE(reloaded);
    CHECK(reloaded.Value());
    CHECK(watch.rejected == 1);
    CHECK(logs.Count(LogLevel::Error, DiagnosticErrorTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, DiagnosticErrorTemplate) == 1);
    CHECK(service->FileRejections().Size() == 1);
    CHECK(ShowWith(service->Acquire(), "Edit.Copy", "Copy").View() == "복사(한국)");
    CHECK(ShowWith(service->Acquire(), "Edit.Paste", "Paste").View() == "붙여넣기");

    // 처음부터 깨진 파일은 리스너를 달기 전이어도 FileRejections에 남는다.
    REQUIRE(folder.Write(KoreanFilePath, BrokenKoreanFile));
    UniquePtr<TextService> fresh = MakeService(Span<const StringView>(roots));
    REQUIRE(fresh->SetCulture("ko"));
    REQUIRE(fresh->FileRejections().Size() == 2);
    for (const TextCatalogDiagnostic& rejection : fresh->FileRejections()) {
        CHECK(rejection.fileRejected);
        // 처음 읽기는 기억이 없어 원문이 보인다.
        CHECK(!rejection.usedPreviousContent);
        CHECK(rejection.line > 0);
    }
}

// 깨진 파일의 재게시는 이전 번역을 유지하고 Error·OnFileRejected(파일·행)를 낸다.
TEST(TextServiceWatch_BrokenFileKeepsText) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    REQUIRE(service->SetCulture("ko"));
    ReloadWatch watch(*service);
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);

    REQUIRE(folder.Write(KoreanFilePath, BrokenKoreanFile));
    service->NoteFileChange(MakeChange(platform::DirectoryChangeKind::Modified, "ko/Edit.json5"));
    auto reloaded = service->ReloadChangedFiles();
    REQUIRE(reloaded);
    CHECK(reloaded.Value());
    CHECK(ShowWith(service->Acquire(), "Edit.Copy", "Copy").View() == "복사");
    CHECK(watch.rejected == 1);
    CHECK(watch.lastFileIsKorean);
    CHECK(watch.lastLine > 0);
    CHECK(logs.Count(LogLevel::Error, DiagnosticErrorTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, DiagnosticErrorTemplate) == 1);

    // 고치면 새 번역이 보이고 거부 알림은 더 없다.
    REQUIRE(WriteKoreanTexts(folder, "복사됨", "붙여넣기"));
    service->NoteFileChange(MakeChange(platform::DirectoryChangeKind::Modified, "ko/Edit.json5"));
    REQUIRE(service->ReloadChangedFiles());
    CHECK(ShowWith(service->Acquire(), "Edit.Copy", "Copy").View() == "복사됨");
    CHECK(watch.rejected == 1);
}

// 재게시가 실패하면(같은 키 다른 원문) 지금 문맥이 그대로이고 Error 하나, 대기 표시는 지워진다.
TEST(TextServiceWatch_ReloadFailureKeepsContext) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    REQUIRE(service->SetCulture("ko"));
    const uint64 before = service->Acquire().Revision();
    ReloadWatch watch(*service);
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);

    REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Clash",
                         "    \"Edit.Copy\": { source: \"Duplicate\" },\n"));
    service->NoteFileChange(MakeChange(platform::DirectoryChangeKind::Added, "en/Clash.json5"));
    auto failed = service->ReloadChangedFiles();
    CHECK(!failed && failed.Error() == ErrorCode::AlreadyExists);
    CHECK(logs.Count(LogLevel::Error, ReloadFailedTemplate) == 1);
    CHECK(service->Acquire().Revision() == before);
    CHECK(service->Culture() == "ko");
    CHECK(ShowWith(service->Acquire(), "Edit.Copy", "Copy").View() == "복사");
    CHECK(watch.revisions == 0);

    auto idle = service->ReloadChangedFiles();
    REQUIRE(idle);
    CHECK(!idle.Value());
}

// 설정 sync 지점에서 재게시하고, 서비스가 사라진 뒤의 Sync는 안전하다.
TEST(TextServiceWatch_ConfigSync) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    REQUIRE(service->SetCulture("ko"));
    REQUIRE(service->ReloadAtConfigSync(settings));
    auto twice = service->ReloadAtConfigSync(settings);
    CHECK(!twice && twice.Error() == ErrorCode::AlreadyExists);

    {
        ReloadWatch watch(*service);
        REQUIRE(WriteKoreanTexts(folder, "복사됨", "붙여넣기"));
        service->NoteFileChange(
            MakeChange(platform::DirectoryChangeKind::Modified, "ko/Edit.json5"));
        REQUIRE(settings.Sync());
        CHECK(watch.revisions == 1);
        CHECK(ShowWith(service->Acquire(), "Edit.Copy", "Copy").View() == "복사됨");
        REQUIRE(settings.Sync());
        CHECK(watch.revisions == 1);
    }

    service.Reset();
    CHECK(settings.Sync());
}

// 호스트 시작에 설정 문맥을 주면 감시와 sync hook이 걸려 Sync에서 재게시한다.
TEST(TextServiceWatch_HostConfigWiring) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    SystemAllocator allocator;
    StringBuilder<1024> entries(allocator);
    AppendAcceptedEntry(entries, "Edit.Copy", "복사", "Copy");
    REQUIRE(WriteCatalog(folder, "Engine/Content/Localization", "en", "en", "Edit",
                         "    \"Edit.Copy\": { source: \"Copy\" },\n"));
    REQUIRE(
        WriteCatalog(folder, "Engine/Content/Localization", "ko", "ko", "Edit", entries.View()));
    const String engine = CatalogRootPath(folder, "Engine");
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(textcatalog::RegisterTextCatalogSettings(settings));
    // 처음 값은 따르는 설정에서 읽는다(desc.setting은 비운다 — LZ5e5a1).
    REQUIRE(
        settings.AddAssignment(config::ConfigLayer::Console, "korean", CultureSettingName, "ko"));
    REQUIRE(settings.Sync());
    HostTextServiceDesc desc;
    // 번역 파일을 읽는 규칙이다(출시 빌드 시험에서도).
    desc.release = false;
    desc.engineDir = engine.View();
    desc.cultureSettingName = CultureSettingName;
    desc.formatCultureSettingName = FormatCultureSettingName;
    desc.useOsLanguages = false;
    desc.config = &settings;
    auto started = StartHostTextService(desc);
    REQUIRE(started);
    TextService& service = *started.Value();
    CHECK(ShowWith(service.Acquire(), "Edit.Copy", "Copy").View() == "복사");
    // 설정 따르기는 출시 빌드에서도 걸려 있다.
    CHECK(service.FollowCultureSettings(settings, FollowNames(CultureSettingName)).Error() ==
          ErrorCode::AlreadyExists);
    if (IsReleaseBuild) {
        return;
    }

    // 이미 걸려 있다.
    CHECK(service.ReloadAtConfigSync(settings).Error() == ErrorCode::AlreadyExists);
    CHECK(service.StartWatching().Error() == ErrorCode::AlreadyExists);
    StringBuilder<1024> changed(allocator);
    AppendAcceptedEntry(changed, "Edit.Copy", "복사됨", "Copy");
    REQUIRE(
        WriteCatalog(folder, "Engine/Content/Localization", "ko", "ko", "Edit", changed.View()));
    service.NoteFileChange(MakeChange(platform::DirectoryChangeKind::Modified, "ko/Edit.json5"));
    REQUIRE(settings.Sync());
    CHECK(ShowWith(service.Acquire(), "Edit.Copy", "Copy").View() == "복사됨");
}

// 게임 미리보기 역할(8.4절 LZ3f3)은 엔진·프로젝트 루트를 읽고 원문 언어로 시작한다. 명령줄·설정
// 언어를 고르지 않고 설정 internationalization.culture도 따르지 않는다(설정 Sync 뒤에도 원문).
// 감시는 UI 역할과 같이 걸린다(개발 빌드).
TEST(TextServiceWatch_GamePreviewRole) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    SystemAllocator allocator;
    StringBuilder<1024> engineEntries(allocator);
    AppendAcceptedEntry(engineEntries, "Edit.Copy", "복사", "Copy");
    StringBuilder<1024> projectEntries(allocator);
    AppendAcceptedEntry(projectEntries, "Game.Start", "시작", "Start");
    REQUIRE(WriteCatalog(folder, "Engine/Content/Localization", "en", "en", "Edit",
                         "    \"Edit.Copy\": { source: \"Copy\" },\n"));
    REQUIRE(WriteCatalog(folder, "Engine/Content/Localization", "ko", "ko", "Edit",
                         engineEntries.View()));
    REQUIRE(WriteCatalog(folder, "Project/Content/Localization", "en", "en", "Game",
                         "    \"Game.Start\": { source: \"Start\" },\n"));
    REQUIRE(WriteCatalog(folder, "Project/Content/Localization", "ko", "ko", "Game",
                         projectEntries.View()));
    const String engine = CatalogRootPath(folder, "Engine");
    const String project = CatalogRootPath(folder, "Project");
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(textcatalog::RegisterTextCatalogSettings(settings));
    REQUIRE(settings.Sync());
    const StringView arguments[] = {"--culture=ko"};
    HostTextServiceDesc desc;
    // 번역 파일을 읽는 규칙이다(출시 빌드 시험에서도).
    desc.release = false;
    desc.role = HostTextServiceRole::GamePreview;
    desc.engineDir = engine.View();
    desc.projectDir = project.View();
    desc.arguments = Span<const StringView>(arguments);
    desc.setting = "ko";
    desc.useOsLanguages = false;
    desc.config = &settings;
    auto started = StartHostTextService(desc);
    REQUIRE(started);
    TextService& service = *started.Value();
    CHECK(service.Culture() == "en");
    CHECK(ShowWith(service.Acquire(), "Game.Start", "Start").View() == "Start");

    // 설정을 바꿔도 따르지 않는다(따르기가 걸려 있지 않아 지금 걸 수 있다).
    REQUIRE(
        settings.AddAssignment(config::ConfigLayer::Console, "korean", CultureSettingName, "ko"));
    REQUIRE(settings.Sync());
    CHECK(service.Culture() == "en");
    CHECK(service.FollowCultureSettings(settings, FollowNames(CultureSettingName)));

    // 언어는 셸이 고른다. 프로젝트와 엔진 번역이 함께 보인다.
    REQUIRE(service.SetCulture("ko"));
    CHECK(ShowWith(service.Acquire(), "Game.Start", "Start").View() == "시작");
    CHECK(ShowWith(service.Acquire(), "Edit.Copy", "Copy").View() == "복사");
    if (IsReleaseBuild) {
        return;
    }

    CHECK(service.ReloadAtConfigSync(settings).Error() == ErrorCode::AlreadyExists);
    CHECK(service.StartWatching().Error() == ErrorCode::AlreadyExists);
}

// 설정 internationalization.culture가 Sync에서 바뀌면 같은 고르기 규칙으로 다시 고른다(LZ3f2):
// 빈 Sync와 다른 설정만 바뀐 Sync는 게시 없음, ko로 바꾸면 ko, 고르기 실패(catalog 같은 키 다른
// 원문)는 Error 뒤 지금 언어 유지, 없는 언어 fr은 Warning 뒤 원문, 대입을 빼면(빈 값) 비웠다는 Info
// 뒤 원문. 두 번 걸면 AlreadyExists, 서비스가 사라진 뒤 Sync는 안전하다.
TEST(TextServiceSetting_FollowsTheCultureSetting) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(textcatalog::RegisterTextCatalogSettings(settings));
    REQUIRE(settings.Register(ReloadUnrelatedSettingVar));
    REQUIRE(settings.Sync());
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    REQUIRE(service->FollowCultureSettings(settings, FollowNames(CultureSettingName)));
    CHECK(service->FollowCultureSettings(settings, FollowNames(CultureSettingName)).Error() ==
          ErrorCode::AlreadyExists);
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);

    {
        ReloadWatch watch(*service);
        // 바뀐 것이 없는 Sync와 다른 설정만 바뀐 Sync는 다시 고르지 않는다.
        REQUIRE(settings.Sync());
        REQUIRE(settings.AddAssignment(config::ConfigLayer::Console, "unrelated",
                                       "internationalization.reloadtestunrelated", "2"));
        REQUIRE(settings.Sync());
        CHECK(watch.revisions == 0);
        CHECK(service->Culture() == "en");
        CHECK(logs.Count(LogLevel::Info, SettingChangedTemplate) == 0);

        REQUIRE(settings.AddAssignment(config::ConfigLayer::Console, "korean", CultureSettingName,
                                       "ko"));
        REQUIRE(settings.Sync());
        CHECK(watch.revisions == 1);
        CHECK(service->Culture() == "ko");
        CHECK(ShowWith(service->Acquire(), "Edit.Copy", "Copy").View() == "복사");
        CHECK(logs.Count(LogLevel::Info, SettingChangedTemplate) == 1);

        // 고르기 실패(같은 키 다른 원문 — catalog 문제)는 Error 뒤 지금 언어 그대로다.
        const uint64 before = service->Acquire().Revision();
        REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Clash",
                             "    \"Edit.Copy\": { source: \"Duplicate\" },\n"));
        REQUIRE(settings.Unset(config::ConfigLayer::Console, "korean"));
        REQUIRE(settings.AddAssignment(config::ConfigLayer::Console, "regional", CultureSettingName,
                                       "ko-KR"));
        REQUIRE(settings.Sync());
        CHECK(logs.Count(LogLevel::Info, SettingChangedTemplate) == 2);
        CHECK(logs.Count(LogLevel::Error, CultureLoadFailedTemplate) == 1);
        CHECK(watch.revisions == 1);
        CHECK(service->Acquire().Revision() == before);
        CHECK(service->Culture() == "ko");
        REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Clash",
                             "    \"Edit.Copy\": { source: \"Copy\" },\n"));

        // 없는 언어는 Warning 뒤 다음(OS를 쓰지 않으므로 원문)이다.
        REQUIRE(settings.Unset(config::ConfigLayer::Console, "regional"));
        REQUIRE(settings.AddAssignment(config::ConfigLayer::Console, "french", CultureSettingName,
                                       "fr"));
        REQUIRE(settings.Sync());
        CHECK(logs.Count(LogLevel::Warning, CultureUnavailableTemplate) == 1);
        CHECK(watch.revisions == 2);
        CHECK(service->Culture() == "en");
        CHECK(logs.Count(LogLevel::Info, SettingChangedTemplate) == 3);

        // 대입을 빼면 빈 값(없음)이라 원문이다.
        REQUIRE(settings.Unset(config::ConfigLayer::Console, "french"));
        REQUIRE(settings.Sync());
        CHECK(logs.Count(LogLevel::Info, SettingClearedTemplate) == 1);
        CHECK(logs.Count(LogLevel::Info, SettingChangedTemplate) == 3);
        CHECK(watch.revisions == 3);
        CHECK(service->Culture() == "en");
    }

    service.Reset();
    REQUIRE(
        settings.AddAssignment(config::ConfigLayer::Console, "later", CultureSettingName, "ko"));
    CHECK(settings.Sync());
}

// 이름으로 따르기(8.4절 LZ5e5a1): 따르는 이름의 값이 바뀌면 다시 고르고, 게임 설정
// internationalization.culture가 바뀌어도 그대로다(값 비교 — 바뀐 Sync지만 따르는 값은 같다). 이름
// 오류는 FollowCultureSettings와 ReadCultureSetting(config, name)이 같다.
TEST(TextServiceSetting_FollowsANamedSetting) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(textcatalog::RegisterTextCatalogSettings(settings));
    REQUIRE(settings.Register(NamedCultureSettingVar, ReloadUnrelatedSettingVar));
    REQUIRE(settings.Sync());
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));

    // 이름 오류다. 실패한 걸기는 다음 걸기를 막지 않는다.
    struct NameCase {
        StringView name;
        ErrorCode expected;
    };

    const NameCase wrongNames[] = {
        {"", ErrorCode::InvalidArgument},
        {"internationalization.missing", ErrorCode::NotFound},
        {"internationalization.reloadtestunrelated", ErrorCode::TypeMismatch}};
    for (const NameCase& wrong : wrongNames) {
        CHECK(service->FollowCultureSettings(settings, FollowNames(wrong.name)).Error() ==
              wrong.expected);
        TextCultureSettings names = FollowNames(CultureSettingName);
        names.formatCulture = wrong.name;
        CHECK(service->FollowCultureSettings(settings, names).Error() == wrong.expected);
    }

    CHECK(ReadCultureSetting(settings, "").Error() == ErrorCode::InvalidArgument);
    CHECK(ReadCultureSetting(settings, "internationalization.missing").Error() ==
          ErrorCode::NotFound);
    CHECK(ReadCultureSetting(settings, "internationalization.reloadtestunrelated").Error() ==
          ErrorCode::TypeMismatch);
    auto empty = ReadCultureSetting(settings, NamedCultureSettingName);
    REQUIRE(empty);
    CHECK(empty.Value().IsEmpty());

    REQUIRE(service->FollowCultureSettings(settings, FollowNames(NamedCultureSettingName)));
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    ReloadWatch watch(*service);

    // 게임 설정만 바뀐 Sync는 따르는 값이 그대로라 다시 고르지 않는다.
    REQUIRE(settings.AddAssignment(config::ConfigLayer::Console, "game", CultureSettingName, "ko"));
    REQUIRE(settings.Sync());
    CHECK(watch.revisions == 0);
    CHECK(service->Culture() == "en");
    CHECK(logs.Count(LogLevel::Info, SettingChangedTemplate) == 0);

    REQUIRE(settings.AddAssignment(config::ConfigLayer::Console, "editor", NamedCultureSettingName,
                                   "ko"));
    REQUIRE(settings.Sync());
    CHECK(watch.revisions == 1);
    CHECK(service->Culture() == "ko");
    CHECK(logs.Count(LogLevel::Info, SettingChangedTemplate) == 1);
    auto korean = ReadCultureSetting(settings, NamedCultureSettingName);
    REQUIRE(korean);
    CHECK(korean.Value() == "ko");

    // 따르는 값이 그대로인 Sync(다른 변수만 바뀜)도 그대로다.
    REQUIRE(settings.AddAssignment(config::ConfigLayer::Console, "unrelated",
                                   "internationalization.reloadtestunrelated", "3"));
    REQUIRE(settings.Sync());
    CHECK(watch.revisions == 1);
    CHECK(logs.Count(LogLevel::Info, SettingChangedTemplate) == 1);

    // 비우면 원문이다(게임 설정 ko는 보지 않는다).
    REQUIRE(settings.Unset(config::ConfigLayer::Console, "editor"));
    REQUIRE(settings.Sync());
    CHECK(logs.Count(LogLevel::Info, SettingClearedTemplate) == 1);
    CHECK(watch.revisions == 2);
    CHECK(service->Culture() == "en");
}

// 서식 언어 설정(8.8절 LZ10c): 서식만 바뀌면 직접 고른 화면 언어를 되돌리지 않고 표기만 바꾼다.
// 비우면 화면 언어를 따르고, 쓸 수 없는 값은 Warning 뒤 비운 것과 같다. 두 설정이 함께 바뀌어도
// 게시는 한 번이고, 화면 언어만 바뀌면 이미 고른 서식 언어를 지킨다.
TEST(TextServiceSetting_FollowsTheFormatSetting) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(textcatalog::RegisterTextCatalogSettings(settings));
    REQUIRE(settings.Register(ReloadUnrelatedSettingVar));
    REQUIRE(settings.Sync());
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    REQUIRE(service->FollowCultureSettings(settings, FollowNames(CultureSettingName)));
    REQUIRE(service->SetCulture("ko"));
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    ReloadWatch watch(*service);

    const auto assign = [&settings](StringView source, StringView name, StringView value) noexcept {
        return settings.AddAssignment(config::ConfigLayer::Console, source, name, value).IsOk();
    };
    REQUIRE(assign("german", FormatCultureSettingName, "de"));
    REQUIRE(settings.Sync());
    CHECK(watch.revisions == 1);
    CHECK(service->Culture() == "ko");
    CHECK(service->FormatCulture() == "de");
    CHECK(ShowWith(service->Acquire(), "Edit.Copy", "Copy").View() == "복사");
    CHECK(logs.Count(LogLevel::Info, FormatChangedTemplate) == 1);
    CHECK(logs.Count(LogLevel::Info, SettingChangedTemplate) == 0);

    // 비우면 화면 언어를 따른다.
    REQUIRE(settings.Unset(config::ConfigLayer::Console, "german"));
    REQUIRE(settings.Sync());
    CHECK(watch.revisions == 2);
    CHECK(service->Culture() == "ko");
    CHECK(service->FormatCulture() == "ko");
    CHECK(logs.Count(LogLevel::Info, FormatClearedTemplate) == 1);

    // 쓸 수 없는 값은 Warning 뒤 비운 것과 같다(표기가 그대로라 게시도 없다).
    REQUIRE(assign("unknown", FormatCultureSettingName, "xx"));
    REQUIRE(settings.Sync());
    CHECK(logs.Count(LogLevel::Warning, FormatRejectedTemplate) == 1);
    CHECK(watch.revisions == 2);
    CHECK(service->FormatCulture() == "ko");

    // 둘이 함께 바뀌면 한 번만 게시한다.
    REQUIRE(settings.Unset(config::ConfigLayer::Console, "unknown"));
    REQUIRE(assign("french", FormatCultureSettingName, "fr"));
    REQUIRE(assign("english", CultureSettingName, "en"));
    REQUIRE(settings.Sync());
    CHECK(watch.revisions == 3);
    CHECK(service->Culture() == "en");
    CHECK(service->FormatCulture() == "fr");

    // 화면 언어만 바뀌면 직접 고른 서식 언어도 지킨다(설정 값 fr로 되돌리지 않는다).
    REQUIRE(service->SetFormatCulture("de"));
    REQUIRE(settings.Unset(config::ConfigLayer::Console, "english"));
    REQUIRE(assign("korean", CultureSettingName, "ko"));
    REQUIRE(settings.Sync());
    CHECK(watch.revisions == 5);
    CHECK(service->Culture() == "ko");
    CHECK(service->FormatCulture() == "de");

    // 고르기 실패(catalog 문제)면 둘 다 그대로다.
    REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Clash",
                         "    \"Edit.Copy\": { source: \"Duplicate\" },\n"));
    REQUIRE(settings.Unset(config::ConfigLayer::Console, "korean"));
    REQUIRE(settings.Unset(config::ConfigLayer::Console, "french"));
    REQUIRE(assign("regional", CultureSettingName, "ko-KR"));
    REQUIRE(settings.Sync());
    CHECK(logs.Count(LogLevel::Error, CultureLoadFailedTemplate) == 1);
    CHECK(watch.revisions == 5);
    CHECK(service->Culture() == "ko");
    CHECK(service->FormatCulture() == "de");

    // 적용하지 못한 서식 설정(비움)은 다음에 무엇이든 바뀐 Sync에서 다시 고른다.
    REQUIRE(assign("other", "internationalization.reloadtestunrelated", "2"));
    REQUIRE(settings.Sync());
    CHECK(watch.revisions == 6);
    CHECK(service->Culture() == "ko");
    CHECK(service->FormatCulture() == "ko");
}

// 게임(Translated)은 서식 설정을 비웠을 때, 화면 언어를 사용자가 고르지 않았고 OS 지역의 번역이
// 있을 때만 OS 지역 서식이다. 어느 기계에서도 두 갈래를 모두 보려고 그 지역의 번역을 만들어 쓴다.
TEST(TextServiceSetting_ClearedGameFormatNeedsTheRegionTranslation) {
    OsUiLanguages os;
    ReadOsFormatLanguage(os);
    auto region = CultureTag::Parse(os.First());
    // 원문 언어 지역은 번역 없이도 쓴다.
    const bool usable = region && ExpandCultureTag(region.Value());
    const bool english = usable && region.Value().Language() == "en";
    for (const bool translated : {false, true}) {
        CatalogScratchDirectory folder;
        REQUIRE(folder.created);
        REQUIRE(WriteCatalog(folder, "Engine", "en", "en", "Edit",
                             "    \"Edit.Copy\": { source: \"Copy\" },\n"));
        if (translated && usable && !english) {
            SystemAllocator allocator;
            StringBuilder<1024> entries(allocator);
            AppendAcceptedEntry(entries, "Edit.Copy", "copied", "Copy");
            REQUIRE(WriteCatalog(folder, "Engine", region.Value().View(), region.Value().View(),
                                 "Edit", entries.View()));
        }

        const String root = CatalogRootPath(folder, "Engine");
        const StringView roots[] = {root.View()};
        for (const bool isDefault : {false, true}) {
            ConfigFixture fixture(DevelopmentRules());
            config::ConfigContext& settings = fixture.Context();
            REQUIRE(textcatalog::RegisterTextCatalogSettings(settings));
            REQUIRE(settings.AddAssignment(config::ConfigLayer::Console, "format",
                                           FormatCultureSettingName, "fr"));
            REQUIRE(settings.Sync());
            UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
            TextCultureSettings names = FollowNames(CultureSettingName);
            names.useOsLanguages = true;
            REQUIRE(service->FollowCultureSettings(settings, names));
            TextCultureSelection selection;
            selection.culture = "en";
            selection.cultureIsDefault = isDefault;
            selection.formatCulture = "fr";
            REQUIRE(service->SetCultures(selection));

            REQUIRE(settings.Unset(config::ConfigLayer::Console, "format"));
            REQUIRE(settings.Sync());
            const bool usesRegion = isDefault && usable && (translated || english);
            CHECK(service->Culture() == "en");
            CHECK(service->FormatCulture() ==
                  (usesRegion ? region.Value().View() : StringView("en")));
        }
    }
}

// OS를 보는 에디터(Any)는 서식 설정을 비우면 화면 언어를 설정이 정했어도 OS 지역 서식이다.
TEST(TextServiceSetting_ClearedFormatUsesTheOsRegion) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(textcatalog::RegisterTextCatalogSettings(settings));
    REQUIRE(settings.AddAssignment(config::ConfigLayer::Console, "format", FormatCultureSettingName,
                                   "fr"));
    REQUIRE(settings.Sync());
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    TextCultureSettings names = FollowNames(CultureSettingName);
    names.useOsLanguages = true;
    names.osFormats = OsFormatCultureUse::Any;
    REQUIRE(service->FollowCultureSettings(settings, names));
    TextCultureSelection selection;
    selection.culture = "ko";
    selection.formatCulture = "fr";
    REQUIRE(service->SetCultures(selection));

    REQUIRE(settings.Unset(config::ConfigLayer::Console, "format"));
    REQUIRE(settings.Sync());
    OsUiLanguages os;
    ReadOsFormatLanguage(os);
    auto region = CultureTag::Parse(os.First());
    CHECK(service->Culture() == "ko");
    if (region && ExpandCultureTag(region.Value())) {
        CHECK(service->FormatCulture() == region.Value().View());
    } else {
        CHECK(service->FormatCulture() == "ko");
    }
}

// 파일 재게시는 화면 언어와 서식 언어를 모두 지킨다(OS에서 온 것도).
TEST(TextServiceWatch_ReloadKeepsTheFormatCulture) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    for (const bool fromOs : {false, true}) {
        TextCultureSelection selection;
        selection.culture = "ko";
        selection.formatCulture = "de";
        selection.formatIsDefault = fromOs;
        REQUIRE(service->SetCultures(selection));
        service->NoteFileChange(
            MakeChange(platform::DirectoryChangeKind::Modified, "ko/Edit.json5"));
        auto reloaded = service->ReloadChangedFiles();
        REQUIRE(reloaded);
        CHECK(reloaded.Value());
        CHECK(service->Culture() == "ko");
        CHECK(service->FormatCulture() == "de");
        // 출처도 지킨다: OS에서 온 서식 언어만 다음 SetCulture가 버린다.
        REQUIRE(service->SetCulture("ko-KR"));
        CHECK(service->FormatCulture() == (fromOs ? "ko-KR" : "de"));
    }
}

// config가 있는 Ui 역할은 따를 설정 이름이 있어야 하고(조용히 게임 설정을 따르지 않는다), 이름
// 오류는 시작 실패다. GamePreview 역할은 이름을 보지 않는다.
TEST(TextServiceSetting_HostNeedsASettingName) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteCatalog(folder, "Engine/Content/Localization", "en", "en", "Edit",
                         "    \"Edit.Copy\": { source: \"Copy\" },\n"));
    const String engine = CatalogRootPath(folder, "Engine");
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(textcatalog::RegisterTextCatalogSettings(settings));
    REQUIRE(settings.Sync());
    HostTextServiceDesc desc;
    // 번역 파일을 읽는 규칙이다(출시 빌드 시험에서도).
    desc.release = false;
    desc.engineDir = engine.View();
    desc.useOsLanguages = false;
    desc.config = &settings;
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    auto unnamed = StartHostTextService(desc);
    CHECK(!unnamed && unnamed.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error,
                     "The text service has a settings context but no culture setting name to "
                     "follow") == 1);

    // 서식 언어 설정의 이름도 있어야 한다(8.8절).
    desc.cultureSettingName = CultureSettingName;
    auto unnamedFormat = StartHostTextService(desc);
    CHECK(!unnamedFormat && unnamedFormat.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error,
                     "The text service has a settings context but no culture setting name to "
                     "follow") == 2);

    desc.formatCultureSettingName = FormatCultureSettingName;
    desc.cultureSettingName = "internationalization.missing";
    auto missing = StartHostTextService(desc);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    CHECK(logs.Count(LogLevel::Error,
                     "The culture settings '{Setting}' and '{Format}' could not be followed "
                     "({Error})") == 1);

    // 따르는 Ui 역할은 처음 값을 그 설정에서 읽으므로 따로 넘긴 값은 거부한다(두 값이 어긋나지
    // 않게).
    desc.cultureSettingName = CultureSettingName;
    desc.setting = "ko";
    auto mixed = StartHostTextService(desc);
    CHECK(!mixed && mixed.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error,
                     "The text service reads its first cultures from the settings '{Setting}' and "
                     "'{Format}'; the host must leave both setting values empty") == 1);
    desc.setting = StringView();
    desc.formatSetting = "de";
    auto mixedFormat = StartHostTextService(desc);
    CHECK(!mixedFormat && mixedFormat.Error() == ErrorCode::InvalidArgument);

    // GamePreview 역할은 이름(없는 이름이어도)과 값을 보지 않는다.
    desc.role = HostTextServiceRole::GamePreview;
    desc.cultureSettingName = "internationalization.missing";
    auto preview = StartHostTextService(desc);
    CHECK(preview);
}

// 감시를 연다. 없는 루트는 Info 뒤 빼고, 두 번 열면 AlreadyExists다(출시 빌드는 Unsupported).
TEST(TextServiceWatch_StartWatching) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String root = CatalogRootPath(folder, "Engine");
    const String missing = CatalogRootPath(folder, "Missing");
    const StringView roots[] = {root.View(), missing.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    auto started = service->StartWatching();
    if (IsReleaseBuild) {
        CHECK(!started && started.Error() == ErrorCode::Unsupported);
        return;
    }

    REQUIRE(started);
    CHECK(logs.Count(LogLevel::Info, RootMissingTemplate) == 1);
    auto twice = service->StartWatching();
    CHECK(!twice && twice.Error() == ErrorCode::AlreadyExists);
    CHECK(service->ReloadChangedFiles());
}

// pseudo 언어(8.5절 — LZ3g)는 언어 폴더를 읽지 않으므로 앞 언어(ko)의 파일 변경은 관련이 아니다.
// 원문 폴더 변경은 늘 관련이라 다시 게시하고 pseudo 그대로다.
TEST(CatalogReload_PseudoIgnoresLanguageFolders) {
    if (IsReleaseBuild) {
        return;
    }

    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    REQUIRE(service->SetCulture("ko"));
    REQUIRE(service->SetCulture("pseudo"));
    ReloadWatch watch(*service);

    using Kind = platform::DirectoryChangeKind;
    service->NoteFileChange(MakeChange(Kind::Modified, "ko/Edit.json5"));
    auto ignored = service->ReloadChangedFiles();
    REQUIRE(ignored);
    CHECK(!ignored.Value());
    CHECK(watch.revisions == 0);

    service->NoteFileChange(MakeChange(Kind::Modified, "en/Edit.json5"));
    auto reloaded = service->ReloadChangedFiles();
    REQUIRE(reloaded);
    CHECK(reloaded.Value());
    CHECK(watch.revisions == 1);
    CHECK(service->Culture() == "pseudo");
    CHECK(service->Acquire().IsPseudo());
}

} // namespace catalog_reload_tests_file
