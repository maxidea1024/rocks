#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/Outliner/OutlinerActions.h"
#include "../Private/Outliner/OutlinerLevelTarget.h"
#include "../Private/Viewport/LevelViewportGizmo.h"
#include "../Private/Viewport/LevelViewportInteraction.h"
#include "../Private/Viewport/LevelViewportPanel.h"
#include "LevelEditorModeTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorModeIds.h>
#include <EditorViewport/Modes/EditorModeListener.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <World/Actor.generated.h>

// 레벨 viewport 입력을 편집 모드와 나누는 시험이다(Docs/Design/RocksStrata/51-EditorModes.ko.md
// 51.5절, 51.9절): 순서, 누름과 키의 주인, 모드의 gizmo 대상, 패널의 Tick.
#if ROCKS_WITH_EDITOR_DATA

namespace level_viewport_mode_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor_session_test;
using namespace rocks::level_viewport_test;

namespace {

// 고른 Actor와 모드의 gizmo 대상이 있는 자리다(기본 원근 카메라 안).
constexpr Vec3d ModeGizmoOrigin(100.0, 0.0, 0.0);
// gizmo에서 먼 픽셀이다.
constexpr Vec2d ModeFarPixel(5.0, 5.0);
constexpr double ModeDragPixels = 30.0;
constexpr Guid ModeTestCommand{ScriptModeCommandDomain, 100};

// 모드의 gizmo 대상이다. 부른 수를 센다.
class CountingTarget final : public EditorViewportGizmoTarget {
public:
    Optional<EditorViewportGizmoFrame> Frame(EditorViewportGizmoSpace) noexcept override {
        return EditorViewportGizmoFrame{.origin = ModeGizmoOrigin};
    }

    EditorViewportGizmoMode ModeFor(EditorViewportGizmoMode mode) const noexcept override {
        return onlyMoves ? EditorViewportGizmoMode::Translate : mode;
    }

    bool AllowsPart(EditorViewportGizmoPart) const noexcept override {
        return allowsParts;
    }

    bool Begin(EditorViewportGizmoPart, const EditorViewportModifiers&) noexcept override {
        ++begun;
        return begins;
    }

    bool Apply(const EditorViewportGizmoDelta& delta) noexcept override {
        ++applied;
        moved = delta.translation.x;
        return applies;
    }

    void End() noexcept override {
        ++ended;
    }

    void Cancel() noexcept override {
        ++cancelled;
    }

    bool allowsParts = true;
    bool onlyMoves = false;
    bool begins = true;
    bool applies = true;
    int32 begun = 0;
    int32 applied = 0;
    int32 ended = 0;
    int32 cancelled = 0;
    double moved = 0.0;
};

// 레벨이 열린 원근 viewport 하나와 입력 나누기, 모드 둘("A"가 켜져 있다)이다. gizmo는 고른 Actor나
// 모드의 대상에 있고 둘은 같은 자리다.
struct RouterScene final : private EditorModeListener {
    explicit RouterScene(AssetEnv& env) noexcept
        : scene(env), app(env.allocator), modes(env.allocator), a(env.allocator), b(env.allocator),
          set(env.allocator) {
    }

    ~RouterScene() noexcept {
        a.commands.Reset();
        setToken.Reset();
        tokenB.Reset();
        tokenA.Reset();
        modes.RemoveListener(*this);
        app.SetRoot({});
        interaction.Reset();
        gizmo.Reset();
        view.Reset();
        if (scene.levels) {
            CHECK(scene.levels->Close(true));
        }
    }

    bool Start(AssetEnv& env) noexcept {
        if (!scene.Start(env) || !scene.levels->Open(FixedId(ViewportPanelLevelId))) {
            return false;
        }

        const OutlinerEditTarget level = MakeOutlinerLevelTarget(env.allocator, *scene.levels);
        const CommandResult placed =
            OutlinerActions::PlaceActor(level, scene.levels->Document()->Revision(),
                                        ObjectTypeIdOf<Actor>(), "Actor", ModeGizmoOrigin, false);
        actor = placed.created;
        return placed.IsSuccess() && MakeView(env.allocator) && MakeModes();
    }

    bool MakeView(Allocator& allocator) noexcept {
        auto host = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto made = SharedPtr<EditorViewportView>::TryMake(allocator, allocator, nullptr,
                                                           EditorViewportType::Perspective);
        if (!host || !made || !host.Value()->TryAddChild(made.Value())) {
            return false;
        }

        view = made.Value();
        app.SetClock(clock.Function());
        app.SetRoot(host.Value());
        app.BeginFrame();
        if (!app.PrepareLayout(ui::Geometry::Root(ViewportPanelFrameSize, {}), 1)) {
            return false;
        }

        auto madeGizmo =
            UniquePtr<LevelViewportGizmo>::TryMake(allocator, allocator, *scene.levels, *view);
        if (!madeGizmo || !madeGizmo.Value()->Connect()) {
            return false;
        }

        gizmo = Move(madeGizmo.Value());
        gizmo->SetModes(&modes);
        auto router =
            UniquePtr<LevelViewportInteraction>::TryMake(allocator, *view, *gizmo, &modes);
        if (!router) {
            return false;
        }

        interaction = Move(router.Value());
        return true;
    }

