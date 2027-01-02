#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Object/ObjectHandle.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/PlayerScreenDrawer.h>
#include <UiWorld/ShowPlayerScreens.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Actor.generated.h>
#include <World/World.h>

#include "DebugTextTestSupport.h"
#include "IdleViewportHost.h"

// 게임 화면에 바로 그리는 자리의 시험이다(Docs/Design/ScreenCanvas 10장).

namespace rocks::ui::show_player_screens_tests {

namespace {

constexpr uint32 PlayerCount = 2;

// 플레이어마다 Element 하나를 돌려주고, 불린 값을 적는 drawer다.
class RecordingDrawer final : public PlayerScreenDrawer {
public:
    explicit RecordingDrawer(Allocator& allocator) noexcept {
        for (auto& element : elements) {
            auto made = SharedPtr<Overlay>::TryMake(allocator, allocator);
            REQUIRE(made);
            element = Move(made.Value());
        }
    }

    Result<SharedPtr<Element>>
    DrawPlayerScreen(const ScreenDrawContext& context) noexcept override {
        ++calls;
        lastOrigin = context.view.origin;
        lastHasShaper = static_cast<bool>(context.shaper);
        if (!removed.IsNull()) {
            CHECK(context.viewport.RemovePlayerLayer(removed));
            removed = {};
        }

        if (detachFrom != nullptr) {
            CHECK(detachFrom->SetScreenDrawer(nullptr));
        }

        if (context.playerIndex == failing) {
            return Result<SharedPtr<Element>>::Failure(ErrorCode::Unsupported);
        }

        return Result<SharedPtr<Element>>::Success(
            empty ? SharedPtr<Element>{} : SharedPtr<Element>(elements[context.playerIndex]));
    }

    SharedPtr<Overlay> elements[PlayerCount];
    uint32 calls = 0;
    Vec3d lastOrigin{};
    bool lastHasShaper = false;
    bool empty = false;
    uint32 failing = PlayerCount;
    // 불리는 동안 빼는 플레이어와, 스스로 떨어질 Subsystem이다.
    ObjectHandle removed;
    WorldWidgetSubsystem* detachFrom = nullptr;
};

// 플레이어 둘의 게임 화면과 World다.
struct ScreenBench {
    ScreenBench() noexcept
        : failing(allocator), types(allocator), modules(types, allocator), viewport(failing, host),
          drawer(allocator) {
        const WorldSubsystemType subsystems[] = {WorldWidgetSubsystem::Type()};
        WorldDesc desc;
        desc.name = "ShowPlayerScreens";
        desc.context = {0x53505343, 1};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        if (!RegisterUiWorldTypes(modules)) {
            return;
        }

        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize() || !made.Value()->BeginPlay()) {
            return;
        }

        world = Move(made.Value());
        // layer의 주인을 구분할 살아 있는 handle 둘이면 된다.
        for (ObjectHandle& player : players) {
            auto spawned = world->SpawnActor<Actor>();
            if (!spawned) {
                return;
            }

            player = spawned.Value();
        }

        ready = viewport.Create() && viewport.Resize(200, 100, 1.0f) &&
                viewport.AddPlayerLayer(players[0]) && viewport.AddPlayerLayer(players[1]) &&
                LookFrom(0, 1.0) && LookFrom(1, 2.0) && Widgets().SetScreenDrawer(&drawer);
    }

    ~ScreenBench() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    bool LookFrom(uint32 player, double x) noexcept {
        WorldWidgetPlayerView view;
        view.origin = Vec3d(x, 0.0, 0.0);
        view.rectSize = Vec2(200.0f, 100.0f);
        return Widgets().SetPlayerView(player, view).IsOk();
    }

    WorldWidgetSubsystem& Widgets() noexcept {
        return *world->GetSubsystem<WorldWidgetSubsystem>();
    }

    Result<void> Show() noexcept {
        return ShowPlayerScreens(world.Get(), viewport, {});
    }

    bool Shows(uint32 player) const noexcept {
        return viewport.ScreenDrawing(players[player]).Get() == drawer.elements[player].Get();
    }

    bool IsEmpty(uint32 player) const noexcept {
        return !viewport.ScreenDrawing(players[player]);
    }

    SystemAllocator allocator;
    test::NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration modules;
    IdleViewportHost host;
    UniquePtr<World> world;
    GameViewportUi viewport;
    RecordingDrawer drawer;
    ObjectHandle players[PlayerCount];
    bool ready = false;
};

} // namespace

// 플레이어마다 자기 시점으로 한 번 부르고 돌려준 Element를 건다.
TEST(ShowPlayerScreens_DrawsEveryPlayer) {
    ScreenBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Show());
    CHECK(bench.drawer.calls == 2 && bench.drawer.lastOrigin == Vec3d(2.0, 0.0, 0.0));
    CHECK(!bench.drawer.lastHasShaper);
    CHECK(bench.Shows(0) && bench.Shows(1));

    const Element* const place = bench.drawer.elements[0]->Parent();
    REQUIRE(place != nullptr);
    CHECK(place->GetVisibility() == Visibility::HitTestInvisible);
    // 월드 위젯과 플레이어 위젯보다 아래다.
    auto widgets = bench.viewport.EnsureWorldWidgetLayer(0);
    REQUIRE(widgets);
    const Element* const stack = place->Parent();
    REQUIRE(stack != nullptr && stack->ChildCount() == 5);
    CHECK(stack->ChildAt(0) == place);
    CHECK(stack->ChildAt(2) == widgets.Value().Get());

    // 같은 Element면 자리를 바꾸지 않는다.
    REQUIRE(bench.Show());
    CHECK(bench.drawer.elements[0]->Parent() == place && place->ChildCount() == 1);

    bench.drawer.empty = true;
    REQUIRE(bench.Show());
    CHECK(bench.IsEmpty(0) && bench.IsEmpty(1) && place->ChildCount() == 0);
}

