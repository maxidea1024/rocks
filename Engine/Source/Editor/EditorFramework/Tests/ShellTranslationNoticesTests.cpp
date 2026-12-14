#include "../Private/Shell/ShellTranslationNotices.h"

#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextContext.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>
#include <TextCatalog/TextService.h>

// 번역 파일 거부 알림 시험이다(Docs/Design/Localization 8.3절 "화면 알림", LZ3f2): 알림 내용(Fail
// 상태·이전 내용을 읽었는지에 따른 두 문구·부제 `<파일>:<행>:<열>`·파일 전체 거부는 파일만·표시
// 시간), 붙이면 거부 구독이 생기고 두 번째 Attach는 AlreadyExists, 부서지면 구독이 사라진다. 붙일
// 때 이미 난 거부와 붙은 뒤의 거부가 알림 서비스에 닿는 것은 셸 목록 없이(NotReady) 버린 알림
// Warning으로 센다. 목록에 쌓여 보이는 것은 셸 창이 있어야 해 시험하지 않는다.

namespace shell_translation_notices_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr StringView TranslationNoticeFile = "Engine/Content/Localization/ko/Edit.json5";
constexpr StringView TranslationNoticeMissingRoot = "TranslationNoticeMissingRoot";
constexpr StringView TranslationNoticeKeptSource =
    "A translation file could not be read; its previous content is used";
constexpr StringView TranslationNoticeSkippedSource =
    "A translation file could not be read; the source text is shown";
// 닫히지 않은 JSON5다(파일 머리는 맞다 — 문법 거부).
constexpr StringView TranslationNoticeBrokenFile =
    "{\n  format: 1,\n  culture: \"ko\",\n  texts: {\n";
constexpr StringView TranslationNoticeKoreanFolder = "ko";
constexpr StringView TranslationNoticeKoreanFile = "ko/Edit.json5";
// EditorNotifications::Add가 버린 알림의 Warning 머리다.
constexpr StringView DroppedNoticePrefix = "A notification was dropped";

TextCatalogDiagnostic MakeTranslationRejection(uint32 line, uint32 column,
                                               bool usedPrevious) noexcept {
    TextCatalogDiagnostic diagnostic;
    if (!diagnostic.file.TryAssign(TranslationNoticeFile) ||
        !diagnostic.message.TryAssign("Unexpected character")) {
        platform::Fatal("The test translation rejection could not be built");
    }

    diagnostic.line = line;
    diagnostic.column = column;
    diagnostic.fileRejected = true;
    diagnostic.usedPreviousContent = usedPrevious;
    return diagnostic;
}

// 작업 폴더 아래 시험 전용 Localization 루트다(소멸 때 지운다). 이름은 실행·시험마다 다르다.
struct TranslationNoticeRoot {
    TranslationNoticeRoot() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-shell-translation-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        created = static_cast<bool>(platform::PhysicalFileSystem().MakeDirectory(root, length));
    }

    ~TranslationNoticeRoot() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, length);
    }

    StringView View() const noexcept {
        return StringView(root, length);
    }

    bool MakeFolder(StringView relative) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        return builder.TryAppendFormat("{}/{}", View(), relative) &&
               static_cast<bool>(
                   platform::PhysicalFileSystem().MakeDirectory(path, builder.ByteCount()));
    }

    bool Write(StringView relative, StringView bytes) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        if (!builder.TryAppendFormat("{}/{}", View(), relative)) {
            return false;
        }

        platform::File file;
        if (!file.Open(platform::PhysicalFileSystem(), path, builder.ByteCount(),
                       platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        const platform::FileTransfer written = file.WriteAll(bytes.Data(), bytes.ByteCount());
        return static_cast<bool>(written.status) && written.bytes == bytes.ByteCount() &&
               static_cast<bool>(file.Close());
    }

    char root[160]{};
    usize length = 0;
    bool created = false;
};

// 셸 목록 없이 버린 번역 알림 Warning을 센다(EditorNotifications::Add의 NotReady 로그).
class DroppedTranslationNoticeSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        // Show Log 링크 없음 Warning도 같은 문구를 담으므로 버린 알림 Warning만 센다.
        if (event.level == LogLevel::Warning && event.category == "EditorFramework" &&
            event.message.StartsWith(DroppedNoticePrefix, StringComparison::CaseSensitive) &&
            event.message.Contains(TranslationNoticeSkippedSource,
                                   StringComparison::CaseSensitive)) {
            ++dropped;
        }

        return Result<void>::Success();
    }

    uint32 dropped = 0;
};

} // namespace

