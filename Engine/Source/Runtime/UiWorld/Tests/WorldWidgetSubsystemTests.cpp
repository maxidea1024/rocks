#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Actor.generated.h>
#include <World/World.h>

#include "IdleViewportHost.h"

// 월드 위젯 Subsystem 시험이다(Docs/Design/UiToolkit 53.11.4절): 다시 그리는 조건과 시계,
// 플레이어별 화면 자리, 등록과 해제. 단위 행렬 시점에서는 월드 x·y가 -1..1이면 화면 안이다.

namespace rocks::ui {

namespace world_widget_subsystem_tests_file {

constexpr double SubsystemTimeTolerance = 1e-6;

bool NearTime(double value, double expected) noexcept {
    return math::Abs(value - expected) <= SubsystemTimeTolerance;
}

// WorldWidgetSubsystem이 있는 World다. AddWidget은 원점에 1 × 1 위젯을 놓는다.
struct SubsystemBench {
    SubsystemBench() noexcept
        : types(allocator), modules(types, allocator), renderer(allocator), buffer(allocator) {
        if (!RegisterUiWorldTypes(modules)) {
            return;
        }

        const WorldSubsystemType subsystems[] = {WorldWidgetSubsystem::Type()};
        WorldDesc desc;
        desc.name = "WorldWidgetSubsystemTests";
        desc.context = {0x574944, 4};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize() || !made.Value()->BeginPlay()) {
            return;
        }

        world = Move(made.Value());
        widgets = world->GetSubsystem<WorldWidgetSubsystem>();
        view.rectSize = {100, 80};
        ready = widgets != nullptr && widgets->SetPlayerView(0, view).IsOk();
    }

    ~SubsystemBench() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    ObjectHandle AddWidget() noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<WorldWidgetComponent>(actor.Value());
        if (!added || !Edit(added.Value(), [](WorldWidgetComponent& widget) noexcept {
                auto sized = widget.SetDrawSize({1, 1});
                return sized ? widget.SetWidgetClass(ClassRef<UserWidget>::Of<UserWidget>())
                             : Move(sized);
            })) {
            return {};
        }

        return added.Value();
    }

    template <typename Change>
    bool Edit(ObjectHandle component, Change&& change) noexcept {
        return world->With<WorldWidgetComponent>(component, change).IsOk();
    }

    bool MoveTo(ObjectHandle component, Vec3d location) noexcept {
        return Edit(component, [&](WorldWidgetComponent& widget) noexcept {
            return widget.SetRelativeLocation(location);
        });
    }

    // World를 seconds만큼 진행한 뒤 그린다. 위젯 창의 시각이 그린 때를 말해 준다.
    bool Step(double seconds) noexcept {
        buffer.Clear();
        return world->Tick(seconds) && widgets->Draw(++frame, buffer).IsOk();
    }

