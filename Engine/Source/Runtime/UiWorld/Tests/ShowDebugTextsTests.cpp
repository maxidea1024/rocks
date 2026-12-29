#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Object/ObjectHandle.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWorld/DebugTextLayer.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/ShowDebugTexts.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Debug/DebugTextSource.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/World.h>

#include "DebugTextTestSupport.h"
#include "IdleViewportHost.h"

// 게임 화면의 디버그 글자 시험이다(Docs/Design/EngineRuntime 45.10절). 창은 두 플레이어의 화면이
// 가로로 나란한 400×100 픽셀이고 UI 배율은 1이다.

namespace rocks::ui::show_debug_texts_tests {

namespace {

using debug_text_layer_tests::At;
using debug_text_layer_tests::LayerShaper;
using debug_text_layer_tests::LayerView;
using debug_text_layer_tests::ViewHeight;
using debug_text_layer_tests::ViewWidth;

constexpr uint32 WindowWidth = static_cast<uint32>(ViewWidth) * 2;
constexpr uint32 WindowHeight = static_cast<uint32>(ViewHeight);
constexpr double LongSeconds = 100.0;

// 카메라 자리마다 다른 줄을 넣고 불린 자리를 적는 공급자다.
class CameraSource final : public DebugTextSource {
public:
    void DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept override {
        lastCamera = view.location;
        lastPlayer = view.player;
        ++calls;
        if (!silent) {
            out.AddLine(view.location.x < 0.0 ? leftText : StringView("right camera"));
        }

        if (viewport != nullptr) {
            CHECK(viewport->RemovePlayerLayer(removed));
            viewport = nullptr;
        }
    }

    Vec3d lastCamera{};
    uint32 lastPlayer = DebugViewNoPlayer;
    uint32 calls = 0;
    bool silent = false;
    StringView leftText = "left camera";
    // 불리는 동안 이 화면에서 removed 플레이어를 뺀다.
    GameViewportUi* viewport = nullptr;
    ObjectHandle removed;
};

// 디버그 글자가 있는 World와 플레이어 둘의 게임 화면이다. 화면은 failing allocator를 쓴다.
struct GameTextBench {
    GameTextBench() noexcept
        : failing(allocator), types(allocator), modules(types, allocator), viewport(failing, host) {
        if (!RegisterUiWorldTypes(modules)) {
            return;
        }

        const WorldSubsystemType subsystems[] = {DebugTextSubsystem::Type(),
                                                 WorldWidgetSubsystem::Type()};
        world = MakeWorld(1, Span<const WorldSubsystemType>(subsystems));
        if (!world) {
            return;
        }

        auto font = SharedPtr<LayerShaper>::TryMake(allocator, allocator);
        auto first = world->SpawnActor<Actor>();
        auto second = world->SpawnActor<Actor>();
        if (!font || !first || !second) {
            return;
        }

        shaper = font.Value();
        // layer의 열쇠로만 쓰는 handle이다.
        players[0] = first.Value();
        players[1] = second.Value();
        ready = viewport.Create() && viewport.Resize(WindowWidth, WindowHeight, 1.0f) &&
                viewport.AddPlayerLayer(players[0]) && viewport.AddPlayerLayer(players[1]) &&
                LookFrom(0, Vec3d(-1.0, 0.0, 0.0)) && LookFrom(1, Vec3d(1.0, 0.0, 0.0));
    }

    ~GameTextBench() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    // 시작한 World다. 실패하면 null이다. 부르는 쪽이 Shutdown한다.
    UniquePtr<World> MakeWorld(uint64 id, Span<const WorldSubsystemType> subsystems) noexcept {
        WorldDesc desc;
        desc.name = "ShowDebugTexts";
        desc.context = {0x53445458, id};
        desc.subsystems = subsystems;
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        const bool started = made && made.Value()->Initialize() && made.Value()->BeginPlay();
        return started ? Move(made.Value()) : UniquePtr<World>{};
    }