    bool MakeModes() noexcept {
        ProvideModeServices(modes);
        auto first = RegisterScriptedMode(modes, a, "A", 1);
        auto second = RegisterScriptedMode(modes, b, "B", 2);
        if (!first || !second || !modes.AddListener(*this)) {
            return false;
        }

        tokenA = Move(first.Value());
        tokenB = Move(second.Value());
        return modes.Activate("A").IsOk() && a.Take("E");
    }

    // 패널처럼 모드가 끝나기 전에 입력을 끝낸다.
    void OnActiveModeLeaving(EditorModeManager&, EditorMode* mode) noexcept override {
        interaction->EndMode(mode);
    }

    EditorViewportPointer At(Vec2d pixel) const noexcept {
        EditorViewportPointer pointer;
        pointer.pixel = pixel;
        pointer.dpiScale = view->DpiScale();
        return pointer;
    }

    // gizmo X축 이동 손잡이다.
    EditorViewportPointer Handle() const noexcept {
        const auto projection =
            EditorViewportProjection::Make(view->Navigation().Camera(), view->PixelSize());
        const Optional<Vec2d> pixel =
            projection
                ? ViewportPanelGizmoPixel(*projection, ModeGizmoOrigin, Vec3d::UnitX(),
                                          ViewportPanelTranslateHandleUnits, view->DpiScale())
                : Optional<Vec2d>();
        CHECK(pixel);
        return At(pixel ? *pixel : Vec2d());
    }

    EditorViewportPointer DraggedHandle() const noexcept {
        EditorViewportPointer pointer = Handle();
        pointer.pixel.x += ModeDragPixels;
        return pointer;
    }

    bool Down(input::Key key, bool repeat = false) noexcept {
        return interaction->OnKey({.key = key, .down = true, .repeat = repeat});
    }

    bool Up(input::Key key) noexcept {
        return interaction->OnKey({.key = key, .down = false});
    }

    usize UndoCount() noexcept {
        return scene.levels->Document()->History().UndoCount();
    }

    // 모드 A에 키 G의 명령을 단다.
    bool GiveCommand() noexcept {
        if (!set.Add(ModeTestCommand, Invariant("Test"), Invariant("Test"),
                     {.primary = {.key = input::Key::G}, .secondary = {}}, Invariant("Test"))) {
            return false;
        }

        auto registered = scene.commands.RegisterSet("LevelViewportModeTests", set);
        if (!registered) {
            return false;
        }

        setToken = Move(registered.Value());
        auto list = SharedPtr<ui::CommandList>::TryMake(scene.allocator, scene.allocator, set,
                                                        scene.commands.Bindings());
        if (!list || !list.Value()->Map(ModeTestCommand, {.execute = Delegate<void()>::CreateLambda(
                                                              [this]() noexcept { ++commandRuns; }),
                                                          .repeat = true})) {
            return false;
        }

        a.commands = list.Value();
        return true;
    }

    ViewportPanelScene scene;
    ui::ManualClock clock;
    ui::Application app;
    EditorModeManager modes;
    ModeScript a;
    ModeScript b;
    ui::CommandSet set;
    CommandSetToken setToken;
    int32 commandRuns = 0;
    ObjectHandle actor;
    SharedPtr<EditorViewportView> view;
    UniquePtr<LevelViewportGizmo> gizmo;
    UniquePtr<LevelViewportInteraction> interaction;
    EditorModeToken tokenA;
    EditorModeToken tokenB;
};

} // namespace

TEST(LevelViewportMode_ModeBeforeGizmo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RouterScene router(env);
    REQUIRE(router.Start(env));
    LevelViewportInteraction& input = *router.interaction;
    const usize undoStart = router.UndoCount();

    // 모드가 받은 누름은 gizmo 손잡이 위라도 모드의 것이다.
    router.a.takesPress = true;
    REQUIRE(input.OnPress(router.Handle()));
    CHECK(!router.gizmo->IsDragging());
    input.OnDrag(router.DraggedHandle());
    input.OnRelease(router.DraggedHandle());
    CHECK(router.a.Take("PDR"));
    CHECK(router.UndoCount() == undoStart);

    // 받지 않으면 gizmo가 잡는다. 끄는 동안 모드는 누름도 키도 받지 않는다.
    router.a.takesPress = false;
    router.a.takesKey = true;
    REQUIRE(input.OnPress(router.Handle()));
    CHECK(router.gizmo->IsDragging());
    CHECK(!router.Down(input::Key::G));
    input.OnDrag(router.DraggedHandle());
    input.OnRelease(router.DraggedHandle());
    CHECK(router.a.Take("P"));
    CHECK(router.UndoCount() == undoStart + 1);
    CHECK(router.Down(input::Key::G));
    CHECK(router.Up(input::Key::G));
    CHECK(router.a.Take("Kk"));

    // 고른 Actor의 gizmo를 쓰지 않는 모드에는 손잡이가 없다(gizmo는 끌어 옮긴 자리에 있다).
    router.scene.levels->GetWorld()->FlushDeferredEditEffects();
    input.OnHover(router.DraggedHandle());
    CHECK(router.gizmo->Hovered() == EditorViewportGizmoPart::TranslateX);
    router.a.usesTransformGizmo = false;
    input.OnHover(router.DraggedHandle());
    CHECK(router.gizmo->Hovered() == EditorViewportGizmoPart::None);
    CHECK(!input.OnPress(router.DraggedHandle()));
    CHECK(router.a.Take("HHP"));

    // Selection이면 모드가 없을 때와 같다.
    REQUIRE(router.modes.Activate(SelectionModeId));
    CHECK(router.a.Take("hX"));
    CHECK(!router.Down(input::Key::G));
}

