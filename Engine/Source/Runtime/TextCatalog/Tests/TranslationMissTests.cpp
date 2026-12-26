#include "TextServiceTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <Localization/TextAllocatorOverride.h>
#include <TextCatalog/TextCatalogTrace.h>
#include <TextCatalog/TextService.h>

using namespace rocks;
namespace translation_miss_tests_file {

using namespace rocks::textcatalogtest;

// 번역 누락 진단 시험이다(Docs/Design/Localization 8.7절, LZ3d3).

constexpr const char* CodeMissTemplate =
    "Text '{Key}' ({TextId}) in culture '{Culture}': {Problem}";
constexpr const char* AssetMissTemplate = "Text {TextId} in culture '{Culture}': {Problem}";
constexpr const char* LimitTemplate =
    "Culture '{Culture}' has more than {Limit} texts without a current translation; further ones "
    "are not reported";
constexpr const char* RecordFailedTemplate =
    "A translation miss in culture '{Culture}' could not be recorded ({Error}); further "
    "recording failures are not reported";

// 렌더한 Warning의 끝(Problem 자리)이다.
constexpr const char* NoTranslationText = "': no translation";
constexpr const char* OutOfDateText = "': the translation is out of date";

// 에셋 문구(키 없음)의 TextId다. 한도 시험은 둘째 값을 바꿔 서로 다른 TextId를 만든다.
constexpr uint64 AssetIdHigh = 0x4D49535354455854ULL;
constexpr uint64 AssetRevision = 1;

// 이만큼 풀 때마다 Manual 로그를 비운다(큐가 차지 않게).
constexpr usize PumpEveryResolves = 64;

// en 원문(Miss.Open·Miss.Save)과 ko(Miss.Open은 낡은 번역, Miss.Save는 맞는 번역)·ja(Miss.Save만)·
// en-GB(Miss.Save만 — 원문 언어의 변형)를 Engine 루트에 쓴다.
bool WriteMissCatalogs(const CatalogScratchDirectory& folder) noexcept {
    SystemAllocator allocator;
    StringBuilder<1024> korean(allocator);
    AppendAcceptedEntry(korean, "Miss.Open", "열기", "Open file");
    AppendAcceptedEntry(korean, "Miss.Save", "저장", "Save");
    StringBuilder<1024> japanese(allocator);
    AppendAcceptedEntry(japanese, "Miss.Save", "Hozon", "Save");
    StringBuilder<1024> british(allocator);
    AppendAcceptedEntry(british, "Miss.Save", "Save (GB)", "Save");
    return WriteCatalog(folder, "Engine", "en", "en", "Miss",
                        "    \"Miss.Open\": { source: \"Open\" },\n"
                        "    \"Miss.Save\": { source: \"Save\" },\n") &&
           WriteCatalog(folder, "Engine", "ko", "ko", "Miss", korean.View()) &&
           WriteCatalog(folder, "Engine", "ja", "ja", "Miss", japanese.View()) &&
           WriteCatalog(folder, "Engine", "en-GB", "en-GB", "Miss", british.View());
}

// root 하나로 서비스를 만든다.
UniquePtr<TextService> MakeMissService(const String& engine) noexcept {
    const StringView roots[] = {engine.View()};
    return MakeService(Span<const StringView>(roots));
}

// text를 context로 푼다. 풀 수 없으면 Fatal이다.
void ResolveOrDie(const Text& text, const TextContextSnapshot& context) noexcept {
    if (!ResolveText(text, context)) {
        platform::Fatal("The test text could not be resolved");
    }
}

// low번째 에셋 문구다.
Text AssetText(uint64 low) noexcept {
    auto text = Text::Localized(TextId{AssetIdHigh, low}, AssetRevision, "Asset");
    if (!text) {
        platform::Fatal("The test text could not be created");
    }

    return Move(text.Value());
}

bool CountersAre(int64 missing, int64 stale) noexcept {
    return MissingTranslationsCounter.Value() == missing &&
           StaleTranslationsCounter.Value() == stale;
}

// 할당을 켜고 끌 수 있는 allocator다(꺼 두면 모든 할당이 OutOfMemory).
class SwitchedAllocator final : public Allocator {
public:
    explicit SwitchedAllocator(Allocator& backing) noexcept : backing_(backing) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (failing) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return backing_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return backing_.Deallocate(address);
    }

    bool failing = false;

private:
    Allocator& backing_;
};

// 서식 언어만 바꾼 문맥도 같은 진단을 쓴다(8.8절): 누계가 이어지고 같은 문구는 다시 알리지 않는다.
TEST(TranslationMiss_FormatCultureKeepsTheLog) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteMissCatalogs(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    UniquePtr<TextService> service = MakeMissService(engine);
    const Text open = Loc("Miss.Open", "Open");
    const Text close = Loc("Miss.Close", "Close");
    REQUIRE(service->SetCulture("ko"));
    ResolveOrDie(close, service->Acquire());
    CHECK(CountersAre(1, 0));

    REQUIRE(service->SetFormatCulture("de"));
    CHECK(CountersAre(1, 0));
    const TextContextSnapshot german = service->Acquire();
    ResolveOrDie(close, german);
    ResolveOrDie(open, german);
    CHECK(CountersAre(1, 1));
    CHECK(logs.Count(LogLevel::Warning, CodeMissTemplate) == 2);
}

