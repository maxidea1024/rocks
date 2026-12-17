#include "../Private/Shell/ShellProgress.h"
#include "../Private/Shell/StatusBarProgressArea.h"

#include <EditorFramework/MessageLog/MessageLogListing.h>
#include <EditorFramework/MessageLog/MessageLogRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Progress/ProgressHub.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 셸 진행 실패 알림의 링크 시험이다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.126절 d3-D3, d3
// 리뷰 N1): finder가 등록된 listing id를 주면 Show Message Log, 빈 id·모르는 id·finder 없음은 Show
// Log다. 링크는 늘 하나다.

namespace shell_progress_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr StringView ProgressTestListingId = "Sparks";
constexpr StringView ProgressTestUnknownId = "Missing";
constexpr StringView ProgressTestTitle = "Compiling Sparks scripts";
constexpr StringView ProgressTestShowLog = "Show Log";
constexpr StringView ProgressTestShowMessageLog = "Show Message Log";
// 알림 글자 폭이다(셰이핑 결과는 보지 않는다).
constexpr float ProgressTestGlyphAdvance = 8.0f;
// 알림 목록 시험 창 크기다.
constexpr Vec2 ProgressTestArea{800, 600};
// 진행 영역 치수다(UE SStatusBarProgressArea 300·막대 8).
constexpr float ProgressTestAreaWidth = 300.0f;
constexpr float ProgressTestBarHeight = 8.0f;
constexpr float ProgressTestSpacing = 4.0f;

class ProgressTestShaper final : public ui::TextShaper {
public:
    explicit ProgressTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        return ShapePlain(label, text.SourcePattern(), size);
    }

    // 묶인 레이블(굵은 알림 글자 포함)은 양식을 보지 않고 같은 폭으로 셰이핑한다.
    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return ShapePlain(label, resolved, style.size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView source, float size) noexcept {
        auto count = source.TryCountCodePoints();
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        Array<text::TextCluster> clusters(allocator_);
        for (usize index = 1; index <= count.Value(); ++index) {
            auto offset = source.TryByteOffsetOfCodePoint(index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            auto added = clusters.TryPushBack(
                {.byteEnd = offset.Value(), .advance = ProgressTestGlyphAdvance});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(source, clusters.View(), {}, size, false);
    }

    Allocator& allocator_;
};

// 시험이 직접 전진하는 hub 시계다(context는 uint64 나노초).
uint64 ProgressTestClock(void* context) noexcept {
    return *static_cast<const uint64*>(context);
}

// 메시지가 없는 시험 listing이다(링크 대상만 된다).
class ProgressTestListing final : public MessageLogListing {
public:
    uint64 Version() const noexcept override {
        return 0;
    }

    usize Count() const noexcept override {
        return 0;
    }

    MessageLogMessageView At(usize index) const noexcept override {
        (void)index;
        return {};
    }

    Result<void> AppendCopyText(usize index, StringBuilderBase& out) const noexcept override {
        (void)index;
        (void)out;
        return Result<void>::Success();
    }
};

// finder를 어떻게 다는지다.
enum class ProgressTestFinder : uint8 {
    None,
    Empty,
    Unknown,
    Registered,
};

// 진행 hub·알림 목록·Message Log 등록부를 단 셸 진행 소비자다.
struct ProgressBench {
    explicit ProgressBench(Allocator& allocator, const ProgressHubSettings& settings = {}) noexcept
        : app(allocator), registry(allocator) {
        hubReady = ProgressHub::Get().Initialize(allocator, settings).IsOk();
        auto shaper = SharedPtr<ProgressTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        REQUIRE(shaper && overlay);
        root = overlay.Value();
        auto made = SharedPtr<ui::NotificationList>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()), ui::Platform{});
        REQUIRE(made && root->TryAddSlot(made.Value(), 0));
        list = made.Value();
        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.SetNotificationList(list);
        app.BeginFrame();
        REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(ProgressTestArea, {}), 1));
        notifications.Attach(list, EditorNotifications::ShowLogAction::CreateLambda(
                                       [this]() noexcept { ++showLogCount; }));
        REQUIRE(registry.Register(ProgressTestListingId, Text::FromValue("Sparks"), listing));
        notifications.SetMessageLogs(&registry);
    }

    ~ProgressBench() noexcept {
        notifications.Detach();
        if (hubReady) {
            ProgressHub::Get().Shutdown();
        }
    }

    ProgressBench(const ProgressBench&) = delete;
    ProgressBench& operator=(const ProgressBench&) = delete;

    // 실패한 Background 작업 하나를 끝내고 알림의 링크 글을 준다(알림이 없으면 빈 값).
    StringView FailAndReadLink(ShellProgress& progress) noexcept {
        // 첫 Pull이 cursor를 지금에 맞춘다(0은 "지금부터").
        (void)progress.Pull();
        const Text title = Text::FromValue(ProgressTestTitle);
        ProgressTaskDesc desc;
        desc.title = &title;
        desc.presentation = ProgressPresentation::Background;
        auto begun = ProgressHub::Get().Begin(desc);
        if (!begun) {
            return {};
        }

        failedTask = begun.Value().Id();
        if (!begun.Value().Finish(ProgressOutcome::Failed)) {
            return {};
        }

        (void)progress.Pull();
        if (list->Count() != 1 || list->Item(0)->HyperlinkElement() == nullptr) {
            return {};
        }

        return list->Item(0)->HyperlinkElement()->GetText();
    }

    bool hubReady = false;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::NotificationList> list;
    EditorNotifications notifications;
    MessageLogRegistry registry;
    ProgressTestListing listing;
    ProgressTaskId failedTask = NoProgressTask;
    uint32 showLogCount = 0;
};