TEST(LevelViewportMode_ClickGoesToModeFirst) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RouterScene router(env);
    REQUIRE(router.Start(env));
    LevelViewportInteraction& input = *router.interaction;
    int32 clicks = 0;
    int32 marquees = 0;
    int32 redraws = 0;
    input.SetOnClick(LevelViewportInteraction::ClickHandler::CreateLambda(
        [&clicks](const EditorViewportClick&) noexcept { ++clicks; }));
    input.SetOnMarquee(LevelViewportInteraction::MarqueeHandler::CreateLambda(
        [&marquees](const EditorViewportMarquee&) noexcept { ++marquees; }));
    input.SetOnModeInput(LevelViewportInteraction::ModeInputHandler::CreateLambda(
        [&redraws](bool redraw) noexcept { redraws += redraw ? 1 : 0; }));

    input.OnClick({});
    input.OnMarquee({});
    CHECK(router.a.Take("CM"));
    CHECK(clicks == 1);
    CHECK(marquees == 1);
    CHECK(redraws == 0);

    router.a.takesClick = true;
    input.OnClick({});
    input.OnMarquee({});
    CHECK(router.a.Take("CM"));
    CHECK(clicks == 1);
    CHECK(marquees == 1);
    CHECK(redraws == 2);

    // 맞은 것도 모드가 먼저다. Selection이면 묻지 않는다.
    const ObjectHandle hit = router.actor;
    CHECK(!input.OnPicked({}, {hit}) && router.a.Take("O") && router.a.picked == hit);
    CHECK(redraws == 2);
    router.a.takesPicked = true;
    CHECK(input.OnPicked({}, {}) && router.a.Take("O") && router.a.picked.IsNull());
    CHECK(redraws == 3);
    REQUIRE(router.modes.Activate(SelectionModeId));
    router.a.events.Clear();
    CHECK(!input.OnPicked({}, {hit}) && router.a.Take(""));
}

TEST(LevelViewportMode_WheelGoesToModeFirst) {
    AssetEnv env;
    RouterScene scene(env);
    REQUIRE(scene.Start(env));
    const EditorViewportPointer far = scene.At(ModeFarPixel);
    CHECK(!scene.interaction->OnWheel(far, 1.0f));
    CHECK(scene.a.Take("W") && scene.a.notches == 1.0f);
    scene.a.takesWheel = true;
    CHECK(scene.interaction->OnWheel(far, -2.0f));
    CHECK(scene.a.Take("W") && scene.a.notches == -2.0f);

    // 모드가 받은 누름 중에도 온다. gizmo를 끄는 동안에는 오지 않는다.
    scene.a.takesPress = true;
    REQUIRE(scene.interaction->OnPress(far));
    CHECK(scene.interaction->OnWheel(far, 1.0f));
    scene.interaction->OnRelease(far);
    CHECK(scene.a.Take("PWR"));
    CountingTarget target;
    scene.a.target = &target;
    REQUIRE(scene.interaction->OnPress(scene.Handle()) && target.begun == 1);
    CHECK(!scene.interaction->OnWheel(scene.Handle(), 1.0f));
    CHECK(scene.a.Take(""));
    scene.interaction->OnRelease(scene.Handle());
    scene.a.target = nullptr;

    REQUIRE(scene.modes.Activate(SelectionModeId));
    CHECK(scene.a.Take("X"));
    CHECK(!scene.interaction->OnWheel(far, 1.0f));
    CHECK(scene.a.Take(""));
}