    // player의 화면은 창의 왼쪽이나 오른쪽 절반이다.
    bool LookFrom(uint32 player, const Vec3d& origin) noexcept {
        const DebugTextView screen = LayerView();
        WorldWidgetPlayerView view;
        view.viewProjection = screen.viewProjection;
        view.origin = origin;
        view.rectMin = Vec2(static_cast<float>(player) * ViewWidth, 0.0f);
        view.rectSize = screen.rectSize;
        return world->GetSubsystem<WorldWidgetSubsystem>()->SetPlayerView(player, view).IsOk();
    }

    DebugTextSubsystem& Texts() noexcept {
        return *world->GetSubsystem<DebugTextSubsystem>();
    }

    bool Add(const Vec3d& location, StringView text, double seconds) noexcept {
        return AddTo(*world, location, text, seconds);
    }

    static bool AddTo(World& target, const Vec3d& location, StringView text,
                      double seconds) noexcept {
        DebugTextOptions options;
        options.duration = seconds;
        return target.GetSubsystem<DebugTextSubsystem>()->Add(location, text, options).IsOk();
    }

    // 호스트가 준 글꼴이다.
    FontStyle font{.typeface = Typeface::Light};

    Result<void> Show() noexcept {
        return ShowDebugTexts(world.Get(), viewport, shaper, font);
    }

    // player의 화면에 보이는 글이다. Element가 없으면 아무것도 보이지 않는 것이다.
    bool Shows(uint32 player, std::initializer_list<const char*> expected) const noexcept {
        const auto layer = viewport.DebugTextLayerAt(player);
        if (!layer) {
            return expected.size() == 0;
        }

        if (layer->Items().Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const char* text : expected) {
            if (layer->Items()[index++].label->GetText() != StringView(text)) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    test::NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration modules;
    IdleViewportHost host;
    UniquePtr<World> world;
    SharedPtr<LayerShaper> shaper;
    GameViewportUi viewport;
    ObjectHandle players[2];
    bool ready = false;
};

} // namespace

// 같은 글자가 플레이어마다 자기 화면 자리에, 공급자의 글자는 플레이어의 카메라로 보인다.
TEST(ShowDebugTexts_DrawsEveryPlayersOwnView) {
    GameTextBench bench;
    REQUIRE(bench.ready);
    CameraSource source;
    REQUIRE(bench.Texts().AddSource(source));
    REQUIRE(bench.Add(At(0.0, 0.0), "world", LongSeconds));
    REQUIRE(bench.Show());
#if ROCKS_DEBUG_DRAWING
    REQUIRE(bench.Shows(0, {"world", "left camera"}));
    REQUIRE(bench.Shows(1, {"world", "right camera"}));
    CHECK(source.calls == 2 && source.lastCamera == Vec3d(1.0, 0.0, 0.0));
    CHECK(source.lastPlayer == 1);
#else
    REQUIRE(bench.Shows(0, {"world"}) && bench.Shows(1, {"world"}));
    CHECK(source.calls == 0);
#endif
    CHECK(bench.shaper->lastStyle.typeface == Typeface::Light);
    CHECK(bench.viewport.DebugTextLayerAt(0)->Items()[0].position == Vec2(100.0f, 50.0f));
    CHECK(bench.viewport.DebugTextLayerAt(1)->Items()[0].position ==
          Vec2(ViewWidth + 100.0f, 50.0f));

    // UI 배율이 바뀌어도 같은 픽셀에 있다.
    REQUIRE(bench.viewport.Resize(WindowWidth, WindowHeight, 2.0f));
    REQUIRE(bench.Show());
    CHECK(bench.viewport.DebugTextLayerAt(0)->Items()[0].position == Vec2(50.0f, 25.0f));
    REQUIRE(bench.Texts().RemoveSource(source));
}

// 한 프레임짜리 글자도 모든 화면에 보인 뒤에 빠진다.
TEST(ShowDebugTexts_ExpiresTextAfterEveryScreen) {
    GameTextBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(At(0.0, 0.0), "once", 0.0));
    REQUIRE(bench.Show());
    CHECK(bench.Shows(0, {"once"}) && bench.Shows(1, {"once"}));
    CHECK(bench.Texts().Texts().IsEmpty());
    REQUIRE(bench.Show());
    CHECK(bench.Shows(0, {}) && bench.Shows(1, {}));
}

// 디버그 글자는 화면 위젯과 월드 위젯보다 아래에 쌓이고 포인터를 받지 않는다. 보일 글자가 생기기
// 전에는 Element를 만들지 않는다.
TEST(ShowDebugTexts_StaysBelowPlayerWidgets) {
    GameTextBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Show());
    CHECK(!bench.viewport.DebugTextLayerAt(0) && !bench.viewport.DebugTextLayerAt(1));

