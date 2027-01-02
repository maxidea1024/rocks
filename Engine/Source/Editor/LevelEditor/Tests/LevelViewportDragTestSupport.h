#pragma once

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

// 레벨 viewport의 gizmo를 실제 패널에서 끄는 시험이 함께 쓰는 장면이다(복제 끌기, 장면 스냅).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::level_viewport_test {

// 회전 고리를 찾는 거리(픽셀)다.
inline constexpr int32 RingSearchPixels = 400;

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

} // namespace rocks::level_viewport_test

#endif