TEST(LevelViewportMode_KeyOwners) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RouterScene router(env);
    REQUIRE(router.Start(env));
    LevelViewportInteraction& input = *router.interaction;

    // 모드가 받지 않은 키는 카메라와 패널 명령으로 간다. 뗌도 모드에 오지 않는다.
    CHECK(!router.Down(input::Key::W));
    CHECK(!router.Up(input::Key::W));
    CHECK(router.a.Take("K"));

    // 모드의 명령은 OnKey 다음이다. 뗌은 명령 몫이라 모드에 오지 않는다.
    REQUIRE(router.GiveCommand());
    CHECK(router.Down(input::Key::G));
    CHECK(router.commandRuns == 1);
    CHECK(router.Up(input::Key::G));
    CHECK(router.a.Take("K"));

    // Tryout 키는 모드가 보지 못한다. 이미 쥔 키의 되풀이와 뗌은 그대로 온다.
    router.a.takesKey = true;
    CHECK(router.Down(input::Key::F));
    input.SetYieldQuery(LevelViewportInteraction::YieldQuery::CreateLambda(
        [](const ui::KeyChord& chord) noexcept { return chord.key == input::Key::F; }));
    CHECK(router.Down(input::Key::F, true));
    CHECK(router.Up(input::Key::F));
    CHECK(router.a.Take("KKk"));
    CHECK(!router.Down(input::Key::F));
    CHECK(router.a.Take(""));

    // 키를 쥔 채 모드가 바뀌면 앞 모드가 뗌을 받고, 실제로 뗄 때까지 새 모드에 가지 않는다.
    router.b.takesKey = true;
    CHECK(router.Down(input::Key::H));
    REQUIRE(router.modes.Activate("B"));
    CHECK(router.a.Take("KkX"));
    CHECK(router.b.Take("E"));
    CHECK(router.Down(input::Key::H, true));
    CHECK(router.Up(input::Key::H));
    CHECK(router.b.Take(""));
    CHECK(router.Down(input::Key::H));
    CHECK(router.Up(input::Key::H));
    CHECK(router.b.Take("Kk"));
}

TEST(LevelViewportMode_SwitchDuringPress) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RouterScene router(env);
    REQUIRE(router.Start(env));
    LevelViewportInteraction& input = *router.interaction;
    const usize undoStart = router.UndoCount();

    // 누름을 쥔 모드가 끝나면 그 자리에서 마무리하고, 남은 끌기와 뗌은 버린다.
    router.a.takesPress = true;
    input.OnHover(router.At(ModeFarPixel));
    REQUIRE(input.OnPress(router.At(ModeFarPixel)));
    REQUIRE(router.modes.Activate("B"));
    CHECK(router.a.Take("HPLhX"));
    input.OnDrag(router.DraggedHandle());
    input.OnRelease(router.DraggedHandle());
    CHECK(router.b.Take("E"));

    // 마우스를 움직이지 않아도 새 모드가 지금 자리를 받는다.
    input.RefreshHover();
    CHECK(router.b.Take("H"));
    CHECK(router.b.hovered == router.DraggedHandle().pixel);

    // gizmo를 끄는 중에 바뀌면 그때까지 옮긴 것이 undo 하나다.
    REQUIRE(input.OnPress(router.Handle()));
    REQUIRE(router.gizmo->IsDragging());
    input.OnDrag(router.DraggedHandle());
    REQUIRE(router.modes.Activate("A"));
    CHECK(!router.gizmo->IsDragging());
    CHECK(router.UndoCount() == undoStart + 1);
    router.a.events.Clear();
    input.OnDrag(router.DraggedHandle());
    input.OnRelease(router.DraggedHandle());
    CHECK(router.a.Take(""));
    CHECK(router.UndoCount() == undoStart + 1);

    // Selection에서 끄다가 바꿔도 같다. 기록은 새 모드가 시작하기 전에 닫힌다. Actor를 되돌려
    // gizmo를 손잡이 자리에 다시 둔다.
    REQUIRE(router.scene.levels->Document()->History().Undo());
    REQUIRE(router.UndoCount() == undoStart);
    REQUIRE(router.modes.Activate(SelectionModeId));
    router.a.events.Clear();
    REQUIRE(input.OnPress(router.Handle()));
    REQUIRE(router.gizmo->IsDragging());
    input.OnDrag(router.DraggedHandle());
    REQUIRE(router.modes.Activate("A"));
    CHECK(!router.gizmo->IsDragging());
    CHECK(router.UndoCount() == undoStart + 1);
    input.OnDrag(router.Handle());
    input.OnRelease(router.Handle());
    CHECK(router.a.Take("E"));
    CHECK(router.UndoCount() == undoStart + 1);

    // 모드 함수 안에서 바꾸면 그 함수가 끝난 뒤에 바뀐다. 막 받은 누름은 앞 모드가 마무리한다.
    router.a.modes = &router.modes;
    router.a.switchTo = "B";
    router.b.events.Clear();
    CHECK(input.OnPress(router.At(ModeFarPixel)));
    CHECK(router.a.Take("PLX"));
    CHECK(router.modes.ActiveId() == "B");
    input.OnRelease(router.At(ModeFarPixel));
    CHECK(router.b.Take("E"));
}