    FrameTime TimeOf(ObjectHandle component) noexcept {
        FrameTime time;
        (void)Edit(component, [&](WorldWidgetComponent& widget) noexcept {
            time = widget.WindowApplication().GetFrameTime();
            return Result<void>::Success();
        });
        return time;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NullUiRenderer renderer;
    UiDrawBuffer buffer;
    UniquePtr<World> world;
    WorldWidgetSubsystem* widgets = nullptr;
    WorldWidgetPlayerView view;
    uint64 frame = 0;
    bool ready = false;
};

TEST(UiWorld_WorldWidgetsRedrawOnTheirIntervalAndRequest) {
    SubsystemBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle panel = bench.AddWidget();
    REQUIRE(!panel.IsNull());
    CHECK(bench.widgets->ComponentCount() == 1);

    // 렌더러가 없으면 그리지 않는다.
    REQUIRE(bench.Step(0.1));
    CHECK(bench.widgets->Resource(panel).IsNull());
    REQUIRE(bench.widgets->AttachRenderer(bench.renderer));
    CHECK(bench.widgets->AttachRenderer(bench.renderer).Error() == ErrorCode::Busy);

    REQUIRE(bench.Step(0.1));
    CHECK(!bench.widgets->Resource(panel).IsNull());
    CHECK(NearTime(bench.TimeOf(panel).delta, 0));
    REQUIRE(bench.Step(0.1));
    CHECK(NearTime(bench.TimeOf(panel).current, 0.1));

    // 간격이 지나기 전에는 그리지 않고, 그릴 때 지난 시간을 자르지 않고 준다.
    REQUIRE(bench.Edit(panel, [](WorldWidgetComponent& widget) noexcept {
        widget.SetRedrawInterval(250);
        return Result<void>::Success();
    }));
    REQUIRE(bench.Step(0.1));
    REQUIRE(bench.Step(0.1));
    CHECK(NearTime(bench.TimeOf(panel).current, 0.1));
    REQUIRE(bench.Step(0.1));
    CHECK(NearTime(bench.TimeOf(panel).current, 0.4));
    CHECK(NearTime(bench.TimeOf(panel).delta, 0.3));

    // 수동이면 부탁한 다음에만 한 번 그린다.
    REQUIRE(bench.Edit(panel, [](WorldWidgetComponent& widget) noexcept {
        widget.SetRedrawInterval(0);
        widget.SetManualRedraw(true);
        return Result<void>::Success();
    }));
    REQUIRE(bench.Step(0.1));
    CHECK(NearTime(bench.TimeOf(panel).current, 0.4));
    REQUIRE(bench.Edit(panel, [](WorldWidgetComponent& widget) noexcept {
        widget.RequestRedraw();
        return Result<void>::Success();
    }));
    REQUIRE(bench.Step(0.1));
    CHECK(NearTime(bench.TimeOf(panel).current, 0.6));
    REQUIRE(bench.Step(0.1));
    CHECK(NearTime(bench.TimeOf(panel).current, 0.6));

    // 원하는 크기가 0이면 그린 것이 없으므로 부탁이 남는다. 크기가 생기면 그린다.
    const auto requested = [&](bool desired) noexcept {
        bool pending = false;
        CHECK(bench.Edit(panel, [&](WorldWidgetComponent& widget) noexcept {
            widget.SetDrawAtDesiredSize(desired);
            widget.RequestRedraw();
            return Result<void>::Success();
        }));
        CHECK(bench.Step(0.1));
        CHECK(bench.Edit(panel, [&](WorldWidgetComponent& widget) noexcept {
            pending = widget.IsRedrawRequested();
            return Result<void>::Success();
        }));
        return pending;
    };
    CHECK(requested(true));
    CHECK(!requested(false));

    bench.widgets->DetachRenderer();
    CHECK(bench.widgets->Resource(panel).IsNull());
}

// 수동이고 화면 밖인 위젯도 타깃의 내용을 잃으면 다시 그린다.
TEST(UiWorld_WorldWidgetsRedrawLostSurfaces) {
    SubsystemBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle panel = bench.AddWidget();
    REQUIRE(!panel.IsNull());
    CHECK(bench.widgets->Renderer() == nullptr && bench.widgets->Viewport() == nullptr);
    REQUIRE(bench.widgets->AttachRenderer(bench.renderer));
    CHECK(bench.widgets->Renderer() == &bench.renderer);
    REQUIRE(bench.Edit(panel, [](WorldWidgetComponent& widget) noexcept {
        widget.SetManualRedraw(true);
        return Result<void>::Success();
    }));
    REQUIRE(bench.MoveTo(panel, {10, 0, 0}));
    REQUIRE(bench.Step(1));
    CHECK(bench.buffer.PendingPassCount() == 1);
    REQUIRE(bench.Step(1));
    REQUIRE(bench.Step(1));
    CHECK(bench.buffer.PendingPassCount() == 0);

    // 렌더 lane이 대상을 버리면 한 번 다시 그린다.
    bench.renderer.NoteDroppedTargets(1);
    REQUIRE(bench.Step(1));
    CHECK(bench.buffer.PendingPassCount() == 1);
    REQUIRE(bench.Step(1));
    CHECK(bench.buffer.PendingPassCount() == 0);

    // 다시 그린 것도 바로 버려지면 몇 프레임 쉬고 다시 그린다. 그때까지 잊지 않는다.
    bench.renderer.NoteDroppedTargets(1);
    usize redrawn = 0;
    for (uint32 step = 0; step < 8; ++step) {
        REQUIRE(bench.Step(1));
        redrawn += bench.buffer.PendingPassCount();
    }

    CHECK(redrawn == 1);

    // 다시 그리지 않고 쉰 프레임도 기다림을 줄인다. 오래 쉰 뒤 버려진 대상은 바로 다시 그리고, 그
    // 다음 기다림도 처음 길이다.
    for (uint32 step = 0; step < 10; ++step) {
        REQUIRE(bench.Step(1));
        CHECK(bench.buffer.PendingPassCount() == 0);
    }

    bench.renderer.NoteDroppedTargets(1);
    REQUIRE(bench.Step(1));
    CHECK(bench.buffer.PendingPassCount() == 1);
    bench.renderer.NoteDroppedTargets(1);
    redrawn = 0;
    for (uint32 step = 0; step < 5; ++step) {
        REQUIRE(bench.Step(1));
        redrawn += bench.buffer.PendingPassCount();
    }

    CHECK(redrawn == 1);

    // 호스트가 pass를 넘기지 못했다고 알리거나 글자 설정이 바뀌어도 한 번 다시 그린다.
    bench.widgets->InvalidateSurfaces();
    REQUIRE(bench.Step(1));
    CHECK(bench.buffer.PendingPassCount() == 1);
    REQUIRE(bench.Step(1));
    CHECK(bench.buffer.PendingPassCount() == 0);
    bench.widgets->InvalidateTextShaping();
    REQUIRE(bench.Step(1));
    CHECK(bench.buffer.PendingPassCount() == 1);
    REQUIRE(bench.Step(1));
    CHECK(bench.buffer.PendingPassCount() == 0);
}

TEST(UiWorld_WorldWidgetsSkipOffscreenAndHiddenWidgets) {
    SubsystemBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle panel = bench.AddWidget();
    REQUIRE(!panel.IsNull());
    REQUIRE(bench.widgets->AttachRenderer(bench.renderer));
    REQUIRE(bench.Step(0.2));

    // 화면을 벗어나도 0.5초 동안은 그린다.
    REQUIRE(bench.MoveTo(panel, {10, 0, 0}));
    REQUIRE(bench.Step(0.2));
    REQUIRE(bench.Step(0.2));
    CHECK(NearTime(bench.TimeOf(panel).current, 0.4));
    REQUIRE(bench.Step(0.2));
    CHECK(NearTime(bench.TimeOf(panel).current, 0.4));
    REQUIRE(bench.Edit(panel, [](WorldWidgetComponent& widget) noexcept {
        widget.SetTickWhenOffscreen(true);
        return Result<void>::Success();
    }));
    REQUIRE(bench.Step(0.2));
    CHECK(NearTime(bench.TimeOf(panel).current, 0.8));

    REQUIRE(bench.Edit(panel, [](WorldWidgetComponent& widget) noexcept {
        widget.SetTickWhenOffscreen(false);
        widget.SetVisibility(false);
        return Result<void>::Success();
    }));
    REQUIRE(bench.MoveTo(panel, {0, 0, 0}));
    REQUIRE(bench.Step(0.2));
    CHECK(NearTime(bench.TimeOf(panel).current, 0.8));

    // 화면 밖에서 태어난 위젯도 처음 한 번은 그린다.
    const ObjectHandle away = bench.AddWidget();
    REQUIRE(!away.IsNull());
    REQUIRE(bench.MoveTo(away, {10, 0, 0}));
    REQUIRE(bench.Step(0.2));
    CHECK(!bench.widgets->Resource(away).IsNull());
    REQUIRE(bench.Step(0.2));
    CHECK(NearTime(bench.TimeOf(away).current, 0));
}

// 플레이어가 못 보는 위젯도 다른 카메라가 보면 이어 그린다.
TEST(UiWorld_ObserverViewKeepsWorldWidgetsDrawing) {
    SubsystemBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle panel = bench.AddWidget();
    REQUIRE(!panel.IsNull());
    REQUIRE(bench.widgets->AttachRenderer(bench.renderer));
    REQUIRE(bench.MoveTo(panel, {10, 0, 0}));
    REQUIRE(bench.Step(0.2));
    REQUIRE(bench.Step(0.2));
    CHECK(NearTime(bench.TimeOf(panel).current, 0));

    WorldWidgetPlayerView view;
    CHECK(bench.widgets->SetObserverView(view).Error() == ErrorCode::InvalidArgument);
    view.viewProjection = Mat4d::Translation(Vec3d(-10, 0, 0));
    view.rectSize = Vec2(100, 100);
    REQUIRE(bench.widgets->SetObserverView(view));
    REQUIRE(bench.Step(0.2));
    REQUIRE(bench.Step(0.2));
    const double seen = bench.TimeOf(panel).current;
    CHECK(seen > 0.1);

    // 마지막으로 보인 뒤 0.5초가 지나면 멈춘다.
    bench.widgets->ClearObserverView();
    REQUIRE(bench.Step(0.2));
    REQUIRE(bench.Step(0.2));
    CHECK(NearTime(bench.TimeOf(panel).current, seen + 0.4));
    REQUIRE(bench.Step(0.2));
    CHECK(NearTime(bench.TimeOf(panel).current, seen + 0.4));
}

TEST(UiWorld_WorldWidgetsFollowTheirClock) {
    SubsystemBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle real = bench.AddWidget(), game = bench.AddWidget();
    REQUIRE(!real.IsNull() && !game.IsNull());
    REQUIRE(bench.Edit(game, [](WorldWidgetComponent& widget) noexcept {
        widget.SetTimingPolicy(WidgetTimingPolicy::GameTime);
        return Result<void>::Success();
    }));
    REQUIRE(bench.widgets->AttachRenderer(bench.renderer));
    REQUIRE(bench.Step(0.1));
    REQUIRE(bench.Step(0.1));
    bench.world->Clock().SetPaused(true);
    REQUIRE(bench.Step(0.1));
    CHECK(NearTime(bench.TimeOf(real).current, 0.2));
    CHECK(NearTime(bench.TimeOf(game).current, 0.1));
    bench.world->Clock().SetPaused(false);

    // 시계를 바꿔도 창의 시각은 줄거나 건너뛰지 않는다.
    REQUIRE(bench.Edit(game, [](WorldWidgetComponent& widget) noexcept {
        widget.SetTimingPolicy(WidgetTimingPolicy::RealTime);
        return Result<void>::Success();
    }));
    REQUIRE(bench.Step(0.1));
    CHECK(NearTime(bench.TimeOf(game).current, 0.1));
    REQUIRE(bench.Step(0.1));
    CHECK(NearTime(bench.TimeOf(game).current, 0.2));
}

TEST(UiWorld_DestroyedWorldWidgetLeavesTheSubsystem) {
    SubsystemBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle panel = bench.AddWidget(), kept = bench.AddWidget();
    REQUIRE(!panel.IsNull() && !kept.IsNull());
    REQUIRE(bench.widgets->AttachRenderer(bench.renderer));
    REQUIRE(bench.Step(0.1));
    REQUIRE(bench.world->DestroyComponent(panel));
    REQUIRE(bench.Step(0.1));
    CHECK(bench.widgets->ComponentCount() == 1);
    CHECK(bench.widgets->Resource(panel).IsNull());
    CHECK(!bench.widgets->Resource(kept).IsNull());
}

// 화면 공간 위젯은 자기 플레이어의 canvas에만 놓이고, 카메라 뒤와 숨김은 뗀다.
TEST(UiWorld_ScreenWidgetsGoToTheirPlayerLayer) {
    SubsystemBench bench;
    REQUIRE(bench.ready);
    IdleViewportHost host;
    GameViewportUi viewport(bench.allocator, host);
    REQUIRE(viewport.Create());
    REQUIRE(viewport.Resize(200, 160, 2));
    CHECK(bench.widgets->PlaceScreenWidgets().Error() == ErrorCode::NotReady);
    REQUIRE(bench.widgets->AttachViewport(viewport));
    const ObjectHandle first = bench.AddWidget(), second = bench.AddWidget(),
                       far = bench.AddWidget();
    REQUIRE(!first.IsNull() && !second.IsNull() && !far.IsNull());
    const auto screen = [&](ObjectHandle component, uint32 player) noexcept {
        return bench.Edit(component, [&](WorldWidgetComponent& widget) noexcept {
            widget.SetScreenSpace(true, player);
            return Result<void>::Success();
        });
    };
    REQUIRE(screen(first, 0) && screen(second, 1) && screen(far, 0));
    REQUIRE(bench.MoveTo(far, {0, 0, 5}));

    REQUIRE(bench.Step(0.1));

    // 플레이어가 없으면 놓을 곳이 없다(오류가 아니다).
    auto none = bench.widgets->PlaceScreenWidgets();
    REQUIRE(none);
    CHECK(none.Value() == 0);
    // layer의 열쇠로만 쓰는 handle이다.
    REQUIRE(viewport.AddPlayerLayer(first) && viewport.AddPlayerLayer(second));
    auto one = bench.widgets->PlaceScreenWidgets();
    REQUIRE(one);
    CHECK(one.Value() == 2);

    // 두 번째 플레이어의 자리는 오른쪽 반이다. 픽셀을 정수로 맞춘 뒤 배율 2로 나눈다.
    WorldWidgetPlayerView right = bench.view;
    right.rectMin = {100, 0};
    right.rectSize = {101, 160};
    REQUIRE(bench.widgets->SetPlayerView(1, right));
    auto both = bench.widgets->PlaceScreenWidgets();
    REQUIRE(both);
    CHECK(both.Value() == 3);
    auto firstLayer = viewport.EnsureWorldWidgetLayer(0);
    auto secondLayer = viewport.EnsureWorldWidgetLayer(1);
    REQUIRE(firstLayer && secondLayer);
    REQUIRE(firstLayer.Value()->ChildCount() == 2);
    REQUIRE(secondLayer.Value()->ChildCount() == 1);
    CHECK(viewport.PlayerLayerAt(0)->ChildCount() == 0);
    REQUIRE(secondLayer.Value()->Arrange(Geometry::Root({100, 80}, {})));
    REQUIRE(bench.Edit(second, [](WorldWidgetComponent& widget) noexcept {
        // 100 + 50.5 → 151픽셀 → 75.5, 크기 1의 가운데 피벗.
        CHECK(widget.WindowRoot()->GetGeometry().render.tx == 75.0f);
        CHECK(widget.WindowRoot()->GetGeometry().render.ty == 39.5f);
        return Result<void>::Success();
    }));

    // 카메라 뒤(w ≤ 0)면 뗀다.
    WorldWidgetPlayerView behind = right;
    for (double& value : behind.viewProjection.m) {
        value = -value;
    }

    REQUIRE(bench.widgets->SetPlayerView(1, behind));
    REQUIRE(bench.widgets->PlaceScreenWidgets());
    CHECK(secondLayer.Value()->ChildCount() == 0);
    REQUIRE(bench.widgets->SetPlayerView(1, right));
    REQUIRE(bench.widgets->PlaceScreenWidgets());
    CHECK(secondLayer.Value()->ChildCount() == 1);

    // 플레이어 layer를 지우면 월드 위젯 canvas도 사라지고, 시점을 지우면 위젯이 빠진다.
    REQUIRE(viewport.RemovePlayerLayer(second));
    bench.widgets->ClearPlayerView(0);
    auto cleared = bench.widgets->PlaceScreenWidgets();
    REQUIRE(cleared);
    CHECK(cleared.Value() == 0);
    CHECK(firstLayer.Value()->ChildCount() == 0);
    WorldWidgetPlayerView empty;
    CHECK(bench.widgets->SetPlayerView(0, empty).Error() == ErrorCode::InvalidArgument);
}

TEST(UiWorld_PlayerViewCullsBoxesOutsideTheScreen) {
    WorldWidgetPlayerView view;
    view.rectSize = {100, 80};
    ComponentBounds bounds;
    bounds.boxExtent = {1, 1, 1};
    CHECK(view.MightSee(bounds));
    bounds.origin = {1.5, 0, 0};
    CHECK(view.MightSee(bounds));
    bounds.origin = {2.5, 0, 0};
    CHECK(!view.MightSee(bounds));
    bounds.origin = {0, -2.5, 0};
    CHECK(!view.MightSee(bounds));
    // 화면보다 큰 상자는 꼭짓점이 모두 밖이어도 보인다.
    bounds.origin = {};
    bounds.boxExtent = {50, 50, 50};
    CHECK(view.MightSee(bounds));
    for (double& value : view.viewProjection.m) {
        value = -value;
    }

    CHECK(!view.MightSee(bounds));
}

} // namespace world_widget_subsystem_tests_file

} // namespace rocks::ui
