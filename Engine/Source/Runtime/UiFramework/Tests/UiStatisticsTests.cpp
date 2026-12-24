#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringView.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Effects/OffscreenLayer.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Statistics/UiStatisticsPublisher.h>

// UI 통계 시험이다(Docs/Design/UiToolkit 53.10.4절): 원인마다 한 번 세는 무효화 수, 직접 센 값과
// 같은 필드, 창 둘의 합과 하나를 닫은 뒤의 값, 다른 창으로 옮긴 목록의 행 수, 쉬는 프레임의 0.

namespace rocks::ui {

namespace ui_statistics_tests_file {

constexpr Vec2 StatisticsWindow{100, 60};
constexpr float StatisticsRowHeight = 20;
constexpr usize StatisticsVisibleRows = 3;
constexpr LinearColor StatisticsWhite{1, 1, 1, 1};

// 상자 하나를 그린다.
class StatisticsProbe final : public Element {
    ROCKS_UI_ELEMENT(StatisticsProbe, Element)

public:
    explicit StatisticsProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        return list.TryAddBox({GetGeometry(), StatisticsWhite, layer});
    }
};

// 상자를 그리는 행 열 개다.
class StatisticsRows final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return 10;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return index + 1;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<StatisticsProbe>::TryMake(allocator, allocator);
        return row ? Result<SharedPtr<Element>>::Success(Move(row.Value()))
                   : Result<SharedPtr<Element>>::Failure(row.Error());
    }

    Result<void> BindRow(Element&, TableItem) noexcept override {
        return Result<void>::Success();
    }
};

// 창 호스트 하나다: 루트 Overlay 아래에 상자 하나를 둔다.
struct StatisticsHost {
    explicit StatisticsHost(Allocator& allocator) noexcept
        : app(allocator), renderer(allocator), surfaces(allocator, renderer), buffer(allocator),
          batch(allocator) {
        auto rootMade = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto probeMade = SharedPtr<StatisticsProbe>::TryMake(allocator, allocator);
        if (!rootMade || !probeMade || !rootMade.Value()->TryAddChild(probeMade.Value())) {
            return;
        }

        root = rootMade.Value();
        probe = probeMade.Value();
        app.SetRoot(root);
        ready = true;
    }

    ~StatisticsHost() noexcept {
        app.SetRoot({});
    }

    // 창 프레임 하나를 돌고 통계를 낸다.
    bool Frame() noexcept {
        buffer.Clear();
        app.BeginFrame();
        if (!app.PrepareLayout(Geometry::Root(StatisticsWindow, {}), 1) ||
            !surfaces.Record(root, frame++, static_cast<uint32>(StatisticsWindow.x),
                             static_cast<uint32>(StatisticsWindow.y), buffer)) {
            return false;
        }

        auto cache = app.UpdateArrangedPaintCache();
        if (!cache || !batch.Update(*cache.Value())) {
            return false;
        }

        publisher.PublishFrame(app, &surfaces, batch);
        return true;
    }

    uint64 Get(UiStatistic statistic) const noexcept {
        return publisher.Statistics().Get(statistic);
    }

    Application app;
    NullUiRenderer renderer;
    SharedPtr<Element> root;
    SharedPtr<StatisticsProbe> probe;
    SurfaceRecorder surfaces;
    UiDrawBuffer buffer;
    DrawBatch batch;
    UiStatisticsPublisher publisher;
    uint64 frame = 0;
    bool ready = false;
};

// change가 reason만 한 번 세게 하는지다.
template <typename Change>
bool CountsOnce(const Application& app, InvalidationReason reason, Change&& change) noexcept {
    const InvalidationCounts before = app.Invalidations();
    change();
    const InvalidationCounts after = app.Invalidations();
    for (usize index = 0; index < InvalidationReasonCount; ++index) {
        const uint64 expected = index == static_cast<usize>(reason) ? 1 : 0;
        if (after.values[index] - before.values[index] != expected) {
            return false;
        }
    }

    return true;
}