    auto widgets = bench.viewport.EnsureWorldWidgetLayer(1);
    REQUIRE(widgets);
    REQUIRE(bench.Add(At(0.0, 0.0), "world", LongSeconds));
    REQUIRE(bench.Show());
    const auto layer = bench.viewport.DebugTextLayerAt(1);
    REQUIRE(layer);
    CHECK(layer->GetVisibility() == Visibility::HitTestInvisible);
    const Element* const stack = layer->Parent();
    REQUIRE(stack != nullptr && stack->ChildCount() == 5);
    // 앞이 아래다: 디버그 글자 둘, 월드 위젯 canvas, 플레이어 layer 둘.
    CHECK(stack->ChildAt(0) == bench.viewport.DebugTextLayerAt(0).Get());
    CHECK(stack->ChildAt(1) == layer.Get());
    CHECK(stack->ChildAt(2) == widgets.Value().Get());
    CHECK(stack->ChildAt(3) == bench.viewport.PlayerLayerAt(0).Get());
}

// 시점이 없는 플레이어, World가 없는 화면, 글자가 없어진 화면은 비운다.
TEST(ShowDebugTexts_ClearsScreensWithNothingToShow) {
    GameTextBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(At(0.0, 0.0), "world", LongSeconds));
    REQUIRE(bench.Show());
    REQUIRE(bench.Shows(0, {"world"}) && bench.Shows(1, {"world"}));

    bench.world->GetSubsystem<WorldWidgetSubsystem>()->ClearPlayerView(0);
    REQUIRE(bench.Show());
    CHECK(bench.Shows(0, {}) && bench.Shows(1, {"world"}));

    REQUIRE(ShowDebugTexts(nullptr, bench.viewport, bench.shaper));
    CHECK(bench.Shows(1, {}));

    REQUIRE(bench.Show());
    REQUIRE(bench.Shows(1, {"world"}));
    bench.Texts().Clear();
    REQUIRE(bench.Show());
    CHECK(bench.Shows(1, {}));
}

// 글꼴 서비스가 없으면 보일 글자가 있을 때만 알리고, 그 글자는 보이지 않은 것으로 남는다.
TEST(ShowDebugTexts_ReportsMissingFonts) {
    GameTextBench bench;
    REQUIRE(bench.ready);
    const SharedPtr<TextShaper> none;
    CHECK(ShowDebugTexts(bench.world.Get(), bench.viewport, none));

    REQUIRE(bench.Add(At(0.0, 0.0), "first", LongSeconds));
    REQUIRE(bench.Show());
    REQUIRE(bench.Add(At(0.0, 20.0), "once", 0.0));
    CHECK(ShowDebugTexts(bench.world.Get(), bench.viewport, none).Error() == ErrorCode::NotReady);
    CHECK(bench.Shows(0, {}) && bench.Shows(1, {}));
    CHECK(bench.Texts().Texts().Size() == 2);

    REQUIRE(bench.Show());
    CHECK(bench.Shows(0, {"first", "once"}) && bench.Shows(1, {"first", "once"}));
}