// finder 방식 하나로 실패 알림을 띄우고 링크 글을 비교한다. finder가 받은 작업 id도 본다.
bool FailureLinkIs(ProgressTestFinder finder, StringView expected) noexcept {
    SystemAllocator allocator;
    ProgressBench bench(allocator);
    if (!bench.hubReady) {
        return false;
    }

    ShellProgress progress(allocator, bench.notifications, nullptr);
    ProgressTaskId asked = NoProgressTask;
    if (finder != ProgressTestFinder::None) {
        progress.SetFailureMessageLogFinder(ShellProgress::FailureMessageLogFinder::CreateLambda(
            [finder, &asked](ProgressTaskId task) noexcept -> StringView {
                asked = task;
                if (finder == ProgressTestFinder::Registered) {
                    return ProgressTestListingId;
                }

                return finder == ProgressTestFinder::Unknown ? ProgressTestUnknownId : StringView();
            }));
    }

    const StringView link = bench.FailAndReadLink(progress);
    const bool askedRight =
        finder == ProgressTestFinder::None ? asked == NoProgressTask : asked == bench.failedTask;
    progress.DismissAll();
    return askedRight && link == expected;
}

} // namespace

TEST(ShellProgress_FailureLinkFollowsMessageLogFinder) {
    CHECK(FailureLinkIs(ProgressTestFinder::Registered, ProgressTestShowMessageLog));
    CHECK(FailureLinkIs(ProgressTestFinder::Empty, ProgressTestShowLog));
    CHECK(FailureLinkIs(ProgressTestFinder::Unknown, ProgressTestShowLog));
    CHECK(FailureLinkIs(ProgressTestFinder::None, ProgressTestShowLog));
}

// 진행 영역 여럿(MaterialEditor 5.7절 ME1b2b 세부 5): 더한 영역은 마지막으로 당긴(Pull) 요약을
// 바로 받고, 그 뒤 요약은 생성자 영역과 더한 영역 모두에 간다. 같은 영역 두 번(생성자 영역
// 포함)은 AlreadyExists, 뺀 영역은 더 받지 않는다.
TEST(ShellProgress_StatusBarAreas) {
    SystemAllocator allocator;
    uint64 now = 1;
    ProgressBench bench(allocator, {.clock = &ProgressTestClock, .clockContext = &now});
    REQUIRE(bench.hubReady);
    auto shaped = SharedPtr<ProgressTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaped);
    const SharedPtr<ui::TextShaper> shaper(shaped.Value());
    StatusBarProgressArea primary(allocator, shaper);
    StatusBarProgressArea added(allocator, shaper);
    const StatusBarProgressMetrics metrics{.width = ProgressTestAreaWidth,
                                           .barHeight = ProgressTestBarHeight,
                                           .spacing = ProgressTestSpacing};
    const StatusBarProgressListStyle listStyle{.width = ProgressTestAreaWidth,
                                               .barHeight = ProgressTestBarHeight};
    REQUIRE(primary.Build(metrics, listStyle, Text::FromValue("Cancel")));
    REQUIRE(added.Build(metrics, listStyle, Text::FromValue("Cancel")));

    ShellProgress progress(allocator, bench.notifications, &primary);
    progress.Initialize();
    // 첫 Pull이 cursor를 지금에 맞춘다. Background 작업이 지연(3초)을 넘기면 요약이 보인다.
    (void)progress.Pull();
    const Text title = Text::FromValue(ProgressTestTitle);
    ProgressTaskDesc desc;
    desc.title = &title;
    desc.presentation = ProgressPresentation::Background;
    auto begun = ProgressHub::Get().Begin(desc);
    REQUIRE(begun);
    now += StatusBarProgressDelayNanoseconds;
    (void)progress.Pull();
    REQUIRE(primary.IsShown());

    // 더한 영역은 당긴 요약을 바로 보인다(다음 요약 변화를 기다리지 않는다).
    CHECK(!added.IsShown());
    REQUIRE(progress.AddStatusBar(added));
    CHECK(added.IsShown());
    CHECK(added.ShownText() == primary.ShownText());
    CHECK(progress.AddedStatusBarCount() == 1);
    REQUIRE(begun.Value().Finish(ProgressOutcome::Succeeded));
    (void)progress.Pull();
    CHECK(!primary.IsShown() && !added.IsShown());

    StatusBarProgressSummary shown;
    shown.visible = true;
    shown.fraction = 0.5f;
    shown.message = Text::FromValue(ProgressTestTitle);
    CHECK(progress.AddStatusBar(added).Error() == ErrorCode::AlreadyExists);
    CHECK(progress.AddStatusBar(primary).Error() == ErrorCode::AlreadyExists);

    progress.ApplyStatusBar(shown);
    CHECK(primary.IsShown() && added.IsShown());
    CHECK(added.ShownText() == ProgressTestTitle);

    progress.RemoveStatusBar(added);
    CHECK(progress.AddedStatusBarCount() == 0);
    progress.ApplyStatusBar({});
    CHECK(!primary.IsShown() && added.IsShown());
}

} // namespace shell_progress_tests_file