TEST(UiFramework_StatisticsCountEachInvalidationCauseOnce) {
    SystemAllocator allocator;
    StatisticsHost host(allocator);
    REQUIRE(host.ready);
    REQUIRE(host.Frame());
    StatisticsProbe& probe = *host.probe;
    CHECK(CountsOnce(host.app, InvalidationReason::Layout,
                     [&probe]() noexcept { probe.InvalidateLayout(); }));
    CHECK(CountsOnce(host.app, InvalidationReason::Layout,
                     [&probe]() noexcept { probe.InvalidateStyles(); }));
    CHECK(CountsOnce(host.app, InvalidationReason::Arrangement,
                     [&probe]() noexcept { probe.InvalidateArrangement(); }));
    CHECK(CountsOnce(host.app, InvalidationReason::Paint,
                     [&probe]() noexcept { probe.InvalidatePaint(); }));
    CHECK(CountsOnce(host.app, InvalidationReason::PaintPlan,
                     [&probe]() noexcept { probe.SetEnabled(false); }));
    CHECK(CountsOnce(host.app, InvalidationReason::PaintPlan,
                     [&probe]() noexcept { probe.SetClipping(ElementClipping::OnDemand); }));
    CHECK(CountsOnce(host.app, InvalidationReason::Volatility,
                     [&probe]() noexcept { probe.SetVolatile(true); }));
    // 숨겨도 크기는 그대로라 다시 재지 않는다.
    CHECK(CountsOnce(host.app, InvalidationReason::Arrangement,
                     [&probe]() noexcept { probe.SetVisibility(Visibility::Hidden); }));
    CHECK(CountsOnce(host.app, InvalidationReason::Arrangement,
                     [&probe]() noexcept { probe.SetVisibility(Visibility::Visible); }));
    // 접으면 부모도 다시 측정하지만 원인은 하나다.
    CHECK(CountsOnce(host.app, InvalidationReason::Layout,
                     [&probe]() noexcept { probe.SetVisibility(Visibility::Collapsed); }));

    // 배치 결과는 원인이 아니다.
    const uint64 plans = host.app.Invalidations().Of(InvalidationReason::PaintPlan);
    REQUIRE(host.app.PrepareLayout(Geometry::Root({50, 50}, {}), 1));
    CHECK(host.app.Invalidations().Of(InvalidationReason::PaintPlan) == plans);

    // 창에 붙지 않은 요소는 세지 않는다.
    REQUIRE(host.root->RemoveChild(probe));
    const InvalidationCounts detached = host.app.Invalidations();
    host.probe->InvalidateLayout();
    host.probe->InvalidatePaint();
    for (usize index = 0; index < InvalidationReasonCount; ++index) {
        CHECK(host.app.Invalidations().values[index] == detached.values[index]);
    }
}

TEST(UiFramework_StatisticsMatchTheFrame) {
    SystemAllocator allocator;
    StatisticsHost host(allocator);
    REQUIRE(host.ready);
    host.probe->SetClipping(ElementClipping::ClipToBounds);
    auto layer = SharedPtr<OffscreenLayer>::TryMake(allocator, allocator);
    auto content = SharedPtr<StatisticsProbe>::TryMake(allocator, allocator);
    REQUIRE(layer);
    REQUIRE(content);
    layer.Value()->SetRenderRules(false, true);
    REQUIRE(layer.Value()->TryAddChild(content.Value()));
    REQUIRE(host.root->TryAddChild(layer.Value()));
    REQUIRE(host.Frame());
    const PaintCacheStats& paint = host.app.LastPaintUpdate();
    CHECK(host.Get(UiStatistic::PaintCalls) == paint.paintCalls);
    CHECK(paint.paintCalls != 0);
    CHECK(host.Get(UiStatistic::PaintOverlayCalls) == paint.overlayCalls);
    CHECK(host.Get(UiStatistic::PaintRebuilds) == 1);
    CHECK(host.Get(UiStatistic::RetainedTargets) == host.surfaces.RenderTargetCount());
    CHECK(host.Get(UiStatistic::RetainedTargets) == 1);
    CHECK(host.Get(UiStatistic::RetainedCaptures) == 1);
    CHECK(host.Get(UiStatistic::BatchCommands) == host.batch.Commands().Size());
    CHECK(host.Get(UiStatistic::BatchVertices) == host.batch.Vertices().Size());
    // 자른 상자와, 늘 자르는 보관 레이어의 합성 상자다.
    CHECK(host.Get(UiStatistic::ClipCommands) == 2);
    CHECK(host.Get(UiStatistic::ClipZones) == 0);

    // 앞 프레임 뒤 들어온 무효화만 센다.
    host.probe->InvalidatePaint();
    host.probe->InvalidatePaint();
    REQUIRE(host.Frame());
    CHECK(host.Get(UiStatistic::InvalidationsPaint) == 2);
    CHECK(host.Get(UiStatistic::InvalidationsLayout) == 0);
    CHECK(host.Get(UiStatistic::PaintCalls) == 1);
    CHECK(host.Get(UiStatistic::PaintRebuilds) == 0);
    CHECK(host.Get(UiStatistic::RetainedCaptures) == 0);

    // 바뀐 것이 없는 프레임과 그리지 않은 프레임은 한 일이 0이고, 가진 수는 그대로다.
    host.probe->InvalidatePaint();
    REQUIRE(host.Frame());
    CHECK(host.Get(UiStatistic::PaintCalls) == 1);
    host.publisher.PublishIdle();
    const uint64 commands = host.batch.Commands().Size();
    for (uint32 pass = 0; pass < 2; ++pass) {
        for (usize index = 0; index < UiStatisticCount; ++index) {
            const auto statistic = static_cast<UiStatistic>(index);
            CHECK(!IsPerFrame(statistic) || host.Get(statistic) == 0);
        }

        CHECK(host.Get(UiStatistic::BatchCommands) == commands);
        CHECK(host.Get(UiStatistic::RetainedTargets) == 1);
        REQUIRE(host.Frame());
    }
}