TEST(LevelViewportMode_GizmoTarget) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RouterScene router(env);
    REQUIRE(router.Start(env));
    LevelViewportInteraction& input = *router.interaction;
    CountingTarget target;
    router.a.target = &target;
    router.a.takesPress = true;
    // 자기 대상이 있으면 UsesTransformGizmo는 상관없다.
    router.a.usesTransformGizmo = false;
    const usize undoStart = router.UndoCount();

    // gizmo 위에는 모드의 표시를 두지 않는다.
    input.OnHover(router.At(ModeFarPixel));
    input.OnHover(router.Handle());
    CHECK(router.gizmo->Hovered() == EditorViewportGizmoPart::TranslateX);
    input.OnHover(router.Handle());
    CHECK(router.a.Take("Hh"));

    // 겹친 자리는 gizmo가 받는다. 레벨에는 기록이 없다.
    REQUIRE(input.OnPress(router.Handle()));
    input.OnDrag(router.DraggedHandle());
    input.OnRelease(router.DraggedHandle());
    CHECK(router.a.Take(""));
    CHECK(target.begun == 1);
    CHECK(target.applied >= 1);
    CHECK(target.moved > 0.0);
    CHECK(target.ended == 1);
    CHECK(target.cancelled == 0);
    CHECK(router.UndoCount() == undoStart);

    // 움직이지 않은 끌기는 되돌린다.
    REQUIRE(input.OnPress(router.Handle()));
    input.OnRelease(router.Handle());
    CHECK(target.ended == 1);
    CHECK(target.cancelled == 1);

    // Apply가 실패하면 남은 걸음을 버리고 되돌린다.
    target.applies = false;
    target.applied = 0;
    REQUIRE(input.OnPress(router.Handle()));
    input.OnDrag(router.DraggedHandle());
    input.OnDrag(router.Handle());
    input.OnRelease(router.Handle());
    CHECK(target.applied == 1);
    CHECK(target.ended == 1);
    CHECK(target.cancelled == 2);

    // 시작을 거부하면 누름은 모드로 간다.
    target.begins = false;
    REQUIRE(input.OnPress(router.Handle()));
    CHECK(!router.gizmo->IsDragging());
    input.OnRelease(router.Handle());
    CHECK(router.a.Take("PR"));

    // 쓰지 않는 부위는 맞지 않는다.
    target.begins = true;
    target.begun = 0;
    target.allowsParts = false;
    input.OnHover(router.Handle());
    CHECK(router.gizmo->Hovered() == EditorViewportGizmoPart::None);
    REQUIRE(input.OnPress(router.Handle()));
    input.OnRelease(router.Handle());
    CHECK(target.begun == 0);
    CHECK(router.a.Take("HPR"));
}

// 이동만 하는 대상은 사용자가 회전을 골라 두었어도 이동 gizmo를 보인다. 고른 모드는 그대로다.
TEST(LevelViewportMode_GizmoTargetChoosesMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RouterScene router(env);
    REQUIRE(router.Start(env));
    LevelViewportInteraction& input = *router.interaction;
    CountingTarget target;
    router.a.target = &target;
    router.gizmo->SetMode(EditorViewportGizmoMode::Rotate);
    input.OnHover(router.Handle());
    CHECK(router.gizmo->Hovered() != EditorViewportGizmoPart::TranslateX);

    target.onlyMoves = true;
    input.OnHover(router.At(ModeFarPixel));
    input.OnHover(router.Handle());
    CHECK(router.gizmo->Hovered() == EditorViewportGizmoPart::TranslateX);
    REQUIRE(input.OnPress(router.Handle()));
    input.OnDrag(router.DraggedHandle());
    input.OnRelease(router.DraggedHandle());
    CHECK(target.begun == 1 && target.ended == 1);
    CHECK(target.moved > 0.0);
    CHECK(router.gizmo->Mode() == EditorViewportGizmoMode::Rotate);
}

// 조종을 놓은 화면은 활성 모드를 건너뛴다(54장 STD396): 쥔 입력을 끝내고, 그동안 선택만 움직이며,
// 모드가 바뀌어도 끌던 선택은 이어진다.
TEST(LevelViewportMode_SkipsModes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RouterScene router(env);
    REQUIRE(router.Start(env));
    LevelViewportInteraction& input = *router.interaction;
    int32 clicks = 0;
    input.SetOnClick(LevelViewportInteraction::ClickHandler::CreateLambda(
        [&clicks](const EditorViewportClick&) noexcept { ++clicks; }));
    const auto skip = [&router](bool skips) noexcept {
        router.interaction->SkipModes(skips);
        router.gizmo->SkipModes(skips);
    };
    const usize undoStart = router.UndoCount();
    router.a.takesPress = true;
    router.a.takesClick = true;
    router.a.takesKey = true;
    router.a.usesTransformGizmo = false;

    // 모드가 쥔 누름, 키, hover를 끝내고 남은 끌기와 뗌은 버린다.
    input.OnHover(router.At(ModeFarPixel));
    REQUIRE(router.Down(input::Key::G));
    REQUIRE(input.OnPress(router.At(ModeFarPixel)));
    CHECK(router.a.Take("HKP"));
    skip(true);
    CHECK(router.a.Take("Lkh"));
    input.OnDrag(router.DraggedHandle());
    input.OnRelease(router.DraggedHandle());
    (void)router.Up(input::Key::G);

    // 모드가 없는 viewport와 같다. 모드가 숨긴 기즈모도 보인다.
    CHECK(!router.Down(input::Key::G) && !router.Up(input::Key::G));
    input.OnClick({});
    CHECK(clicks == 1);
    CHECK(!input.OnPicked({}, {router.actor}));
    input.OnHover(router.Handle());
    CHECK(router.gizmo->Hovered() == EditorViewportGizmoPart::TranslateX);
    REQUIRE(input.OnPress(router.Handle()));
    REQUIRE(router.gizmo->IsDragging());
    CHECK(router.a.Take(""));

    // 끄는 도중 모드가 바뀌어도 끌기는 이어진다.
    REQUIRE(router.modes.Activate("B"));
    CHECK(router.a.Take("X") && router.b.Take("E"));
    CHECK(router.gizmo->IsDragging());
    input.OnDrag(router.DraggedHandle());
    input.OnRelease(router.DraggedHandle());
    CHECK(router.UndoCount() == undoStart + 1);
    CHECK(router.b.Take(""));

    // 돌아오면 지금 모드가 지금 자리부터 받는다.
    skip(false);
    input.RefreshHover();
    CHECK(router.b.Take("H"));
    router.b.takesPress = true;
    REQUIRE(input.OnPress(router.DraggedHandle()));
    CHECK(!router.gizmo->IsDragging());
    input.OnRelease(router.DraggedHandle());
    CHECK(router.b.Take("PR"));

    // 두 번 켜거나 꺼도 한 번과 같다.
    skip(false);
    skip(true);
    CHECK(router.b.Take("h"));
    skip(true);
    CHECK(router.b.Take(""));
    skip(false);
}

