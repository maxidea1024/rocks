#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../../EditorBackend/Tests/PlacedPrefabTestSupport.h"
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
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorModeIds.h>
#include <Object/ClassRef.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/LightBake/LightBakePortalComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 레벨 viewport gizmo의 복제 끌기 시험이다(Docs/Design/RocksStrata/61-DuplicateCommand.ko.md
// 61.6·61.8절, 62-DuplicateComponents.ko.md 62.6절): 문턱, 기록 하나, 제자리로 돌아온 끌기, 함께
// 고른 부착 자식, 받지 않는 누름, 실패, 끄는 중의 Alt.
#if ROCKS_WITH_EDITOR_DATA

namespace level_viewport_gizmo_duplicate_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor_session_test;
using namespace rocks::level_viewport_test;

namespace {

constexpr StringView DuplicateDragTitle = "Duplicate and Transform";
constexpr StringView DropTitle = "Drop Duplicate";
// 회전 고리를 찾는 거리(픽셀)다.
constexpr int32 RingSearchPixels = 400;

// 켜 두면 등록에 실패하는 component다(사본을 만들지 못하게 한다).
bool g_failRegister = false;

class FailingPart final : public Component {
    ROCKS_NATIVE_TYPE(FailingPart, Component, 0x3c91e7d25ab8046full, 0xa17f4be8d3065c92ull)

public:
    explicit FailingPart(Allocator& allocator) noexcept : Component(allocator) {
    }

    Result<void> OnRegister() noexcept override {
        return g_failRegister ? Result<void>::Failure(ErrorCode::DependencyFailed)
                              : Component::OnRegister();
    }
};

// 열린 레벨과 창에 붙은 viewport 패널이다. 원점의 Actor 하나를 고른 채 시작한다.
struct DragScene {
    explicit DragScene(AssetEnv& env) noexcept
        : allocator(env.allocator), scene(env), script(env.allocator), modes(env.allocator),
          app(env.allocator) {
        auto shaper =
            SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
        auto host = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
        auto notices =
            shaper ? SharedPtr<ui::NotificationList>::TryMake(
                         env.allocator, env.allocator, SharedPtr<ui::TextShaper>(shaper.Value()),
                         ui::Platform{})
                   : Result<SharedPtr<ui::NotificationList>>::Failure(ErrorCode::OutOfMemory);
        ProvideModeServices(modes);
        auto registered = RegisterScriptedMode(modes, script, "A", 1);
        if (!shaper || !host || !notices || !registered || !scene.Start(env)) {
            return;
        }

        token = Move(registered.Value());
        auto made = SharedPtr<LevelViewportPanel>::TryMake(
            env.allocator, env.allocator, *scene.levels, shaper.Value(),
            LevelViewportPanelArgs{.views = &scene.views,
                                   .commands = &scene.commands,
                                   .tryout = &tryout,
                                   .tracker = &scene.tracker,
                                   .modes = &modes,
                                   .notifications = &notifications});
        if (!made || !made.Value()->Initialize() || !host.Value()->TryAddChild(made.Value()) ||
            !host.Value()->TryAddSlot(notices.Value(), 1)) {
            return;
        }

        panel = made.Value();
        list = notices.Value();
        app.SetClock(clock.Function());
        app.SetRoot(host.Value());
        app.SetNotificationList(list);
        notifications.Attach(list, {});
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
        notifications.Detach();
        app.SetRoot({});
        list.Reset();
        panel.Reset();
        token.Reset();
    }

    ObjectHandle Place(const Vec3d& location) noexcept {
        const CommandResult placed = OutlinerActions::PlaceActor(
            Target(), Document().Revision(), ObjectTypeIdOf<Actor>(), "Actor", location, false);
        world->FlushDeferredEditEffects();
        return placed.created;
    }

    // source의 자리에 parent 아래로 붙는 SceneComponent를 더한다.
    ObjectHandle AddPart(ObjectHandle parent) noexcept {
        auto part = world->AddComponent<SceneComponent>(source);
        if (!part) {
            return {};
        }

        auto attached = world->With<SceneComponent>(part.Value(), [&](SceneComponent& value) {
            return value.AttachTo(parent, AttachmentRules::KeepRelativeTransform(), {});
        });
        world->FlushDeferredEditEffects();
        return attached ? part.Value() : ObjectHandle();
    }