TEST(UiFramework_StatisticsCountersSumLiveHosts) {
    CHECK(StringView(UiStatisticsPublisher::CounterName(UiStatistic::PaintCalls)) ==
          "ui.paint.calls");
    CHECK(StringView(UiStatisticsPublisher::CounterName(UiStatistic::ClipZones)) ==
          "ui.clip.zones");
    // 같은 프로세스의 다른 호스트 몫을 빼고 본다.
    int64 base[UiStatisticCount];
    for (usize index = 0; index < UiStatisticCount; ++index) {
        base[index] = UiStatisticsPublisher::CounterValue(static_cast<UiStatistic>(index));
    }

    const auto own = [&base](usize index) noexcept {
        return UiStatisticsPublisher::CounterValue(static_cast<UiStatistic>(index)) - base[index];
    };
    SystemAllocator allocator;
    StatisticsHost first(allocator);
    REQUIRE(first.ready);
    REQUIRE(first.Frame());
    {
        StatisticsHost second(allocator);
        REQUIRE(second.ready);
        REQUIRE(second.Frame());
        for (usize index = 0; index < UiStatisticCount; ++index) {
            CHECK(own(index) == static_cast<int64>(first.publisher.Statistics().values[index] +
                                                   second.publisher.Statistics().values[index]));
        }
    }

    // 닫은 창의 몫이 빠진다.
    for (usize index = 0; index < UiStatisticCount; ++index) {
        CHECK(own(index) == static_cast<int64>(first.publisher.Statistics().values[index]));
    }

    CHECK(own(static_cast<usize>(UiStatistic::BatchCommands)) != 0);
    first.publisher.Withdraw();
    for (usize index = 0; index < UiStatisticCount; ++index) {
        CHECK(own(index) == 0);
    }
}

TEST(UiFramework_StatisticsFollowListRowsBetweenWindows) {
    SystemAllocator allocator;
    StatisticsRows source;
    StatisticsHost first(allocator);
    StatisticsHost second(allocator);
    REQUIRE(first.ready);
    REQUIRE(second.ready);
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    const SharedPtr<ListView> list = made.Value();
    REQUIRE(list->SetRowHeight(StatisticsRowHeight));
    REQUIRE(first.root->TryAddChild(list));
    REQUIRE(first.Frame());
    REQUIRE(second.Frame());
    CHECK(list->RowCount() == StatisticsVisibleRows);
    CHECK(first.Get(UiStatistic::ListRows) == StatisticsVisibleRows);
    CHECK(second.Get(UiStatistic::ListRows) == 0);

    // 스크롤은 행을 갈아 끼울 뿐 수는 그대로다.
    REQUIRE(list->SetScrollOffset(StatisticsRowHeight));
    REQUIRE(first.Frame());
    CHECK(first.Get(UiStatistic::ListRows) == StatisticsVisibleRows);

    // 떼어 둔 목록은 어느 창에도 들지 않는다.
    REQUIRE(first.root->RemoveChild(*list));
    REQUIRE(first.Frame());
    CHECK(first.Get(UiStatistic::ListRows) == 0);
    CHECK(list->SubtreeListRows() == StatisticsVisibleRows);

    REQUIRE(second.root->TryAddChild(list));
    REQUIRE(second.Frame());
    CHECK(first.Get(UiStatistic::ListRows) == 0);
    CHECK(second.Get(UiStatistic::ListRows) == StatisticsVisibleRows);

    list->ReleaseAllRows();
    CHECK(second.app.AttachedListRows() == 0);
    REQUIRE(second.root->RemoveChild(*list));
}

} // namespace ui_statistics_tests_file

} // namespace rocks::ui