// 모드의 gizmo 대상도 건너뛴다. 모드가 바꾼 gizmo 종류는 되돌렸다가 돌아올 때 다시 바꾼다.
TEST(LevelViewportMode_SkippedModesGiveTheGizmoBack) {
    using Mode = EditorViewportGizmoMode;
    AssetEnv env;
    REQUIRE(env.Ready());
    RouterScene router(env);
    REQUIRE(router.Start(env));
    LevelViewportGizmo& gizmo = *router.gizmo;
    CountingTarget target;
    router.a.target = &target;
    CHECK(gizmo.ModeTarget() == &target);
    gizmo.SetMode(Mode::Rotate);
    gizmo.TakeMode(Mode::Scale);
    gizmo.SkipModes(true);
    CHECK(gizmo.ModeTarget() == nullptr);
    CHECK(gizmo.Mode() == Mode::Rotate);

    // 그동안 사용자가 고른 것이 돌아갈 자리가 된다.
    gizmo.SetMode(Mode::Translate);
    gizmo.SkipModes(false);
    CHECK(gizmo.ModeTarget() == &target);
    CHECK(gizmo.Mode() == Mode::Scale);
    gizmo.ReturnMode();
    CHECK(gizmo.Mode() == Mode::Translate);

    // 건너뛰는 동안의 요청은 돌아온 뒤에 듣는다. 거두면 듣지 않는다.
    gizmo.SkipModes(true);
    gizmo.TakeMode(Mode::Scale);
    CHECK(gizmo.Mode() == Mode::Translate);
    gizmo.SkipModes(false);
    CHECK(gizmo.Mode() == Mode::Scale);
    gizmo.SkipModes(true);
    gizmo.ReturnMode();
    gizmo.SkipModes(false);
    CHECK(gizmo.Mode() == Mode::Translate);

    // 모드가 끝나면 잊는다.
    gizmo.TakeMode(Mode::Scale);
    gizmo.SkipModes(true);
    gizmo.ForgetTakenMode();
    gizmo.SkipModes(false);
    CHECK(gizmo.Mode() == Mode::Translate);
    router.a.target = nullptr;
}

// 모드가 바꾼 gizmo 모드는 되돌리면 처음 것이다. 끄는 중에는 바꾸지 않는다.
TEST(LevelViewportMode_TakesGizmoMode) {
    using Mode = EditorViewportGizmoMode;
    AssetEnv env;
    REQUIRE(env.Ready());
    RouterScene router(env);
    REQUIRE(router.Start(env));
    LevelViewportGizmo& gizmo = *router.gizmo;
    CHECK(!router.view->GizmoMode());
    router.view->SetInteraction(router.interaction.Get());
    gizmo.SetMode(Mode::Rotate);
    CHECK(router.view->GizmoMode() == Optional<Mode>(Mode::Rotate));
    gizmo.ReturnMode();
    CHECK(gizmo.Mode() == Mode::Rotate);

    gizmo.TakeMode(Mode::Scale);
    CHECK(gizmo.Mode() == Mode::Scale);
    // 바꾼 채로 또 바꿔도 처음 것을 기억한다.
    gizmo.TakeMode(Mode::Scale);
    gizmo.ReturnMode();
    CHECK(gizmo.Mode() == Mode::Rotate);
    gizmo.ReturnMode();
    CHECK(gizmo.Mode() == Mode::Rotate);

    // 사용자가 그사이 바꿔도 되돌린다. 다시 바꿀 때는 사용자가 고른 것이 처음이다.
    gizmo.TakeMode(Mode::Scale);
    gizmo.SetMode(Mode::Translate);
    gizmo.TakeMode(Mode::Scale);
    gizmo.ReturnMode();
    CHECK(gizmo.Mode() == Mode::Translate);
    gizmo.TakeMode(Mode::Scale);
    gizmo.ForgetTakenMode();
    gizmo.ReturnMode();
    CHECK(gizmo.Mode() == Mode::Scale);

    gizmo.SetMode(Mode::Translate);
    REQUIRE(router.interaction->OnPress(router.Handle()));
    REQUIRE(gizmo.IsDragging());
    gizmo.TakeMode(Mode::Scale);
    CHECK(gizmo.Mode() == Mode::Translate);
    router.interaction->OnRelease(router.Handle());
    router.view->SetInteraction(nullptr);
}