// 셰이핑하지 못한 글자만 빠지고 첫 오류를 돌려준다.
TEST(ShowDebugTexts_KeepsGoingAfterAFailure) {
    GameTextBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(At(0.0, 0.0), "refused", LongSeconds));
    REQUIRE(bench.Add(At(0.0, 20.0), "good", LongSeconds));
    CHECK(bench.Show().Error() == ErrorCode::Unsupported);
    CHECK(bench.Shows(0, {"good"}) && bench.Shows(1, {"good"}));
}

#if ROCKS_DEBUG_DRAWING
// 한 플레이어에서만 실패해도 다른 플레이어에는 보이고, 시간은 그대로 흐른다.
TEST(ShowDebugTexts_ReportsOneFailingPlayer) {
    GameTextBench bench;
    REQUIRE(bench.ready);
    CameraSource source;
    source.leftText = "refused";
    REQUIRE(bench.Texts().AddSource(source));
    REQUIRE(bench.Add(At(0.0, 0.0), "once", 0.0));
    CHECK(bench.Show().Error() == ErrorCode::Unsupported);
    CHECK(bench.Shows(0, {"once"}) && bench.Shows(1, {"once", "right camera"}));
    CHECK(bench.Texts().Texts().IsEmpty());
    REQUIRE(bench.Texts().RemoveSource(source));
}
#endif

// 화면을 다른 World로 바꾸면 앞 World의 글자가 남지 않는다. 시점을 받는 Subsystem이 없는 World는
// 보일 글자가 있을 때 알린다.
TEST(ShowDebugTexts_FollowsTheWorldOnScreen) {
    GameTextBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(At(0.0, 0.0), "first world", LongSeconds));
    REQUIRE(bench.Show());

    const WorldSubsystemType both[] = {DebugTextSubsystem::Type(), WorldWidgetSubsystem::Type()};
    auto next = bench.MakeWorld(2, Span<const WorldSubsystemType>(both));
    REQUIRE(next);
    const WorldWidgetPlayerView view =
        *bench.world->GetSubsystem<WorldWidgetSubsystem>()->PlayerView(0);
    REQUIRE(next->GetSubsystem<WorldWidgetSubsystem>()->SetPlayerView(0, view));
    REQUIRE(GameTextBench::AddTo(*next, At(0.0, 0.0), "next world", LongSeconds));
    CHECK(ShowDebugTexts(next.Get(), bench.viewport, bench.shaper));
    CHECK(bench.Shows(0, {"next world"}) && bench.Shows(1, {}));
    REQUIRE(next->Shutdown());

    const WorldSubsystemType textOnly[] = {DebugTextSubsystem::Type()};
    auto viewless = bench.MakeWorld(3, Span<const WorldSubsystemType>(textOnly));
    REQUIRE(viewless);
    CHECK(ShowDebugTexts(viewless.Get(), bench.viewport, bench.shaper));
    CHECK(bench.Shows(0, {}));
    REQUIRE(GameTextBench::AddTo(*viewless, At(0.0, 0.0), "lost", LongSeconds));
    CHECK(ShowDebugTexts(viewless.Get(), bench.viewport, bench.shaper).Error() ==
          ErrorCode::NotReady);
    REQUIRE(viewless->Shutdown());

    const WorldSubsystemType viewOnly[] = {WorldWidgetSubsystem::Type()};
    auto textless = bench.MakeWorld(4, Span<const WorldSubsystemType>(viewOnly));
    REQUIRE(textless);
    REQUIRE(bench.Show());
    REQUIRE(bench.Shows(0, {"first world"}));
    CHECK(ShowDebugTexts(textless.Get(), bench.viewport, bench.shaper));
    CHECK(bench.Shows(0, {}) && bench.Shows(1, {}));
    REQUIRE(textless->Shutdown());
}