TEST(ShellTranslationNotices_InfoNamesTheFileLineAndColumn) {
    SystemAllocator allocator;
    const TextCatalogDiagnostic kept = MakeTranslationRejection(12, 7, true);
    auto info = ShellTranslationNotices::MakeInfo(allocator, kept);
    REQUIRE(info);
    CHECK(info.Value().text.SourcePattern() == TranslationNoticeKeptSource);
    CHECK(info.Value().subText.SourcePattern() == "Engine/Content/Localization/ko/Edit.json5:12:7");
    CHECK(info.Value().defaultState == ui::NotificationCompletionState::Fail);
    CHECK(info.Value().expireDuration == TranslationNoticeExpire);
    CHECK(TranslationNoticeExpire == UserFileFailureExpire);
    // Show Log 링크는 셸에 붙은 알림 서비스가 단다.
    CHECK(!info.Value().onHyperlink.IsBound());

    // 이전 내용이 없으면(처음 읽기) 원문이 보인다는 문구다.
    const TextCatalogDiagnostic skipped = MakeTranslationRejection(12, 7, false);
    auto shown = ShellTranslationNotices::MakeInfo(allocator, skipped);
    REQUIRE(shown);
    CHECK(shown.Value().text.SourcePattern() == TranslationNoticeSkippedSource);
}

TEST(ShellTranslationNotices_WholeFileRejectionNamesOnlyTheFile) {
    SystemAllocator allocator;
    const TextCatalogDiagnostic diagnostic = MakeTranslationRejection(0, 0, true);
    auto info = ShellTranslationNotices::MakeInfo(allocator, diagnostic);
    REQUIRE(info);
    CHECK(info.Value().subText.SourcePattern() == TranslationNoticeFile);
}

TEST(ShellTranslationNotices_AttachListensUntilDestroyed) {
    SystemAllocator allocator;
    const StringView roots[] = {TranslationNoticeMissingRoot};
    TextServiceDesc desc;
    desc.roots = Span<const StringView>(roots);
    auto service = TextService::Create(desc);
    REQUIRE(service);
    CHECK(!service.Value()->OnFileRejected().IsBound());
    // 원문 언어로 시작한 서비스는 거부가 없다.
    CHECK(service.Value()->FileRejections().IsEmpty());

    EditorNotifications notifications;
    {
        ShellTranslationNotices notices(allocator, notifications);
        REQUIRE(notices.Attach(*service.Value()));
        CHECK(service.Value()->OnFileRejected().IsBound());
        auto again = notices.Attach(*service.Value());
        REQUIRE(!again);
        CHECK(again.Error() == ErrorCode::AlreadyExists);
    }

    CHECK(!service.Value()->OnFileRejected().IsBound());
}

// 붙일 때 이미 난 거부(처음 언어 고르기 — 이전 내용 없음)를 알리고, 붙은 뒤의 거부도 알린다. 셸
// 목록이 없어 알림 서비스가 버린 Warning으로 센다.
TEST(ShellTranslationNotices_AttachAnnouncesEarlierAndLaterRejections) {
    TranslationNoticeRoot folder;
    REQUIRE(folder.created);
    REQUIRE(folder.MakeFolder(TranslationNoticeKoreanFolder));
    REQUIRE(folder.Write(TranslationNoticeKoreanFile, TranslationNoticeBrokenFile));
    const StringView roots[] = {folder.View()};
    TextServiceDesc desc;
    desc.roots = Span<const StringView>(roots);
    auto service = TextService::Create(desc);
    REQUIRE(service);

    SystemAllocator allocator;
    DroppedTranslationNoticeSink sink;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Trace;
    LogSystem logs(allocator, config);
    REQUIRE(logs.AddSink(sink));
    REQUIRE(logs.Start());
    {
        LogInstallScope installed(logs);
        REQUIRE(service.Value()->SetCulture("ko"));
        REQUIRE(service.Value()->FileRejections().Size() == 1);
        CHECK(!service.Value()->FileRejections()[0].usedPreviousContent);

        EditorNotifications notifications;
        ShellTranslationNotices notices(allocator, notifications);
        REQUIRE(notices.Attach(*service.Value()));
        (void)logs.Pump();
        CHECK(sink.dropped == 1);

        // 같은 언어를 다시 골라도 다시 읽어 거부를 다시 알린다(OnFileRejected 경로).
        REQUIRE(service.Value()->SetCulture("ko"));
        (void)logs.Pump();
        CHECK(sink.dropped == 2);
    }
}

} // namespace shell_translation_notices_tests_file
