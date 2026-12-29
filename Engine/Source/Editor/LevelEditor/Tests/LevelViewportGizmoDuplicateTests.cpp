#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/Outliner/OutlinerActions.h"
#include "../Private/Outliner/OutlinerLevelTarget.h"
#include "../Private/Viewport/LevelViewportGizmo.h"
#include "../Private/Viewport/LevelViewportPanel.h"
#include "LevelEditorModeTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorModeIds.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 레벨 viewport gizmo의 복제 끌기 시험이다(Docs/Design/RocksStrata/61-DuplicateCommand.ko.md
// 61.6·61.8절): 문턱, 기록 하나, 제자리로 돌아온 끌기, 함께 고른 부착 자식, 받지 않는 누름, 실패,
// 끄는 중의 Alt.
#if ROCKS_WITH_EDITOR_DATA

namespace level_viewport_gizmo_duplicate_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor_session_test;
using namespace rocks::level_viewport_test;

namespace {

constexpr StringView DuplicateDragTitle = "Duplicate and Transform";
constexpr StringView DropTitle = "Drop Duplicate";

// 열린 레벨과 창에 붙은 viewport 패널이다. 원점의 Actor 하나를 고른 채 시작한다.
struct DragScene {
    explicit DragScene(AssetEnv& env) noexcept
        : allocator(env.allocator), scene(env), script(env.allocator), modes(env.allocator),
          app(env.allocator) {
        auto shaper =
            SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
        auto host = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
        ProvideModeServices(modes);
        auto registered = RegisterScriptedMode(modes, script, "A", 1);
        if (!shaper || !host || !registered || !scene.Start(env)) {
            return;
        }

        token = Move(registered.Value());
        auto made = SharedPtr<LevelViewportPanel>::TryMake(
            env.allocator, env.allocator, *scene.levels, shaper.Value(),
            LevelViewportPanelArgs{.views = &scene.views,
                                   .commands = &scene.commands,
                                   .tracker = &scene.tracker,
                                   .modes = &modes});
        if (!made || !made.Value()->Initialize() || !host.Value()->TryAddChild(made.Value())) {
            return;
        }

        panel = made.Value();
        app.SetClock(clock.Function());
        app.SetRoot(host.Value());
        clock.Advance(ViewportPanelFrameSeconds);
        app.BeginFrame();
        if (!app.PrepareLayout(ui::Geometry::Root(ViewportPanelFrameSize, {}), 1) ||
            !scene.levels->Open(FixedId(ViewportPanelLevelId))) {
            return;
        }

        gizmo = panel->Gizmo();
        world = scene.levels->GetWorld();
        source = Place(Vec3d());
        ready = !source.IsNull() && gizmo != nullptr && SelectOnly(source) && Grab(Vec3d());
    }

    ~DragScene() {
        app.SetRoot({});
        panel.Reset();
        token.Reset();
    }

    ObjectHandle Place(const Vec3d& location) noexcept {
        const CommandResult placed = OutlinerActions::PlaceActor(
            Target(), Document().Revision(), ObjectTypeIdOf<Actor>(), "Actor", location, false);
        world->FlushDeferredEditEffects();
        return placed.created;
    }

    // origin에 놓인 gizmo의 X 이동 손잡이에 포인터를 둔다.
    bool Grab(const Vec3d& origin) noexcept {
        pointer = {};
        pointer.dpiScale = panel->Viewport().DpiScale();
        const auto projection = EditorViewportProjection::Make(
            panel->Viewport().Navigation().Camera(), panel->Viewport().PixelSize());
        const Optional<Vec2d> handle =
            projection
                ? ViewportPanelGizmoPixel(*projection, origin, Vec3d::UnitX(),
                                          ViewportPanelTranslateHandleUnits, pointer.dpiScale)
                : Optional<Vec2d>();
        if (!handle) {
            return false;
        }

        pointer.pixel = *handle;
        return true;
    }

    bool Press(bool alt) noexcept {
        pointer.modifiers.alt = alt;
        return gizmo->OnPress(pointer);
    }

    void Drag(double pixels) noexcept {
        pointer.pixel.x += pixels;
        gizmo->OnDrag(pointer);
    }

    // 움직이지 않고 Alt만 바꾼 걸음이다.
    void Alt(bool held) noexcept {
        pointer.modifiers.alt = held;
        gizmo->OnDrag(pointer);
    }

    void Release() noexcept {
        gizmo->OnRelease(pointer);
    }

    OutlinerEditTarget Target() noexcept {
        return MakeOutlinerLevelTarget(allocator, *scene.levels);
    }