// 화면의 어느 할당이 실패해도 다음 프레임에 되살아난다. 한 프레임짜리 글자도 놓치지 않는다.
TEST(ShowDebugTexts_RecoversFromAllocationFailure) {
    constexpr uint64 AttemptLimit = 200;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= AttemptLimit && !finished; ++attempt) {
        GameTextBench bench;
        REQUIRE(bench.ready);
        REQUIRE(bench.Add(At(0.0, 0.0), "once", 0.0));
        bench.failing.FailOnAttempt(attempt);
        const Result<void> shown = bench.Show();
        finished = bench.failing.Attempts() < attempt;
        bench.failing.DisableFailure();
        CHECK(shown || shown.Error() == ErrorCode::OutOfMemory);
        CHECK(!finished || shown);
        if (!shown) {
            REQUIRE(bench.Show());
        }

        CHECK(bench.Shows(0, {"once"}) && bench.Shows(1, {"once"}));
        CHECK(bench.Texts().Texts().IsEmpty());
    }

    CHECK(finished);
}

// 글꼴을 읽는 동안에는 시간을 재지 않아, 한 프레임짜리 글자도 글꼴이 준비된 뒤에 한 번 보인다.
TEST(ShowDebugTexts_KeepsTextsUntilTheFontIsReady) {
    GameTextBench bench;
    REQUIRE(bench.ready);
    bench.shaper->pending = true;
    REQUIRE(bench.Add(At(0.0, 0.0), "once", 0.0));
    REQUIRE(bench.Show());
    REQUIRE(bench.Show());
    CHECK(bench.Texts().Texts().Size() == 1);

    bench.shaper->pending = false;
    ++bench.shaper->generation;
    REQUIRE(bench.Show());
    CHECK(bench.Shows(0, {"once"}) && bench.Shows(1, {"once"}));
    CHECK(bench.Texts().Texts().IsEmpty());
}

// 플레이어가 빠지면 그 Element도 사라지고, 남은 플레이어는 당겨진 번호의 시점으로 보인다.
TEST(ShowDebugTexts_FollowsRemovedPlayers) {
    GameTextBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(At(0.0, 0.0), "world", LongSeconds));
    REQUIRE(bench.Show());
    const auto kept = bench.viewport.DebugTextLayerAt(1);
    const auto gone = bench.viewport.DebugTextLayerAt(0);
    REQUIRE(bench.viewport.RemovePlayerLayer(bench.players[0]));
    CHECK(gone->Parent() == nullptr);
    CHECK(bench.viewport.DebugTextLayerAt(0).Get() == kept.Get());
    REQUIRE(bench.Show());
    REQUIRE(bench.Shows(0, {"world"}));
    CHECK(kept->Items()[0].position == Vec2(100.0f, 50.0f));
    CHECK(!bench.viewport.DebugTextLayerAt(1));
}

#if ROCKS_DEBUG_DRAWING
// 공급자가 부르는 동안 플레이어를 빼면 시점이 번호와 어긋난다. 그 프레임에는 남은 화면을 비운다.
TEST(ShowDebugTexts_ClearsWhenASourceRemovesAPlayer) {
    GameTextBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(At(0.0, 0.0), "world", LongSeconds));
    REQUIRE(bench.Show());
    CameraSource source;
    source.silent = true;
    source.viewport = &bench.viewport;
    source.removed = bench.players[0];
    REQUIRE(bench.Texts().AddSource(source));
    CHECK(bench.Show());
    CHECK(source.calls == 1);
    REQUIRE(bench.viewport.PlayerLayerCount() == 1);
    CHECK(bench.Shows(0, {}));
    REQUIRE(bench.Show());
    CHECK(bench.Shows(0, {"world"}));

    source.viewport = &bench.viewport;
    source.removed = bench.players[1];
    CHECK(bench.Show());
    CHECK(bench.viewport.PlayerLayerCount() == 0);
    CHECK(bench.Show());
    REQUIRE(bench.Texts().RemoveSource(source));
}
#endif

} // namespace rocks::ui::show_debug_texts_tests
