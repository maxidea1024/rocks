#include "../../EditorBackend/Tests/TryoutSessionTestSupport.h"
#include "../Private/Tryout/TryoutGameScreen.h"
#include "../../../Runtime/UiWorld/Tests/FixedTextShaper.h"
#include "../../../Runtime/UiWorld/Tests/IdleViewportHost.h"

#include <Base/Compiler.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/TryoutViewports.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Assets/UiAssetResolver.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/PlayerScreenUi.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// Tryout 게임 UI 그림 시험이다(Docs/Design/RocksStrata 53.5a절): 화면 크기의 텍스처에 그리는 pass
// 하나, 장면이 없어도 화면 위에 보임, 크기를 바꾸면 같은 텍스처의 크기가 바뀜, 화면이 접혀 있으면
// 그리지 않음, 렌더러가 없으면 입력만 받음, 끝나면 텍스처가 남지 않음, 게임 위젯이 셸의 글꼴과 에셋
// 해석기를 씀, 월드 공간 위젯을 자기 텍스처에 그리고 World가 끝나면 놓음, 맵을 옮기면 새 World의
// 월드 위젯이 화면에 이어짐, 조종을 놓은 동안 편집 카메라에 보이는 월드 위젯만 그림, 세션을 다시
// 시작해도 그림.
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
constexpr Vec2 PanelSize{40.0f, 20.0f};
constexpr LinearColor BadgeColor{0.0f, 1.0f, 0.0f, 1.0f};

