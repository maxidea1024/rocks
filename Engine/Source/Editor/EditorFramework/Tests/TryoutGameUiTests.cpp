#include "../../EditorBackend/Tests/TryoutSessionTestSupport.h"
#include "../Private/Tryout/TryoutGameScreen.h"

#include <Base/Compiler.h>
#include <Gameplay/GameInstanceClient.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/PlayerScreenUi.h>

// Tryout 게임 UI 그림 시험이다(Docs/Design/RocksStrata 53.5a절): 화면 크기의 텍스처에 그리는 pass
// 하나, 장면이 없어도 화면 위에 보임, 크기를 바꾸면 같은 텍스처의 크기가 바뀜, 화면이 접혀 있으면
// 그리지 않음, 렌더러가 없으면 입력만 받음, 끝나면 텍스처가 남지 않음.
#if ROCKS_WITH_EDITOR_DATA

namespace tryout_game_ui_tests_file {

using namespace rocks;
using namespace rocks::tryout_session_test;
using asset_test::AssetEnv;
using editor::TryoutGameScreen;
using editor::TryoutGameUiArgs;
using editor::TryoutSession;
using editor::TryoutStartArgs;
using editor::TryoutState;

namespace {

constexpr uint32 GameUiSessionId = 5360;
constexpr Vec2 FirstSize{320.0f, 180.0f};
constexpr Vec2 SecondSize{200.0f, 400.0f};
constexpr LinearColor BadgeColor{0.0f, 1.0f, 0.0f, 1.0f};

const EngineSubsystemType EngineTypes[] = {
    MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi")};
const LocalPlayerSubsystemType PlayerTypes[] = {
    MakeSubsystemType<LocalPlayerSubsystem, PlayerScreenUi>("PlayerScreenUi")};

// 게임 화면을 연 세션이다. 세션이 화면보다 먼저 부서진다(Engine이 hook을 가리킨다).
struct GameUiRig {
    explicit GameUiRig(bool withRenderer) noexcept
        : scene(env), renderer(env.allocator), buffer(env.allocator),
          screen(env.allocator, {.ui = {.renderer = withRenderer ? &renderer : nullptr}}),
          session(env.allocator) {
    }

    ~GameUiRig() {
        End();
    }

    bool Start() noexcept {
        if (!env.Ready() || !scene.ready || !group.held) {
            return false;
        }

        TryoutStartArgs args = SessionArgs(GameUiSessionId);
        args.hooks = &screen;
        args.subsystems = EngineTypes;
        args.game.localPlayerSubsystems = PlayerTypes;
        TryoutLevelBody body(env.allocator);
        return scene.Copy(body) && session.Start(Move(args), Move(body)) &&
               session.State() == TryoutState::Running && screen.Open(*session.Client()) && Frame();
    }

    bool Frame() noexcept {
        const bool stepped = session.Step().IsOk();
        screen.Update(*session.Client());
        return stepped;
    }

    // 창이 하는 차례다: 배치하고 게임 UI를 쌓는다.
    bool Draw(Vec2 size) noexcept {
        buffer.Clear();
        const bool arranged = screen.View()->Arrange(ui::Geometry::Root(size, {})).IsOk();
        screen.DrawUi(*session.Client(), buffer);
        return arranged;
    }

    void End() noexcept {
        buffer.Clear();
        screen.Close();
        if (session.State() == TryoutState::Running) {
            session.RequestStop();
            CHECK(session.Step().IsOk());
        }
    }

    AssetEnv env;
    EditScene scene;
    EngineGroupHold group;
    ui::NullUiRenderer renderer;
    ui::UiDrawBuffer buffer;
    TryoutGameScreen screen;
    TryoutSession session;
};

// 게임이 화면 전체에 놓은 상자다.
bool AddBadge(GameUiRig& rig) noexcept {
    auto image = SharedPtr<ui::Image>::TryMake(rig.env.allocator, rig.env.allocator);
    ui::Brush brush;
    brush.tint = BadgeColor;
    return image && image.Value()->SetBrush(brush) &&
           rig.screen.Input().Viewport()->FullScreenLayer()->TryAddSlot(
               image.Value(), {.anchorMax = Vec2(1.0f, 1.0f), .offset = Vec4()});
}

} // namespace

TEST(TryoutGameUi_DrawsOverTheGameView) {
    GameUiRig rig(true);
    REQUIRE(rig.Start());
    REQUIRE(rig.screen.Input().Viewport() != nullptr);
    REQUIRE(AddBadge(rig));

    REQUIRE(rig.Draw(FirstSize));
    const ui::UiTextureId texture = rig.screen.View()->GameUi();
    REQUIRE(!texture.IsNull());
    REQUIRE(rig.buffer.Passes().Size() == 1);
    const ui::UiSurfacePass& pass = rig.buffer.Passes()[0];
    CHECK(pass.target == texture);
    CHECK(static_cast<float>(pass.width) == FirstSize.x &&
          static_cast<float>(pass.height) == FirstSize.y);
    CHECK(pass.clear.a == 0.0f);
    const auto described = rig.renderer.DescribeTexture(texture);
    REQUIRE(described);
    // 투명 바탕에 그린 그림은 알파가 이미 곱해져 있다.
    CHECK(described.Value().sampling == ui::UiTextureSampling::Premultiplied);
    CHECK(described.Value().format == ui::UiRenderTargetFormat(ui::UiTargetBlendSpace::Gamma));

    // 장면이 아직 없어도 검은 바탕 위에 게임 UI가 보인다.
    ui::PaintList list(rig.env.allocator);
    REQUIRE(rig.screen.View()->OnPaint(list, 0));
    REQUIRE(list.Boxes().Size() == 2);
    CHECK(list.Boxes()[1].resource == texture);

    // 크기를 바꾸면 같은 텍스처를 고쳐 쓴다.
    REQUIRE(rig.Draw(SecondSize));
    CHECK(rig.screen.View()->GameUi() == texture);
    REQUIRE(rig.buffer.Passes().Size() == 1);
    CHECK(static_cast<float>(rig.buffer.Passes()[0].width) == SecondSize.x &&
          static_cast<float>(rig.buffer.Passes()[0].height) == SecondSize.y);
    const auto resized = rig.renderer.DescribeTexture(texture);
    REQUIRE(resized);
    CHECK(static_cast<float>(resized.Value().width) == SecondSize.x);

    // 화면이 접히면 쌓지 않는다.
    REQUIRE(rig.Draw(Vec2()));
    CHECK(rig.buffer.Passes().Size() == 0);

    rig.End();
    CHECK(rig.renderer.LiveTextures() == 0);
}

TEST(TryoutGameUi_StaysHiddenWithoutARenderer) {
    GameUiRig rig(false);
    REQUIRE(rig.Start());
    REQUIRE(rig.screen.Input().Viewport() != nullptr);
    REQUIRE(AddBadge(rig));
    REQUIRE(rig.Draw(FirstSize));
    CHECK(rig.screen.View()->GameUi().IsNull());
    CHECK(rig.buffer.Passes().Size() == 0);
}

// 세션이 도는 동안 화면만 닫아도 놓은 텍스처를 그리지 않는다.
TEST(TryoutGameUi_ClosedScreenDrawsNothing) {
    GameUiRig rig(true);
    REQUIRE(rig.Start());
    REQUIRE(rig.Draw(FirstSize));
    const SharedPtr<editor::TryoutGameView> view = rig.screen.View();
    REQUIRE(!view->GameUi().IsNull());
    rig.buffer.Clear();
    rig.screen.Close();
    CHECK(view->GameUi().IsNull());
    rig.screen.DrawUi(*rig.session.Client(), rig.buffer);
    CHECK(rig.buffer.Passes().Size() == 0);
}

} // namespace tryout_game_ui_tests_file
#endif