// gizmo를 끌기 전에 쥔 키는 끄는 동안 편집하지 않고, 뗌만 온다.
TEST(LevelViewportMode_HeldKeyDuringGizmo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RouterScene router(env);
    REQUIRE(router.Start(env));
    LevelViewportInteraction& input = *router.interaction;
    REQUIRE(router.GiveCommand());
    CHECK(router.Down(input::Key::G));
    router.a.takesKey = true;
    CHECK(router.Down(input::Key::F));
    CHECK(router.commandRuns == 1);
    CHECK(router.a.Take("KK"));

    REQUIRE(input.OnPress(router.Handle()));
    REQUIRE(router.gizmo->IsDragging());
    router.a.events.Clear();
    CHECK(router.Down(input::Key::G, true));
    CHECK(router.Down(input::Key::F, true));
    CHECK(!router.Down(input::Key::H));
    CHECK(router.commandRuns == 1);
    CHECK(router.a.Take(""));
    CHECK(router.Up(input::Key::F));
    CHECK(router.a.Take("k"));

    input.OnRelease(router.Handle());
    CHECK(router.Down(input::Key::G, true));
    CHECK(router.commandRuns == 2);
    CHECK(router.Up(input::Key::G));
}

// 선택을 끄는 중에는 마우스가 멈춰 있어도 새로 누른 Alt가 사본을 남긴다. 누름 하나에 하나이고,
// 모드에는 가지 않는다.
TEST(LevelViewportMode_AltKeyDropsDuplicate) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RouterScene router(env);
    REQUIRE(router.Start(env));
    LevelViewportInteraction& input = *router.interaction;
    // 끌기 전의 Alt는 gizmo가 받지 않는다.
    CHECK(!router.Down(input::Key::LeftAlt));
    CHECK(!router.Up(input::Key::LeftAlt));
    REQUIRE(input.OnPress(router.Handle()));
    REQUIRE(router.gizmo->IsDragging());
    router.a.takesKey = true;
    router.a.events.Clear();
    const usize undos = router.UndoCount();

    // 움직이기 전에는 남길 것이 없다. 누름은 받는다.
    CHECK(router.Down(input::Key::LeftAlt) && router.Up(input::Key::LeftAlt));
    CHECK(router.UndoCount() == undos);
    EditorViewportPointer dragged = router.DraggedHandle();
    input.OnDrag(dragged);

    CHECK(router.Down(input::Key::LeftAlt));
    CHECK(router.UndoCount() == undos + 1);
    CHECK(router.Down(input::Key::LeftAlt, true));
    dragged.modifiers.alt = true;
    input.OnDrag(dragged);
    CHECK(router.UndoCount() == undos + 1);
    CHECK(router.Up(input::Key::LeftAlt));

    // 움직이지 않고 떼었다가 다시 누르면 하나를 더 남긴다.
    CHECK(router.Down(input::Key::RightAlt) && router.Up(input::Key::RightAlt));
    CHECK(router.UndoCount() == undos + 2);
    // Ctrl+Alt는 남기지 않는다.
    CHECK(input.OnKey({.key = input::Key::LeftAlt, .down = true, .modifiers = {.control = true}}));
    CHECK(router.Up(input::Key::LeftAlt));
    CHECK(router.UndoCount() == undos + 2);
    CHECK(router.a.Take(""));
    dragged.modifiers.alt = false;
    input.OnRelease(dragged);
    CHECK(router.UndoCount() == undos + 3);
}

// 모드의 대상을 끄는 동안 Esc는 끌기를 되돌리고, 모드에는 가지 않는다.
TEST(LevelViewportMode_EscapeCancelsTargetDrag) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RouterScene router(env);
    REQUIRE(router.Start(env));
    LevelViewportInteraction& input = *router.interaction;
    CountingTarget target;
    router.a.target = &target;
    router.a.takesKey = true;
    int32 redraws = 0;
    input.SetOnModeInput(LevelViewportInteraction::ModeInputHandler::CreateLambda(
        [&redraws](bool redraw) noexcept { redraws += redraw ? 1 : 0; }));
    REQUIRE(input.OnPress(router.Handle()));
    input.OnDrag(router.DraggedHandle());
    const int32 applied = target.applied;
    CHECK(router.Down(input::Key::Escape));
    CHECK(target.cancelled == 1);
    CHECK(!router.gizmo->IsDragging());
    CHECK(redraws == 1);

    // 단추와 키를 뗄 때까지 남은 입력은 버린다.
    CHECK(router.Down(input::Key::Escape, true));
    input.OnDrag(router.Handle());
    input.OnRelease(router.Handle());
    (void)router.Up(input::Key::Escape);
    CHECK(target.applied == applied);
    CHECK(target.ended == 0 && target.cancelled == 1);
    CHECK(router.a.Take(""));

    // 다시 누르면 모드가 받는다.
    CHECK(router.Down(input::Key::Escape));
    CHECK(router.Up(input::Key::Escape));
    CHECK(router.a.Take("Kk"));

    // 고른 Actor를 끄는 중에는 이 길이 아니다.
    router.a.target = nullptr;
    REQUIRE(input.OnPress(router.Handle()));
    REQUIRE(router.gizmo->IsDragging());
    CHECK(!router.Down(input::Key::Escape));
    CHECK(router.gizmo->IsDragging());
    input.OnRelease(router.Handle());
}