const EngineSubsystemType EngineTypes[] = {
    MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi")};
const LocalPlayerSubsystemType PlayerTypes[] = {
    MakeSubsystemType<LocalPlayerSubsystem, PlayerScreenUi>("PlayerScreenUi")};

// 키 하나를 텍스처 하나로 푸는 해석기다.
class OneTextureAssets final : public ui::UiAssetResolver {
public:
    OneTextureAssets(Allocator& allocator, ui::UiTextureId texture) noexcept
        : UiAssetResolver(allocator), texture_(texture) {
    }

    ~OneTextureAssets() noexcept override {
        ShutdownLifetime();
    }

    ui::UiAssetState Find(ui::UiAssetKey) const noexcept override {
        ui::UiAssetState state;
        state.status = ui::UiAssetStatus::Ready;
        state.kind = ui::UiAssetKind::Texture;
        state.texture = texture_;
        state.size = Vec2(1.0f, 1.0f);
        return state;
    }

    Result<SharedPtr<ui::MaterialBrush>> CreateDynamicMaterial(ui::UiAssetKey) noexcept override {
        return Result<SharedPtr<ui::MaterialBrush>>::Failure(ErrorCode::InvalidArgument);
    }

    uint64 Revision() const noexcept override {
        return 1;
    }

protected:
    Result<void> OnAcquire(ui::UiAssetKey) noexcept override {
        return Result<void>::Success();
    }

    void OnRelease(ui::UiAssetKey) noexcept override {
    }

private:
    ui::UiTextureId texture_;
};

// 조종을 놓을 수 있는 레벨 viewport 자리다. 편집 화면은 월드의 x·y를 그대로 clip 자리로 본다.
class EjectedViewSlot final : public editor::TryoutViewportSlot {
public:
    Result<void> ShowTryoutView(const SharedPtr<ui::Element>&,
                                const SharedPtr<ui::Element>&) noexcept override {
        return Result<void>::Success();
    }

    void HideTryoutView() noexcept override {
    }

    bool CanEjectTryoutView() const noexcept override {
        return true;
    }

    Optional<editor::TryoutEjectedView> EjectedView() const noexcept override {
        return hasView ? Optional<editor::TryoutEjectedView>(editor::TryoutEjectedView{
                             .element = element.Get(), .size = IntVec2(64, 32)})
                       : Optional<editor::TryoutEjectedView>();
    }

    SharedPtr<ui::Element> element;
    bool hasView = true;
};

// 게임 화면을 연 세션이다. 세션이 화면보다 먼저 부서진다(Engine이 hook을 가리킨다).
struct GameUiRig {
    explicit GameUiRig(bool withRenderer) noexcept
        : scene(env), renderer(env.allocator), buffer(env.allocator), shaper(MakeShaper()),
          picture(MakePicture()), assets(env.allocator, picture), viewports(env.allocator),
          screen(env.allocator, {.viewports = &viewports,
                                 .ui = {.renderer = withRenderer ? &renderer : nullptr,
                                        .assets = &assets,
                                        .shaper = shaper}}) {
    }

    ~GameUiRig() {
        End();
        viewports.Remove(slot);
        renderer.ReleaseTexture(picture);
    }

    SharedPtr<ui::TextShaper> MakeShaper() noexcept {
        auto made = SharedPtr<ui::FixedTextShaper>::TryMake(env.allocator, env.allocator);
        return made ? SharedPtr<ui::TextShaper>(Move(made.Value())) : SharedPtr<ui::TextShaper>();
    }

    // 게임 위젯의 에셋 그림이다.
    ui::UiTextureId MakePicture() noexcept {
        const uint8 pixel[4] = {255, 255, 255, 255};
        auto made = renderer.CreateTexture({.width = 1, .height = 1}, pixel);
        return made ? made.Value() : ui::UiTextureId{};
    }

    bool Start() noexcept {
        if (!env.Ready() || !scene.ready || !group.held || !shaper || picture.IsNull()) {
            return false;
        }

        if (viewports.Count() == 0) {
            auto element = SharedPtr<ui::Image>::TryMake(env.allocator, env.allocator);
            if (!element || !viewports.Add(slot)) {
                return false;
            }

            slot.element = Move(element.Value());
        }

        // 끝난 세션은 다시 시작하지 않는다. 셸처럼 새로 만든다.
        auto fresh = UniquePtr<TryoutSession>::TryMake(env.allocator, env.allocator);
        if (!fresh) {
            return false;
        }

        session = Move(fresh.Value());
        TryoutStartArgs args = SessionArgs(GameUiSessionId);
        args.hooks = &screen;
        args.subsystems = EngineTypes;
        args.game.localPlayerSubsystems = PlayerTypes;
        args.game.worldSubsystems = Span<const WorldSubsystemType>(&worldWidgets, 1);
        TryoutLevelBody body(env.allocator);
        return scene.Copy(body) && session->Start(Move(args), Move(body)) &&
               session->State() == TryoutState::Running && screen.Open(*session->Client()) &&
               Frame();
    }

    bool Frame() noexcept {
        const bool stepped = session->Step().IsOk();
        screen.Update(*session->Client());
        return stepped;
    }

    // 창이 하는 차례다: 배치하고 게임 UI를 쌓는다.
    bool Draw(Vec2 size) noexcept {
        buffer.Clear();
        const bool arranged = screen.View()->Arrange(ui::Geometry::Root(size, {})).IsOk();
        screen.DrawUi(*session->Client(), buffer);
        return arranged;
    }

    void End() noexcept {
        buffer.Clear();
        screen.Close();
        if (session && session->State() == TryoutState::Running) {
            session->RequestStop();
            CHECK(session->Step().IsOk());
        }
    }

    AssetEnv env;
    EditScene scene;
    EngineGroupHold group;
    ui::NullUiRenderer renderer;
    ui::UiDrawBuffer buffer;
    SharedPtr<ui::TextShaper> shaper;
    ui::UiTextureId picture;
    OneTextureAssets assets;
    WorldSubsystemType worldWidgets = ui::WorldWidgetSubsystem::Type();
    EjectedViewSlot slot;
    editor::TryoutViewports viewports;
    TryoutGameScreen screen;
    UniquePtr<TryoutSession> session;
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

World* CurrentWorld(GameUiRig& rig) noexcept {
    World* world = nullptr;
    (void)rig.session->Client()->WithInstance(
        [&world](GameInstance& instance) noexcept { world = instance.CurrentWorld(); });
    return world;
}

// 월드 공간에 놓은 빈 위젯이다. 실패하면 null 핸들이다.
ObjectHandle AddWorldPanel(World& world) noexcept {
    auto actor = world.SpawnActor<Actor>();
    auto added = actor ? world.AddComponent<ui::WorldWidgetComponent>(actor.Value())
                       : Result<ObjectHandle>::Failure(actor.Error());
    const bool ready =
        added &&
        world.With<ui::WorldWidgetComponent>(
            added.Value(), [](ui::WorldWidgetComponent& panel) noexcept {
                auto sized = panel.SetDrawSize(PanelSize);
                return sized ? panel.SetWidgetClass(ClassRef<ui::UserWidget>::Of<ui::UserWidget>())
                             : Move(sized);
            });
    return ready ? added.Value() : ObjectHandle{};
}

// 그 대상에 그리는 pass 수다.
usize PassesInto(const GameUiRig& rig, ui::UiTextureId target) noexcept {
    usize count = 0;
    for (const ui::UiSurfacePass& pass : rig.buffer.Passes()) {
        count += pass.target == target ? 1 : 0;
    }

    return count;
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

    // 남은 텍스처는 시험이 만든 그림 하나다.
    rig.End();
    CHECK(rig.renderer.LiveTextures() == 1);
}

// 게임 위젯은 셸의 글꼴을 받고(붙는 화면에 주는 규칙은 UiWorld 시험이 본다), 에셋 그림은 셸의
// 해석기로 그린다.
TEST(TryoutGameUi_GameWidgetsUseTheShellFontAndAssets) {
    GameUiRig rig(true);
    REQUIRE(rig.Start());
    GameViewportUi* viewport = rig.screen.Input().Viewport();
    REQUIRE(viewport != nullptr);
    auto image = SharedPtr<ui::Image>::TryMake(rig.env.allocator, rig.env.allocator);
    REQUIRE(image);
    image.Value()->SetAssetBrush(ui::UiAssetKey{Guid{1, 2}});
    REQUIRE(viewport->FullScreenLayer()->TryAddSlot(
        image.Value(), {.anchorMax = Vec2(1.0f, 1.0f), .offset = Vec4()}));

    auto* viewports = rig.session->GetEngine()->GetSubsystem<GameViewportUiSubsystem>();
    REQUIRE(viewports != nullptr);
    CHECK(viewports->TextShaper().Get() == rig.shaper.Get());
    REQUIRE(rig.Draw(FirstSize));
    REQUIRE(rig.buffer.Passes().Size() == 1);
    bool pictureDrawn = false;
    for (const ui::DrawCommand& command : rig.buffer.Passes()[0].content->Commands()) {
        pictureDrawn = pictureDrawn || command.resource == rig.picture;
    }

    CHECK(pictureDrawn);
}

// 맵을 옮기면 새 World의 월드 위젯이 같은 화면에 이어진다.
TEST(TryoutGameUi_MapMoveReattachesWorldWidgets) {
    GameUiRig rig(true);
    REQUIRE(rig.Start());
    REQUIRE(rig.Draw(FirstSize));
    const auto current = [&rig]() noexcept {
        World* world = nullptr;
        (void)rig.session->Client()->WithInstance(
            [&world](GameInstance& instance) noexcept { world = instance.CurrentWorld(); });
        return world != nullptr ? world->GetSubsystem<ui::WorldWidgetSubsystem>() : nullptr;
    };
    // 붙은 World는 다른 화면을 받지 않는다.
    IdleViewportHost host;
    GameViewportUi other(rig.env.allocator, host);
    REQUIRE(other.Create());
    REQUIRE(current() != nullptr);
    CHECK(current()->AttachViewport(other).Error() == ErrorCode::Busy);

    REQUIRE(rig.session->Client()->WithInstance([](GameInstance& instance) noexcept {
        MapDesc next;
        next.name = "Next";
        return instance.OpenWorld(next);
    }));
    REQUIRE(rig.Frame());
    REQUIRE(rig.Draw(FirstSize));
    REQUIRE(current() != nullptr);
    CHECK(current()->AttachViewport(other).Error() == ErrorCode::Busy);
    CHECK(!rig.screen.View()->GameUi().IsNull());
}

// 월드 공간 위젯은 게임 화면의 그림이 아니라 자기 텍스처에 그린다. 글리프 그림이 바뀌면 다시
// 그리고, 세션이 끝나면 텍스처를 놓는다.
TEST(TryoutGameUi_DrawsWorldWidgetsIntoTheirOwnTextures) {
    GameUiRig rig(true);
    REQUIRE(rig.Start());
    World* const world = CurrentWorld(rig);
    REQUIRE(world != nullptr);
    const ObjectHandle panel = AddWorldPanel(*world);
    REQUIRE(!panel.IsNull());
    const auto* widgets = world->GetSubsystem<ui::WorldWidgetSubsystem>();
    REQUIRE(widgets != nullptr);

    REQUIRE(rig.Draw(FirstSize));
    const ui::UiTextureId surface = widgets->Resource(panel);
    REQUIRE(!surface.IsNull());
    CHECK(!(surface == rig.screen.View()->GameUi()));
    CHECK(PassesInto(rig, surface) == 1);
    CHECK(PassesInto(rig, rig.screen.View()->GameUi()) == 1);
    const auto described = rig.renderer.DescribeTexture(surface);
    REQUIRE(described);
    CHECK(described.Value().width == static_cast<uint32>(PanelSize.x));
    CHECK(described.Value().height == static_cast<uint32>(PanelSize.y));

    // 바뀐 것이 없으면 다시 그리지 않는다.
    REQUIRE(rig.Draw(FirstSize));
    CHECK(PassesInto(rig, surface) == 0);

    rig.screen.InvalidateUiGlyphs();
    REQUIRE(rig.Draw(FirstSize));
    CHECK(PassesInto(rig, surface) == 1);

    rig.End();
    CHECK(rig.renderer.LiveTextures() == 1);
}

// 맵을 옮기면 앞 World의 위젯 텍스처를 놓고 새 World의 것을 그린다.
TEST(TryoutGameUi_MapMoveDrawsTheNewWorldWidgets) {
    GameUiRig rig(true);
    REQUIRE(rig.Start());
    REQUIRE(rig.Draw(FirstSize));
    const usize before = rig.renderer.LiveTextures();
    REQUIRE(CurrentWorld(rig) != nullptr);
    REQUIRE(!AddWorldPanel(*CurrentWorld(rig)).IsNull());
    REQUIRE(rig.Draw(FirstSize));
    CHECK(rig.renderer.LiveTextures() == before + 1);

    rig.buffer.Clear();
    REQUIRE(rig.session->Client()->WithInstance([](GameInstance& instance) noexcept {
        MapDesc next;
        next.name = "Next";
        return instance.OpenWorld(next);
    }));
    REQUIRE(rig.Frame());
    CHECK(rig.renderer.LiveTextures() == before);
    // World가 바뀐 뒤 그리기 전에 올린 글리프는 끝난 World에 닿지 않는다.
    rig.screen.NoteTexturesUploaded(0);

    World* const next = CurrentWorld(rig);
    REQUIRE(next != nullptr);
    const ObjectHandle panel = AddWorldPanel(*next);
    REQUIRE(!panel.IsNull());
    REQUIRE(rig.Draw(FirstSize));
    const auto* widgets = next->GetSubsystem<ui::WorldWidgetSubsystem>();
    REQUIRE(widgets != nullptr);
    CHECK(PassesInto(rig, widgets->Resource(panel)) == 1);
}

// 조종을 놓으면 게임 UI는 쉬고, 편집 카메라에 보이는 월드 위젯만 이어 그린다. 게임의 시점은
// 플레이어의 것으로 남는다.
TEST(TryoutGameUi_EjectedViewKeepsDrawingWorldWidgets) {
    GameUiRig rig(true);
    REQUIRE(rig.Start());
    REQUIRE(rig.Draw(FirstSize));
    World* const world = CurrentWorld(rig);
    REQUIRE(world != nullptr);
    const auto* widgets = world->GetSubsystem<ui::WorldWidgetSubsystem>();
    REQUIRE(widgets != nullptr);
    CHECK(rig.screen.SceneElement() == rig.screen.View().Get());

    REQUIRE(rig.screen.Eject());
    CHECK(rig.screen.SceneElement() == rig.slot.element.Get());
    const ui::UiTextureId gameUi = rig.screen.View()->GameUi();
    const auto draw = [&rig]() noexcept {
        rig.buffer.Clear();
        rig.screen.DrawUi(*rig.session->Client(), rig.buffer);
    };
    // 놓은 뒤 생긴 위젯도 그린다.
    const ObjectHandle panel = AddWorldPanel(*world);
    REQUIRE(!panel.IsNull());
    draw();
    const ui::UiTextureId surface = widgets->Resource(panel);
    REQUIRE(!surface.IsNull());
    CHECK(PassesInto(rig, surface) == 1);
    CHECK(PassesInto(rig, gameUi) == 0);
    CHECK(rig.screen.View()->GameUi() == gameUi);
    const ui::WorldWidgetPlayerView* const player = widgets->PlayerView(0);
    CHECK(player == nullptr || player->rectSize == FirstSize);

    rig.screen.InvalidateUiGlyphs();
    draw();
    CHECK(PassesInto(rig, surface) == 1);

    // 시점이 없으면(편집 화면의 크기가 아직 없음) 아무것도 쌓지 않는다.
    rig.slot.hasView = false;
    CHECK(rig.screen.SceneElement() == nullptr);
    rig.screen.InvalidateUiGlyphs();
    draw();
    CHECK(rig.buffer.Passes().Size() == 0);
    rig.slot.hasView = true;

    rig.screen.Possess();
    REQUIRE(rig.Draw(FirstSize));
    CHECK(rig.screen.SceneElement() == rig.screen.View().Get());
    CHECK(PassesInto(rig, surface) == 1);
}

// 세션을 끝내고 다시 시작해도 같은 화면 객체가 게임 UI를 그린다.
TEST(TryoutGameUi_DrawsAgainAfterARestart) {
    GameUiRig rig(true);
    REQUIRE(rig.Start());
    REQUIRE(rig.Draw(FirstSize));
    REQUIRE(!rig.screen.View()->GameUi().IsNull());
    rig.End();
    CHECK(rig.renderer.LiveTextures() == 1);
    REQUIRE(rig.Start());
    REQUIRE(AddBadge(rig));
    REQUIRE(rig.Draw(SecondSize));
    CHECK(!rig.screen.View()->GameUi().IsNull());
    CHECK(rig.buffer.Passes().Size() == 1);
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
    rig.screen.DrawUi(*rig.session->Client(), rig.buffer);
    CHECK(rig.buffer.Passes().Size() == 0);
}

} // namespace tryout_game_ui_tests_file
#endif