// (언어, TextId)마다 Warning 하나, 언어를 오가도 다시 남기지 않음, 카운터는 지금 언어의 누계다.
TEST(TranslationMiss_WarnsOncePerCultureAndText) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    logs.capture.Watch(NoTranslationText);
    logs.capture.Watch(OutOfDateText);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteMissCatalogs(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));

    const Text open = Loc("Miss.Open", "Open");
    const Text close = Loc("Miss.Close", "Close");
    const Text save = Loc("Miss.Save", "Save");
    const Text asset = AssetText(1);
    const Text* const all[] = {&open, &close, &save, &asset};

    REQUIRE(service->SetCulture("ko"));
    CHECK(CountersAre(0, 0));
    const TextContextSnapshot korean = service->Acquire();
    for (usize round = 0; round < 2; ++round) {
        for (const Text* text : all) {
            ResolveOrDie(*text, korean);
        }
    }

    // Miss.Open(낡음)·Miss.Close(없음)는 코드 문구 템플릿, 에셋 문구는 키 없는 템플릿이다.
    CHECK(logs.Count(LogLevel::Warning, CodeMissTemplate) == 2);
    CHECK(logs.Count(LogLevel::Warning, AssetMissTemplate) == 1);
    CHECK(logs.capture.Containing(NoTranslationText) == 2);
    CHECK(logs.capture.Containing(OutOfDateText) == 1);
    CHECK(CountersAre(2, 1));

    // 같은 언어를 다시 게시해도 같은 진단이다: 누계 그대로이고 다시 남기지 않는다.
    REQUIRE(service->SetCulture("ko"));
    CHECK(CountersAre(2, 1));
    const TextContextSnapshot republished = service->Acquire();
    CHECK(republished.Revision() != korean.Revision());
    for (const Text* text : all) {
        ResolveOrDie(*text, republished);
    }

    CHECK(logs.Count(LogLevel::Warning, CodeMissTemplate) == 2);
    CHECK(logs.Count(LogLevel::Warning, AssetMissTemplate) == 1);
    CHECK(CountersAre(2, 1));

    // 다른 언어는 따로 센다. 게시하면 그 언어의 누계(아직 0)다.
    REQUIRE(service->SetCulture("ja"));
    CHECK(CountersAre(0, 0));
    const TextContextSnapshot japanese = service->Acquire();
    ResolveOrDie(close, japanese);
    ResolveOrDie(save, japanese);
    CHECK(logs.Count(LogLevel::Warning, CodeMissTemplate) == 3);
    CHECK(CountersAre(1, 0));

    // 돌아오면 그 언어의 누계이고, 이미 알린 문구는 다시 남기지 않는다.
    REQUIRE(service->SetCulture("ko"));
    CHECK(CountersAre(2, 1));
    const TextContextSnapshot again = service->Acquire();
    for (const Text* text : all) {
        ResolveOrDie(*text, again);
    }

    CHECK(logs.Count(LogLevel::Warning, CodeMissTemplate) == 3);
    CHECK(logs.Count(LogLevel::Warning, AssetMissTemplate) == 1);

    // 이전 언어의 문맥으로 푼 누락은 그 언어로 남기지만 지금 언어의 카운터는 바꾸지 않는다.
    ResolveOrDie(asset, japanese);
    CHECK(logs.Count(LogLevel::Warning, AssetMissTemplate) == 2);
    CHECK(CountersAre(2, 1));

    // 원문 언어는 남기지 않고 카운터는 0이다. 폴더 있는 원문 언어 변형(en-GB)도 그 catalog를 쓰지만
    // 없는 항목이 정상이라 진단하지 않는다.
    const StringView sourceCultures[] = {"en", "en-GB"};
    for (const StringView culture : sourceCultures) {
        REQUIRE(service->SetCulture("ko"));
        CHECK(CountersAre(2, 1));
        REQUIRE(service->SetCulture(culture));
        CHECK(CountersAre(0, 0));
        const TextContextSnapshot source = service->Acquire();
        for (const Text* text : all) {
            ResolveOrDie(*text, source);
        }

        CHECK(logs.Count(LogLevel::Warning, CodeMissTemplate) == 3);
        CHECK(logs.Count(LogLevel::Warning, AssetMissTemplate) == 2);
        CHECK(CountersAre(0, 0));
    }

    REQUIRE(service->Acquire().Chain().Size() == 1);
    CHECK(service->Acquire().Chain()[0].Culture() == "en-GB");
    CHECK(!logs.capture.overflowed);
}