// 편집이 막히면 모드의 대상을 끄던 것을 되돌린다. 단추를 떼고 다시 누르면 새 끌기다.
TEST(LevelViewportMode_BlockCancelsTargetDrag) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RouterScene router(env);
    REQUIRE(router.Start(env));
    LevelViewportInteraction& input = *router.interaction;
    EditorModeBlock block = EditorModeBlock::None;
    router.modes.SetBlockQuery(
        Delegate<EditorModeBlock()>::CreateLambda([&block]() noexcept { return block; }));
    CountingTarget target;
    router.a.target = &target;

    // 다음 걸음에서 안다.
    REQUIRE(input.OnPress(router.Handle()));
    input.OnDrag(router.DraggedHandle());
    const int32 applied = target.applied;
    block = EditorModeBlock::Tryout;
    input.OnDrag(router.Handle());
    CHECK(target.applied == applied);
    CHECK(target.cancelled == 1);
    CHECK(!router.gizmo->IsDragging());
    input.OnRelease(router.Handle());
    CHECK(target.ended == 0);
    CHECK(target.cancelled == 1);

    // 마우스가 움직이지 않아도 알림이 오면 되돌린다.
    block = EditorModeBlock::None;
    REQUIRE(input.OnPress(router.Handle()));
    input.OnDrag(router.DraggedHandle());
    input.DropBlockedDrag();
    CHECK(router.gizmo->IsDragging());
    block = EditorModeBlock::Tryout;
    input.DropBlockedDrag();
    CHECK(!router.gizmo->IsDragging());
    CHECK(target.cancelled == 2);
    input.OnPressLost();
    CHECK(target.ended == 0);
    router.modes.SetBlockQuery({});
}

TEST(LevelViewportMode_TicksCurrentViewport) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    ModeScript script(env.allocator);
    EditorModeManager modes(env.allocator);
    ProvideModeServices(modes);
    auto token = RegisterScriptedMode(modes, script, "A", 1);
    REQUIRE(token);
    ui::ManualClock clock;
    ui::Application app(env.allocator);
    app.SetClock(clock.Function());
    {
        const LevelViewportPanelArgs args{.views = &scene.views,
                                          .commands = &scene.commands,
                                          .tracker = &scene.tracker,
                                          .modes = &modes};
        auto first = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator,
                                                            *scene.levels, shaper.Value(), args);
        auto second = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator,
                                                             *scene.levels, shaper.Value(), args);
        auto host = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
        REQUIRE(first);
        REQUIRE(second);
        REQUIRE(host);
        REQUIRE(first.Value()->Initialize());
        REQUIRE(second.Value()->Initialize());
        REQUIRE(host.Value()->TryAddChild(first.Value()));
        REQUIRE(host.Value()->TryAddChild(second.Value()));
        app.SetRoot(host.Value());
        const auto frame = [&app, &clock]() noexcept {
            clock.Advance(ViewportPanelFrameSeconds);
            app.BeginFrame();
            return app.PrepareLayout(ui::Geometry::Root(ViewportPanelFrameSize, {}), 1).IsOk();
        };
        REQUIRE(frame());
        LevelViewportPanel& a = *first.Value();
        LevelViewportPanel& b = *second.Value();
        CHECK(!a.IsTickingMode());

        // 할 일이 있는 모드를 켜면 지금 viewport만 돌린다.
        script.needsTick = true;
        REQUIRE(modes.Activate("A"));
        CHECK(a.IsTickingMode());
        CHECK(!b.IsTickingMode());
        REQUIRE(frame());
        CHECK(script.Take("ET"));
        scene.tracker.SetCurrent(b);
        CHECK(!a.IsTickingMode());
        CHECK(b.IsTickingMode());
        REQUIRE(frame());
        CHECK(script.Take("T"));

        // 할 일이 없으면 쉰다. 입력 밖에서 다시 생기면 RequestUpdate가 깨운다.
        script.needsTick = false;
        REQUIRE(frame());
        CHECK(!b.IsTickingMode());
        CHECK(script.Take(""));
        REQUIRE(frame());
        script.needsTick = true;
        CHECK(!b.IsTickingMode());
        modes.RequestUpdate();
        CHECK(b.IsTickingMode());
        CHECK(!a.IsTickingMode());

        // 지금 viewport가 닫히면 남은 것이 이어받는다.
        REQUIRE(host.Value()->RemoveChild(b));
        second.Value().Reset();
        CHECK(a.IsTickingMode());

        REQUIRE(modes.Activate(SelectionModeId));
        CHECK(!a.IsTickingMode());
        app.SetRoot({});
    }

    // 닫힌 패널은 관리자를 더 듣지 않는다.
    REQUIRE(modes.Activate("A"));
    token.Value().Reset();
}

} // namespace level_viewport_mode_tests_file

#endif