    WorldDocument& Document() noexcept {
        return *scene.levels->Document();
    }

    TransactionHistory& History() noexcept {
        return Document().History();
    }

    const SelectionSet& Selection() noexcept {
        return Document().Selection();
    }

    bool SelectOnly(ObjectHandle actor) noexcept {
        const ObjectHandle one[] = {actor};
        return OutlinerActions::Select(Target(), one).IsSuccess();
    }

    bool Undo() noexcept {
        CommandHeader header;
        header.document = Document().Id();
        return scene.levels->Commands().Undo(header).IsSuccess();
    }

    bool Redo() noexcept {
        CommandHeader header;
        header.document = Document().Id();
        return scene.levels->Commands().Redo(header).IsSuccess();
    }

    double X(ObjectHandle actor) noexcept {
        return ViewportPanelWorldLocation(*world, ViewportPanelRoot(*world, actor)).x;
    }

    bool IsAt(ObjectHandle actor, double x) noexcept {
        return math::Abs(X(actor) - x) <= ViewportPanelGizmoTolerance;
    }

    bool IsAlive(ObjectHandle actor) noexcept {
        return world->HasActor(actor) && !world->IsPendingDestroy(actor);
    }

    usize ActorCount() noexcept {
        usize count = 0;
        world->ForEachActor(
            [&](ObjectHandle actor) noexcept { count += world->IsPendingDestroy(actor) ? 0 : 1; });
        return count;
    }

    // known에 없는 Actor 하나다(없거나 여럿이면 null).
    ObjectHandle OnlyOther(Span<const ObjectHandle> known) noexcept {
        ObjectHandle found;
        usize count = 0;
        world->ForEachActor([&](ObjectHandle actor) noexcept {
            bool isKnown = world->IsPendingDestroy(actor) || actor == world->WorldSettingsActor();
            for (const ObjectHandle one : known) {
                isKnown = isKnown || one == actor;
            }

            if (!isKnown) {
                found = actor;
                ++count;
            }
        });
        return count == 1 ? found : ObjectHandle();
    }

    Allocator& allocator;
    ViewportPanelScene scene;
    ModeScript script;
    EditorModeManager modes;
    EditorModeToken token;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<LevelViewportPanel> panel;
    LevelViewportGizmo* gizmo = nullptr;
    World* world = nullptr;
    ObjectHandle source;
    EditorViewportPointer pointer;
    bool ready = false;
};

} // namespace

// 문턱 안에서는 아무것도 바뀌지 않는다. 넘으면 사본이 생겨 선택이 되고 사본만 움직이며, 기록은
// 하나다.
TEST(LevelViewportGizmo_AltDragDuplicates) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DragScene drag(env);
    REQUIRE(drag.ready);
    const usize actors = drag.ActorCount();
    const usize undos = drag.History().UndoCount();

    REQUIRE(drag.Press(true));
    CHECK(drag.gizmo->IsDragging());
    drag.Drag(EditorViewportDragThreshold);
    CHECK(drag.ActorCount() == actors && drag.IsAt(drag.source, 0.0));
    CHECK(drag.Selection().Count() == 1 && drag.Selection().Contains(drag.source));
    drag.Release();
    CHECK(!drag.gizmo->IsDragging());
    CHECK(drag.ActorCount() == actors && drag.History().UndoCount() == undos);

    REQUIRE(drag.Grab(Vec3d()) && drag.Press(true));
    drag.Drag(20.0);
    drag.Drag(20.0);
    REQUIRE(drag.Selection().Count() == 1);
    const ObjectHandle copy = drag.Selection().Elements()[0];
    CHECK(copy != drag.source && drag.ActorCount() == actors + 1);
    drag.Release();
    const double placed = drag.X(copy);
    CHECK(placed > 1.0 && drag.IsAt(drag.source, 0.0));
    CHECK(drag.History().UndoCount() == undos + 1);
    CHECK(drag.History().NextUndoTitle() == DuplicateDragTitle);

    REQUIRE(drag.Undo());
    CHECK(!drag.IsAlive(copy) && drag.ActorCount() == actors);
    CHECK(drag.Selection().Count() == 1 && drag.Selection().Contains(drag.source));
    REQUIRE(drag.Redo());
    CHECK(drag.IsAlive(copy) && drag.IsAt(copy, placed) && drag.IsAt(drag.source, 0.0));
    CHECK(drag.Selection().Count() == 1 && drag.Selection().Contains(copy));
}

