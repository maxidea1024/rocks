#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>

// 배치 전 대기열이다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md 53.5.2절 8항 —
// ViewModel 지연·매 프레임 결합). 넣은 순서로 돌고, 도는 중 넣은 항목은 같은 배치의 다음 바퀴에
// 돈다. 바퀴 상한을 넘는 항목은 다음 배치로 남는다.
namespace rocks::ui {

namespace {

// 배치 전 대기열 상한 경고를 센다.
class LayoutActionsWarningSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && event.category == "UiCore.LayoutActions") {
            ++warnings;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

} // namespace

TEST(UiFramework_HostLayoutActionsRunInRoundsBeforeLayout) {
    SystemAllocator allocator;
    LayoutActionsWarningSink sink;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Trace;
    LogSystem logs(allocator, config);
    REQUIRE(logs.AddSink(sink));
    REQUIRE(logs.Start());
    LogInstallScope installed(logs);
    UiHostServices host(allocator);
    CHECK(host.DeferUntilLayout({}).Error() == ErrorCode::InvalidArgument);
    CHECK(host.LayoutPass() == 0);
    Array<int32> order(allocator);
    usize reentered = 1;
    REQUIRE(host.DeferUntilLayout(Delegate<void()>::CreateLambda([&]() noexcept {
        (void)order.TryPushBack(1);
        reentered = host.RunLayoutActions();
        // 도는 중 넣은 항목은 같은 배치의 다음 바퀴다.
        (void)host.DeferUntilLayout(
            Delegate<void()>::CreateLambda([&]() noexcept { (void)order.TryPushBack(3); }));
    })));
    REQUIRE(host.DeferUntilLayout(
        Delegate<void()>::CreateLambda([&]() noexcept { (void)order.TryPushBack(2); })));
    CHECK(host.PendingLayoutActionCount() == 2);
    CHECK(host.RunLayoutActions() == 3);
    CHECK(reentered == 0);
    CHECK(host.LayoutPass() == 1);
    REQUIRE(order.Size() == 3);
    CHECK(order[0] == 1 && order[1] == 2 && order[2] == 3);
    CHECK(host.PendingLayoutActionCount() == 0);

    // 자기를 다시 넣는 항목은 상한 바퀴에서 멈추고 하나가 다음 배치로 남는다.
    usize runs = 0;
    Delegate<void()> again;
    again = Delegate<void()>::CreateLambda([&]() noexcept {
        ++runs;
        (void)host.DeferUntilLayout(
            Delegate<void()>::CreateLambda([&]() noexcept { again.ExecuteIfBound(); }));
    });
    REQUIRE(host.DeferUntilLayout(
        Delegate<void()>::CreateLambda([&]() noexcept { again.ExecuteIfBound(); })));
    CHECK(host.RunLayoutActions() == UiHostServices::MaxLayoutRounds);
    CHECK(runs == UiHostServices::MaxLayoutRounds);
    CHECK(host.PendingLayoutActionCount() == 1);
    CHECK(host.LayoutPass() == 2);
    (void)logs.Pump();
    CHECK(sink.warnings == 1);
    CHECK(host.DiscardLayoutActions() == 1);
    CHECK(host.RunLayoutActions() == 0);
    CHECK(host.LayoutPass() == 3);
}

// Application은 배치(PrepareLayout)마다 대기열을 한 번 돌리고, Shutdown은 돌리지 않고 버린다.
TEST(UiFramework_ApplicationRunsLayoutActionsInPrepareLayout) {
    SystemAllocator allocator;
    Application app(allocator);
    auto root = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(root);
    app.SetRoot(root.Value());
    SharedPtr<UiHostServices> host = root.Value()->FindUiHostServicesRef();
    REQUIRE(host);
    int32 runs = 0;
    REQUIRE(host->DeferUntilLayout(Delegate<void()>::CreateLambda([&]() noexcept { ++runs; })));
    CHECK(runs == 0);
    REQUIRE(app.PrepareLayout(Geometry::Root({40, 40}, {}), 1));
    CHECK(runs == 1);
    CHECK(host->LayoutPass() == 1);
    REQUIRE(app.PrepareLayout(Geometry::Root({40, 40}, {}), 1));
    CHECK(runs == 1);
    CHECK(host->LayoutPass() == 2);

    REQUIRE(host->DeferUntilLayout(Delegate<void()>::CreateLambda([&]() noexcept { ++runs; })));
    app.Shutdown();
    CHECK(host->PendingLayoutActionCount() == 0);
    CHECK(runs == 1);
}

} // namespace rocks::ui
