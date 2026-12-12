#include "TextCatalogTestSupport.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextAllocatorOverride.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TextCatalog/TextService.h>
#include <string.h>

using namespace rocks;
namespace text_service_tests_file {

using namespace rocks::textcatalogtest;

// TextService 시험이다(Docs/Design/Localization 8.3절, LZ3d1).

// 로그 기록의 무게와 템플릿을 모은다.
class ServiceLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 160;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && strcmp(templates[index], text) == 0) {
                ++matches;
            }
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙인다. 앞 시험이 설치 밖에서 버린 기록의 알림은 버리는
// 설치 하나로 먼저 소비한다.
struct ServiceLogs {
    ServiceLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    ServiceLogCapture capture;
    LogSystem logs;
};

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

// root 아래 folderName 폴더에 domain 번역 파일을 쓴다(culture는 파일 머리 값).
bool WriteCatalog(const CatalogScratchDirectory& folder, StringView root, StringView folderName,
                  StringView culture, StringView domain, StringView entries) noexcept {
    SystemAllocator allocator;
    StringBuilder<256> directory(allocator);
    StringBuilder<256> path(allocator);
    directory.Append(root).Append("/").Append(folderName);
    path.Append(directory.View()).Append("/").Append(domain).Append(".json5");
    StringBuilder<2048> file(allocator);
    AppendCatalogFile(file, culture, domain, entries);
    return folder.MakeFolders(directory.View()) && folder.Write(path.View(), file.View());
}

// key·source 코드 문구를 context로 푼 글자다. 풀 수 없으면 Fatal이다.
String ShowWith(const TextContextSnapshot& context, StringView key, StringView source) noexcept {
    auto text = Text::Localized(CodeKeyTextId(key), CodeTextSourceRevision(source), source);
    if (!text) {
        platform::Fatal("The test text could not be created");
    }

    auto shown = ResolveText(text.Value(), context);
    if (!shown) {
        platform::Fatal("The test text could not be resolved");
    }

    return Move(shown.Value().value);
}

// 원문 파일(Edit.Copy·Edit.Paste)과 ko 번역을 Engine 루트에 쓴다.
bool WriteKorean(const CatalogScratchDirectory& folder) noexcept {
    SystemAllocator allocator;
    StringBuilder<1024> entries(allocator);
    AppendAcceptedEntry(entries, "Edit.Copy", "복사", "Copy");
    AppendAcceptedEntry(entries, "Edit.Paste", "붙여넣기", "Paste");
    return WriteCatalog(folder, "Engine", "en", "en", "Edit",
                        "    \"Edit.Copy\": { source: \"Copy\" },\n"
                        "    \"Edit.Paste\": { source: \"Paste\" },\n") &&
           WriteCatalog(folder, "Engine", "ko", "ko", "Edit", entries.View());
}

// roots로 서비스를 만든다. 만들 수 없으면 Fatal이다.
UniquePtr<TextService> MakeService(Span<const StringView> roots) noexcept {
    TextServiceDesc desc;
    desc.roots = roots;
    auto created = TextService::Create(desc);
    if (!created) {
        platform::Fatal("The test text service could not be created");
    }

    return Move(created.Value());
}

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

    StringBuilder<512> british(allocator);
    AppendAcceptedEntry(british, "Edit.Copy", "Copy (GB)", "Copy");
    REQUIRE(WriteCatalog(folder, "Engine", "en-GB", "en-GB", "Edit", british.View()));
    REQUIRE(service->SetCulture("en-GB"));
    context = service->Acquire();
    REQUIRE(context.Chain().Size() == 1);
    CHECK(context.Chain()[0].Culture() == "en-GB");
    CHECK(ShowWith(context, "Edit.Copy", "Copy").View() == "Copy (GB)");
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
    // 태그가 아닌 폴더의 Warning을 비운다(capture 칸이 차 있으면 아래 Error를 담지 못한다).
    (void)logs.logs.Pump();
    logs.capture.count = 0;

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

} // namespace text_service_tests_file