// 복제한 뒤에는 제자리로 돌아와 놓거나 누름을 잃어도 사본이 남는다.
TEST(LevelViewportGizmo_AltDragKeepsTheCopy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DragScene drag(env);
    REQUIRE(drag.ready);
    const usize actors = drag.ActorCount();
    const usize undos = drag.History().UndoCount();
    REQUIRE(drag.Press(true));
    drag.Drag(20.0);
    drag.Drag(-20.0);
    drag.Release();
    REQUIRE(drag.Selection().Count() == 1);
    CHECK(drag.Selection().Elements()[0] != drag.source);
    CHECK(drag.ActorCount() == actors + 1 && drag.History().UndoCount() == undos + 1);

    REQUIRE(drag.SelectOnly(drag.source) && drag.Grab(Vec3d()) && drag.Press(true));
    drag.Drag(20.0);
    drag.gizmo->OnPressLost();
    CHECK(!drag.gizmo->IsDragging() && !drag.History().IsOpen());
    CHECK(drag.ActorCount() == actors + 2 && drag.IsAt(drag.source, 0.0));
}

// 부모와 부착 자식을 함께 고르면 둘 다 복제하고 사본끼리 붙는다.
TEST(LevelViewportGizmo_AltDragCopiesAttachedChild) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DragScene drag(env);
    REQUIRE(drag.ready);
    const ObjectHandle child = drag.Place(Vec3d(50.0, 0.0, 0.0));
    const ObjectHandle children[] = {child};
    REQUIRE(
        OutlinerActions::Attach(drag.Target(), drag.Document().Revision(), children, drag.source)
            .IsSuccess());
    const ObjectHandle both[] = {child, drag.source};
    REQUIRE(OutlinerActions::Select(drag.Target(), both).IsSuccess());
    REQUIRE(drag.Press(true));
    drag.Drag(20.0);
    drag.Release();
    REQUIRE(drag.Selection().Count() == 2);
    const ObjectHandle childCopy = drag.Selection().Elements()[0];
    const ObjectHandle parentCopy = drag.Selection().Elements()[1];
    CHECK(OutlinerActions::ParentActor(*drag.world, childCopy) == parentCopy);
    const double moved = drag.X(parentCopy);
    CHECK(moved > 1.0 && drag.IsAt(childCopy, moved + 50.0));
    CHECK(drag.IsAt(drag.source, 0.0) && drag.IsAt(child, 50.0));
}

// 받지 않는 누름은 viewport의 조작으로 간다. 기록도 사본도 없다.
TEST(LevelViewportGizmo_AltDragRefusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DragScene drag(env);
    REQUIRE(drag.ready);
    const usize actors = drag.ActorCount();
    const usize undos = drag.History().UndoCount();
    const auto refuses = [&]() noexcept {
        const bool taken = drag.Press(true);
        if (taken) {
            drag.Release();
        }

        return !taken && !drag.gizmo->IsDragging() && !drag.History().IsOpen();
    };

    // Ctrl+Alt는 사각형 선택이다.
    drag.pointer.modifiers.control = true;
    CHECK(refuses());
    drag.pointer.modifiers.control = false;

    // 크기의 X 손잡이는 이동과 같은 축에 있다. Alt가 없으면 잡힌다.
    drag.gizmo->SetMode(EditorViewportGizmoMode::Scale);
    REQUIRE(drag.Press(false));
    drag.Release();
    CHECK(refuses());
    drag.gizmo->SetMode(EditorViewportGizmoMode::Translate);

    // 모드가 복제를 맡거나 막는다.
    REQUIRE(drag.modes.Activate("A"));
    drag.script.editState = EditorModeEditState::Halt;
    CHECK(refuses());
    drag.script.editState = EditorModeEditState::Process;
    CHECK(refuses());
    drag.script.editState = EditorModeEditState::Skip;
    REQUIRE(drag.Press(true));
    drag.Release();
    REQUIRE(drag.modes.Activate(SelectionModeId));

    // 컴포넌트를 골랐거나, 복제할 수 없는 것이 섞였다.
    const ObjectHandle component[] = {drag.source, ViewportPanelRoot(*drag.world, drag.source)};
    REQUIRE(OutlinerActions::Select(drag.Target(), component).IsSuccess());
    CHECK(refuses());
    const ObjectHandle mixed[] = {drag.world->WorldSettingsActor(), drag.source};
    REQUIRE(OutlinerActions::Select(drag.Target(), mixed).IsSuccess());
    CHECK(refuses());
    CHECK(drag.ActorCount() == actors && drag.History().UndoCount() <= undos + 2);

    // 막힌 것이 없으면 받는다(위의 누름이 자리를 잃어 거부된 것이 아니다).
    REQUIRE(drag.SelectOnly(drag.source));
    REQUIRE(drag.Press(true));
    drag.Release();
    CHECK(drag.ActorCount() == actors);
}