// World나 시점이나 drawer가 없으면 앞 프레임에 그린 것이 남지 않는다.
TEST(ShowPlayerScreens_ClearsWithoutWorldViewOrDrawer) {
    ScreenBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Show());
    REQUIRE(ShowPlayerScreens(nullptr, bench.viewport, {}));
    CHECK(bench.IsEmpty(0) && bench.IsEmpty(1));

    bench.Widgets().ClearPlayerView(0);
    REQUIRE(bench.Show());
    CHECK(bench.IsEmpty(0) && bench.Shows(1));

    REQUIRE(bench.Widgets().SetScreenDrawer(nullptr));
    REQUIRE(bench.Show());
    CHECK(bench.IsEmpty(1));
}

// 게임 UI를 숨기면 부르지 않고, 다시 보이면 그린다.
TEST(ShowPlayerScreens_FollowsHiddenGameUi) {
    ScreenBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Show());
    const Element* const place = bench.drawer.elements[0]->Parent();
    REQUIRE(place != nullptr);
    // 그린 뒤에 숨겨도 그 프레임부터 보이지 않는다.
    REQUIRE(bench.viewport.SetPlayerUiHidden(bench.players[0], true));
    CHECK(place->GetVisibility() == Visibility::Hidden);
    bench.drawer.calls = 0;
    REQUIRE(bench.Show());
    CHECK(bench.drawer.calls == 1 && bench.IsEmpty(0) && bench.Shows(1));

    REQUIRE(bench.viewport.SetPlayerUiHidden(bench.players[0], false));
    REQUIRE(bench.Show());
    CHECK(bench.Shows(0) && place->GetVisibility() == Visibility::HitTestInvisible);
}

// 한 플레이어가 실패하면 그 화면만 비고 오류를 돌려준다.
TEST(ShowPlayerScreens_KeepsGoingAfterAFailure) {
    ScreenBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Show());
    bench.drawer.failing = 0;
    CHECK(bench.Show().Error() == ErrorCode::Unsupported);
    CHECK(bench.IsEmpty(0) && bench.Shows(1));
}

// 그리는 동안 플레이어를 빼면 번호와 시점이 어긋난다. 남은 화면을 비우고 다음 프레임에 되살아난다.
TEST(ShowPlayerScreens_SurvivesAPlayerRemovedWhileDrawing) {
    ScreenBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Show());
    bench.drawer.removed = bench.players[0];
    bench.drawer.calls = 0;
    REQUIRE(bench.Show());
    CHECK(bench.drawer.calls == 1);
    CHECK(bench.viewport.PlayerLayerCount() == 1 && bench.IsEmpty(1));
    CHECK(bench.drawer.elements[0]->Parent() == nullptr);

    REQUIRE(bench.Show());
    CHECK(bench.viewport.ScreenDrawing(bench.players[1]).Get() == bench.drawer.elements[0].Get());
}

// 그리는 동안 스스로 떨어지면 다음 플레이어부터 비운다.
TEST(ShowPlayerScreens_StopsWhenTheDrawerDetaches) {
    ScreenBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Show());
    bench.drawer.detachFrom = &bench.Widgets();
    bench.drawer.calls = 0;
    REQUIRE(bench.Show());
    CHECK(bench.drawer.calls == 1 && bench.IsEmpty(1));
    bench.drawer.detachFrom = nullptr;
    REQUIRE(bench.Show());
    CHECK(bench.drawer.calls == 1 && bench.IsEmpty(0));
}

// World 하나에 하나만 건다.
TEST(ShowPlayerScreens_TakesOneDrawer) {
    ScreenBench bench;
    REQUIRE(bench.ready);
    RecordingDrawer other(bench.allocator);
    CHECK(bench.Widgets().SetScreenDrawer(&other).Error() == ErrorCode::Busy);
    CHECK(bench.Widgets().SetScreenDrawer(&bench.drawer));
    REQUIRE(bench.Widgets().SetScreenDrawer(nullptr));
    REQUIRE(bench.Widgets().SetScreenDrawer(&other));
    CHECK(bench.Widgets().ScreenDrawer() == &other);
    REQUIRE(bench.Widgets().SetScreenDrawer(nullptr));
}

// 자리를 만들다 할당에 실패해도 다음 프레임에 보인다.
TEST(ShowPlayerScreens_RecoversFromAllocationFailure) {
    constexpr uint64 AttemptLimit = 100;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= AttemptLimit && !finished; ++attempt) {
        ScreenBench bench;
        REQUIRE(bench.ready);
        bench.failing.FailOnAttempt(attempt);
        const Result<void> shown = bench.Show();
        finished = bench.failing.Attempts() < attempt;
        bench.failing.DisableFailure();
        CHECK(shown || shown.Error() == ErrorCode::OutOfMemory);
        CHECK(!finished || shown);
        REQUIRE(bench.Show());
        CHECK(bench.Shows(0) && bench.Shows(1));
    }

    CHECK(finished);
}

// 없는 플레이어에는 걸 수 없다.
TEST(GameViewportUi_ScreenDrawingNeedsAPlayer) {
    ScreenBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.viewport.SetScreenDrawing({}, bench.drawer.elements[0]).Error() ==
          ErrorCode::NotFound);
    CHECK(!bench.viewport.ScreenDrawing({}));
    CHECK(bench.viewport.PlayerAt(0) == bench.players[0]);
    CHECK(bench.viewport.PlayerAt(PlayerCount).IsNull());
}

} // namespace rocks::ui::show_player_screens_tests