    // source와 그 컴포넌트들을 고르고 원점의 손잡이에 포인터를 둔다.
    bool GrabComponents(Span<const ObjectHandle> components) noexcept {
        Array<ObjectHandle> selected(allocator);
        return selected.TryPushBack(source) && selected.TryAppend(components) &&
               OutlinerActions::Select(Target(), selected.View()).IsSuccess() && Grab(Vec3d());
    }

    ObjectHandle ParentOf(ObjectHandle component) noexcept {
        auto parent = world->With<SceneComponent>(
            component, [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent ? parent.Value() : ObjectHandle();
    }

    bool IsPartAt(ObjectHandle component, double x) noexcept {
        return math::Abs(ViewportPanelWorldLocation(*world, component).x - x) <=
               ViewportPanelGizmoTolerance;
    }

    usize ComponentCount() noexcept {
        auto count = world->With<Actor>(
            source, [](Actor& value) noexcept { return value.Components().Size(); });
        return count ? count.Value() : 0;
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

    // 원점에 놓인 gizmo의 회전 고리에 포인터를 둔다.
    bool GrabRing() noexcept {
        const auto projection = EditorViewportProjection::Make(
            panel->Viewport().Navigation().Camera(), panel->Viewport().PixelSize());
        const Optional<Vec2d> center =
            projection ? projection->WorldToPixel(Vec3d()) : Optional<Vec2d>();
        if (!center) {
            return false;
        }

        for (int32 step = 0; step < RingSearchPixels; ++step) {
            pointer.pixel = Vec2d(center->x + step, center->y);
            gizmo->OnHover(Optional<EditorViewportPointer>(pointer));
            const EditorViewportGizmoPart part = gizmo->Hovered();
            if (part != EditorViewportGizmoPart::None &&
                EditorViewportGizmoModeOf(part) == EditorViewportGizmoMode::Rotate) {
                return true;
            }
        }

        return false;
    }

    // 저장하지 않아 복제할 수 없는 Actor다.
    ObjectHandle SpawnUnsaved() noexcept {
        SpawnParams params;
        params.transient = true;
        auto spawned = world->SpawnActor<Actor>(params);
        return spawned ? spawned.Value() : ObjectHandle();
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

    // 살아 있는 Actor 전부다. World 자신과 연 레벨이 저마다 WorldSettings Actor를 가진다.
    bool ListActors(Array<ObjectHandle>& actors) noexcept {
        bool listed = true;
        world->ForEachActor([&](ObjectHandle actor) noexcept {
            listed = listed && (world->IsPendingDestroy(actor) || actors.TryPushBack(actor).IsOk());
        });
        return listed;
    }

    // known에 없는 Actor 하나다(없거나 여럿이면 null).
    ObjectHandle OnlyOther(Span<const ObjectHandle> known) noexcept {
        ObjectHandle found;
        usize count = 0;
        world->ForEachActor([&](ObjectHandle actor) noexcept {
            bool isKnown = world->IsPendingDestroy(actor);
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
    ViewportPanelTryout tryout;
    EditorNotifications notifications;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::NotificationList> list;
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

    // 회전 고리도 Alt가 없을 때만 잡힌다.
    drag.gizmo->SetMode(EditorViewportGizmoMode::Rotate);
    REQUIRE(drag.GrabRing());
    REQUIRE(drag.Press(false));
    drag.Release();
    CHECK(refuses());
    drag.gizmo->SetMode(EditorViewportGizmoMode::Translate);
    REQUIRE(drag.Grab(Vec3d()));

    // Tryout이 도는 동안 편집 레벨에 사본을 만들지 않는다(새 창에서 돌면 이 viewport는 편집 World를
    // 보인다).
    drag.tryout.inProgress = true;
    CHECK(refuses());
    drag.tryout.inProgress = false;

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

    // 복제할 수 없는 컴포넌트나 Actor가 섞였다.
    auto hidden = drag.world->AddComponent<LightBakePortalComponent>(drag.source);
    REQUIRE(hidden);
    const ObjectHandle components[] = {ViewportPanelRoot(*drag.world, drag.source), hidden.Value()};
    REQUIRE(drag.GrabComponents(components));
    CHECK(refuses());
    const ObjectHandle unsaved = drag.SpawnUnsaved();
    REQUIRE(!unsaved.IsNull());
    const ObjectHandle mixed[] = {unsaved, drag.source};
    REQUIRE(OutlinerActions::Select(drag.Target(), mixed).IsSuccess());
    REQUIRE(drag.Selection().Count() == 2);
    CHECK(refuses());
    CHECK(drag.ActorCount() == actors + 1 && drag.History().UndoCount() == undos + 2);

    // 놓은 prefab 인스턴스는 끌어서 복제하지 않는다(Docs/Design/Prefab 16.45.20절).
    REQUIRE(drag.SelectOnly(drag.source));
    placed_prefab_test::PlacedPrefabMark mark(*drag.world);
    REQUIRE(mark.Place(drag.source));
    CHECK(refuses());
    REQUIRE(mark.Release(drag.source));

    // 막힌 것이 없으면 받는다(위의 누름이 자리를 잃어 거부된 것이 아니다).
    REQUIRE(drag.SelectOnly(drag.source));
    REQUIRE(drag.Press(true));
    drag.Release();
    CHECK(drag.ActorCount() == actors + 1 && drag.list->Count() == 0);
}

// 누른 뒤 복제할 수 없게 되면 끌기를 되돌리고 알린다.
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
    CHECK(drag.list->Count() == 1);
    REQUIRE(drag.modes.Activate(SelectionModeId));
}

// 사본을 만들지 못하면 알린다. 복제 끌기는 되돌리고, 끄는 중의 Alt는 끌기를 이어 간다.
TEST(LevelViewportGizmo_AltDragCopyFails) {
    AssetEnv env;
    REQUIRE(env.Ready());
    // 부모(Component)가 등록돼 있어야 한다. DragScene이 다시 등록해도 된다(이미 있으면 건너뛴다).
    REQUIRE(RegisterWorldTypes(env.modules));
    auto part = RegisterNativeClass<FailingPart>(env.types);
    REQUIRE(part);
    {
        DragScene drag(env);
        REQUIRE(drag.ready);
        REQUIRE(drag.world->AddComponent<FailingPart>(drag.source));
        const usize actors = drag.ActorCount();
        const usize undos = drag.History().UndoCount();
        REQUIRE(drag.Press(true));
        g_failRegister = true;
        drag.Drag(20.0);
        drag.Drag(20.0);
        drag.Release();
        g_failRegister = false;
        CHECK(!drag.gizmo->IsDragging() && !drag.History().IsOpen());
        CHECK(drag.ActorCount() == actors && drag.IsAt(drag.source, 0.0));
        CHECK(drag.History().UndoCount() == undos && drag.list->Count() == 1);
        CHECK(drag.Selection().Count() == 1 && drag.Selection().Contains(drag.source));

        REQUIRE(drag.Grab(Vec3d()) && drag.Press(false));
        drag.Drag(20.0);
        const double dropped = drag.X(drag.source);
        g_failRegister = true;
        drag.Alt(true);
        g_failRegister = false;
        CHECK(drag.ActorCount() == actors && drag.list->Count() == 2);
        CHECK(drag.gizmo->IsDragging());
        drag.Drag(20.0);
        drag.Release();
        CHECK(drag.X(drag.source) > dropped + 1.0);
        CHECK(drag.History().UndoCount() == undos + 2);
    }

    CHECK(env.types.Unregister(part.Value()));
}

// 복제한 뒤의 쓰기가 실패하면 사본까지 되돌린다.
TEST(LevelViewportGizmo_AltDragWriteFailsAfterTheCopy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DragScene drag(env);
    REQUIRE(drag.ready);
    const usize actors = drag.ActorCount();
    const usize undos = drag.History().UndoCount();
    REQUIRE(drag.Press(true));
    drag.Drag(20.0);
    CHECK(drag.ActorCount() == actors + 1);
    // 다른 배타 상호작용이 선 동안의 명령은 Busy로 거부된다.
    REQUIRE(drag.History().BeginExclusiveInteraction());
    drag.Drag(20.0);
    drag.History().EndExclusiveInteraction();
    drag.Release();
    CHECK(!drag.gizmo->IsDragging() && !drag.History().IsOpen());
    CHECK(drag.ActorCount() == actors && drag.IsAt(drag.source, 0.0));
    CHECK(drag.History().UndoCount() == undos);
    CHECK(drag.Selection().Count() == 1 && drag.Selection().Contains(drag.source));
}

// 끄는 중에 Alt를 새로 누르면 그 자리에 사본을 하나 남기고 원래 것을 계속 끈다. 기록은 둘이다.
TEST(LevelViewportGizmo_AltDragDropsDuplicate) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DragScene drag(env);
    REQUIRE(drag.ready);
    const usize actors = drag.ActorCount();
    const usize undos = drag.History().UndoCount();
    Array<ObjectHandle> known(env.allocator);
    REQUIRE(drag.ListActors(known));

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
    const ObjectHandle copy = drag.OnlyOther(known.View());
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

// 컴포넌트를 골랐으면 그 사본만 움직인다. Actor는 늘지 않고 기록은 하나다.
TEST(LevelViewportGizmo_AltDragComponent) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DragScene drag(env);
    REQUIRE(drag.ready);
    const ObjectHandle root = ViewportPanelRoot(*drag.world, drag.source);
    const ObjectHandle part = drag.AddPart(root);
    REQUIRE(!part.IsNull());
    const ObjectHandle components[] = {part};
    REQUIRE(drag.GrabComponents(components));
    const usize actors = drag.ActorCount();
    const usize count = drag.ComponentCount();
    const usize undos = drag.History().UndoCount();

    REQUIRE(drag.Press(true));
    drag.Drag(20.0);
    drag.Drag(20.0);
    REQUIRE(drag.Selection().Count() == 2);
    CHECK(drag.Selection().Elements()[0] == drag.source);
    const ObjectHandle copy = drag.Selection().Elements()[1];
    drag.Release();
    CHECK(copy != part && drag.world->GetOwningActor(copy) == drag.source);
    CHECK(drag.ParentOf(copy) == root);
    const double placed = ViewportPanelWorldLocation(*drag.world, copy).x;
    CHECK(placed > 1.0 && drag.IsPartAt(part, 0.0) && drag.IsAt(drag.source, 0.0));
    CHECK(drag.ActorCount() == actors && drag.ComponentCount() == count + 1);
    CHECK(drag.History().UndoCount() == undos + 1);
    CHECK(drag.History().NextUndoTitle() == DuplicateDragTitle);

    REQUIRE(drag.Undo());
    CHECK(drag.ComponentCount() == count && drag.IsPartAt(part, 0.0));
    CHECK(drag.Selection().Count() == 2 && drag.Selection().Contains(part));
    REQUIRE(drag.Redo());
    CHECK(drag.ComponentCount() == count + 1 && drag.IsPartAt(copy, placed));
    CHECK(drag.IsPartAt(part, 0.0) && drag.Selection().Contains(copy));
}

// 루트를 끌어 복제하면 사본이 루트에 붙어 움직이고 Actor는 서 있다.
TEST(LevelViewportGizmo_AltDragComponentRoot) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DragScene drag(env);
    REQUIRE(drag.ready);
    const ObjectHandle root = ViewportPanelRoot(*drag.world, drag.source);
    const ObjectHandle components[] = {root};
    REQUIRE(drag.GrabComponents(components));
    const usize count = drag.ComponentCount();
    REQUIRE(drag.Press(true));
    drag.Drag(20.0);
    drag.Release();
    REQUIRE(drag.Selection().Count() == 2 && drag.ComponentCount() == count + 1);
    const ObjectHandle copy = drag.Selection().Elements()[1];
    CHECK(copy != root && drag.ParentOf(copy) == root);
    CHECK(ViewportPanelWorldLocation(*drag.world, copy).x > 1.0);
    CHECK(drag.IsAt(drag.source, 0.0));
}

// 끄는 중에 Alt를 누르면 사본이 그 자리에 남고 원래 것이 이어서 움직인다. 부모도 함께 끌면 사본은
// 부모의 사본에 붙어 남는다.
TEST(LevelViewportGizmo_AltDragComponentDropsDuplicate) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DragScene drag(env);
    REQUIRE(drag.ready);
    const ObjectHandle root = ViewportPanelRoot(*drag.world, drag.source);
    const ObjectHandle parent = drag.AddPart(root);
    const ObjectHandle child = drag.AddPart(parent);
    REQUIRE(!parent.IsNull() && !child.IsNull());
    const ObjectHandle components[] = {parent, child};
    REQUIRE(drag.GrabComponents(components));
    const usize count = drag.ComponentCount();
    const usize undos = drag.History().UndoCount();

    REQUIRE(drag.Press(false));
    drag.Drag(20.0);
    const double dropped = ViewportPanelWorldLocation(*drag.world, parent).x;
    REQUIRE(dropped > 1.0);
    drag.Alt(true);
    CHECK(drag.ComponentCount() == count + 2 && drag.History().UndoCount() == undos + 1);
    CHECK(drag.Selection().Count() == 3 && drag.Selection().Contains(parent) &&
          drag.Selection().Contains(child));
    drag.Drag(20.0);
    drag.Release();
    CHECK(drag.ComponentCount() == count + 2);
    CHECK(ViewportPanelWorldLocation(*drag.world, parent).x > dropped + 1.0);
    CHECK(drag.History().UndoCount() == undos + 2);
    CHECK(drag.History().NextUndoTitle() == DropTitle);

    usize copies = 0;
    Array<ObjectHandle> all(drag.allocator);
    REQUIRE(drag.world->With<Actor>(
        drag.source, [&all](Actor& value) noexcept { return all.TryAppend(value.Components()); }));
    for (const ObjectHandle component : all) {
        if (component != root && component != parent && component != child) {
            ++copies;
            CHECK(drag.IsPartAt(component, dropped));
            CHECK(drag.ParentOf(component) != parent && drag.ParentOf(component) != child);
        }
    }

    CHECK(copies == 2);
    REQUIRE(drag.Undo());
    CHECK(drag.ComponentCount() == count && drag.IsPartAt(parent, dropped));
}

// 사본이 끌리는 것 아래에 붙으면 남기지 않고 끌기만 이어진다.
TEST(LevelViewportGizmo_AltDragComponentKeepsDragging) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DragScene drag(env);
    REQUIRE(drag.ready);
    const ObjectHandle root = ViewportPanelRoot(*drag.world, drag.source);
    const ObjectHandle top = drag.AddPart(root);
    const ObjectHandle middle = drag.AddPart(top);
    const ObjectHandle leaf = drag.AddPart(middle);
    REQUIRE(!top.IsNull() && !middle.IsNull() && !leaf.IsNull());
    const usize count = drag.ComponentCount();
    const auto keepsDragging = [&](Span<const ObjectHandle> components) noexcept {
        if (!drag.GrabComponents(components) || !drag.Press(false)) {
            return false;
        }

        const usize undos = drag.History().UndoCount();
        drag.Drag(20.0);
        const double before = ViewportPanelWorldLocation(*drag.world, leaf).x;
        drag.Alt(true);
        drag.Drag(20.0);
        const bool moved = ViewportPanelWorldLocation(*drag.world, leaf).x > before + 1.0;
        drag.Release();
        return moved && drag.ComponentCount() == count && drag.History().UndoCount() == undos + 1 &&
               drag.Undo();
    };

    const ObjectHandle farAncestor[] = {top, leaf};
    CHECK(keepsDragging(farAncestor));
    const ObjectHandle rootOnly[] = {root};
    CHECK(keepsDragging(rootOnly));
    CHECK(drag.list->Count() == 0);
}

} // namespace level_viewport_gizmo_duplicate_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