// 누른 뒤 복제할 수 없게 되면 끌기를 되돌린다.
TEST(LevelViewportGizmo_AltDragFailureChangesNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DragScene drag(env);
    REQUIRE(drag.ready);
    const usize actors = drag.ActorCount();
    const usize undos = drag.History().UndoCount();
    REQUIRE(drag.modes.Activate("A"));
    REQUIRE(drag.Press(true));
    drag.script.editState = EditorModeEditState::Halt;
    drag.Drag(20.0);
    drag.Drag(20.0);
    drag.Release();
    CHECK(!drag.gizmo->IsDragging() && !drag.History().IsOpen());
    CHECK(drag.ActorCount() == actors && drag.IsAt(drag.source, 0.0));
    CHECK(drag.History().UndoCount() == undos);
    CHECK(drag.Selection().Count() == 1 && drag.Selection().Contains(drag.source));
    REQUIRE(drag.modes.Activate(SelectionModeId));
}

// 끄는 중에 Alt를 새로 누르면 그 자리에 사본을 하나 남기고 원래 것을 계속 끈다. 기록은 둘이다.
TEST(LevelViewportGizmo_AltDragDropsDuplicate) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DragScene drag(env);
    REQUIRE(drag.ready);
    const usize actors = drag.ActorCount();
    const usize undos = drag.History().UndoCount();
    const ObjectHandle known[] = {drag.source};

    // 움직이기 전의 Alt는 아무 일도 하지 않는다.
    REQUIRE(drag.Press(false));
    drag.Alt(true);
    CHECK(drag.ActorCount() == actors);
    drag.Alt(false);
    drag.Drag(20.0);
    const double dropped = drag.X(drag.source);
    REQUIRE(dropped > 1.0);

    drag.Alt(true);
    CHECK(drag.ActorCount() == actors + 1 && drag.History().UndoCount() == undos + 1);
    CHECK(drag.Selection().Count() == 1 && drag.Selection().Contains(drag.source));
    const ObjectHandle copy = drag.OnlyOther(known);
    REQUIRE(!copy.IsNull());
    // 누른 채로는 되풀이하지 않는다.
    drag.Drag(20.0);
    CHECK(drag.ActorCount() == actors + 1);
    drag.Release();
    const double released = drag.X(drag.source);
    CHECK(released > dropped + 1.0 && drag.IsAt(copy, dropped));
    CHECK(drag.History().UndoCount() == undos + 2);
    CHECK(drag.History().NextUndoTitle() == DropTitle);

    REQUIRE(drag.Undo());
    CHECK(!drag.IsAlive(copy) && drag.IsAt(drag.source, dropped));
    CHECK(drag.History().NextUndoTitle() == "Move Actors");
    REQUIRE(drag.Undo());
    CHECK(drag.IsAt(drag.source, 0.0) && drag.ActorCount() == actors);
}

// 복제 끌기로 시작했으면 Alt를 떼었다가 다시 눌러야 하나를 더 남긴다. 맞지 않는 조건이면 끌기만
// 이어진다.
TEST(LevelViewportGizmo_AltDragDropsFromTheCopy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DragScene drag(env);
    REQUIRE(drag.ready);
    const usize actors = drag.ActorCount();
    const usize undos = drag.History().UndoCount();
    REQUIRE(drag.modes.Activate("A"));
    REQUIRE(drag.Press(true));
    drag.Drag(20.0);
    REQUIRE(drag.Selection().Count() == 1);
    const ObjectHandle copy = drag.Selection().Elements()[0];
    drag.Alt(false);
    drag.Alt(true);
    CHECK(drag.ActorCount() == actors + 2 && drag.History().UndoCount() == undos + 1);
    CHECK(drag.Selection().Contains(copy));

    drag.script.editState = EditorModeEditState::Halt;
    drag.Alt(false);
    drag.Alt(true);
    CHECK(drag.ActorCount() == actors + 2);
    const double before = drag.X(copy);
    drag.Drag(20.0);
    drag.Release();
    CHECK(drag.X(copy) > before + 1.0 && drag.IsAt(drag.source, 0.0));
    CHECK(drag.History().UndoCount() == undos + 2);
    REQUIRE(drag.modes.Activate(SelectionModeId));
}

} // namespace level_viewport_gizmo_duplicate_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