// 카운터는 프로세스 전역이라 마지막으로 게시한 서비스의 값이다. 다른 서비스의 언어나 사라진
// 서비스의 문맥으로 푼 누락은 Warning은 남기지만 카운터를 바꾸지 않는다.
TEST(TranslationMiss_CountersFollowLastPublishedService) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteMissCatalogs(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    UniquePtr<TextService> editor = MakeMissService(engine);
    UniquePtr<TextService> preview = MakeMissService(engine);
    const Text close = Loc("Miss.Close", "Close");
    const Text open = Loc("Miss.Open", "Open");

    REQUIRE(editor->SetCulture("ko"));
    const TextContextSnapshot korean = editor->Acquire();
    ResolveOrDie(close, korean);
    CHECK(CountersAre(1, 0));

    // 다른 서비스가 게시하면 그 언어의 값이고, 앞 서비스의 새 누락은 더하지 않는다.
    REQUIRE(preview->SetCulture("ja"));
    CHECK(CountersAre(0, 0));
    ResolveOrDie(open, korean);
    CHECK(logs.Count(LogLevel::Warning, CodeMissTemplate) == 2);
    CHECK(CountersAre(0, 0));
    const TextContextSnapshot japanese = preview->Acquire();
    ResolveOrDie(close, japanese);
    CHECK(CountersAre(1, 0));

    // 원문 언어 게시도 앞 서비스의 언어를 끈다.
    REQUIRE(preview->SetCulture("en"));
    CHECK(CountersAre(0, 0));
    ResolveOrDie(AssetText(1), korean);
    CHECK(CountersAre(0, 0));

    // 앞 서비스가 다시 게시하면 그 언어의 누계다(낡은 Miss.Open과 에셋 문구까지 셌다).
    REQUIRE(editor->SetCulture("ko"));
    CHECK(CountersAre(2, 1));

    // 서비스가 사라진 뒤 남은 문맥의 누락은 Warning만 남는다.
    const TextContextSnapshot kept = editor->Acquire();
    editor = nullptr;
    ResolveOrDie(AssetText(2), kept);
    CHECK(logs.Count(LogLevel::Warning, AssetMissTemplate) == 2);
    CHECK(CountersAre(2, 1));
}

// 한도: MaxReportedTranslationMisses째까지 알리고, 다음은 한도 Warning 하나 뒤 알림과 셈을 멈춘다.
TEST(TranslationMiss_LimitStopsReporting) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteMissCatalogs(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    REQUIRE(service->SetCulture("ko"));
    const TextContextSnapshot korean = service->Acquire();

    constexpr uint64 Texts = MaxReportedTranslationMisses + 2;
    for (uint64 low = 1; low <= Texts; ++low) {
        ResolveOrDie(AssetText(low), korean);
        if (low % PumpEveryResolves == 0) {
            (void)logs.logs.Pump();
        }
    }

    CHECK(logs.Count(LogLevel::Warning, AssetMissTemplate) == MaxReportedTranslationMisses);
    CHECK(logs.Count(LogLevel::Warning, LimitTemplate) == 1);
    CHECK(CountersAre(static_cast<int64>(MaxReportedTranslationMisses), 0));

    // 한도 뒤에는 이미 알린 문구도, 새 문구도 더 남기지 않고 세지도 않는다.
    ResolveOrDie(AssetText(1), korean);
    ResolveOrDie(AssetText(Texts + 1), korean);
    CHECK(logs.Count(LogLevel::Warning, AssetMissTemplate) == MaxReportedTranslationMisses);
    CHECK(logs.Count(LogLevel::Warning, LimitTemplate) == 1);
    CHECK(CountersAre(static_cast<int64>(MaxReportedTranslationMisses), 0));
    CHECK(!logs.capture.overflowed);
}

// TextId 집합 할당 실패: Error 하나(처음 한 번)만 남기고 그 문구는 알리지도 세지도 않는다. 할당이
// 돌아오면 그 문구도 처음처럼 알린다.
TEST(TranslationMiss_RecordFailureReportsOnce) {
    SystemAllocator backing;
    SwitchedAllocator switched(backing);
    {
        ServiceLogs logs;
        LogInstallScope installed(logs.logs);
        CatalogScratchDirectory folder;
        REQUIRE(folder.created);
        REQUIRE(WriteMissCatalogs(folder));
        const String engine = CatalogRootPath(folder, "Engine");
        const StringView roots[] = {engine.View()};
        UniquePtr<TextService> service;
        {
            // 서비스와 언어별 진단(TextId 집합)이 switched에 있게 만든다. 풀기는 기본 allocator다.
            ScopedTextAllocatorOverride scope(switched);
            service = MakeService(Span<const StringView>(roots));
            REQUIRE(service->SetCulture("ko"));
        }

        const TextContextSnapshot korean = service->Acquire();
        const Text first = AssetText(1);
        const Text second = AssetText(2);
        switched.failing = true;
        ResolveOrDie(first, korean);
        ResolveOrDie(second, korean);
        switched.failing = false;
        CHECK(logs.Count(LogLevel::Error, RecordFailedTemplate) == 1);
        CHECK(logs.Count(LogLevel::Warning, AssetMissTemplate) == 0);
        CHECK(CountersAre(0, 0));

        ResolveOrDie(first, korean);
        CHECK(logs.Count(LogLevel::Warning, AssetMissTemplate) == 1);
        CHECK(CountersAre(1, 0));
    }

    CHECK(backing.Stats().liveAllocations == 0);
}

} // namespace translation_miss_tests_file
