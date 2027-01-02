#include "LevelViewportPanel.h"

#include "../LevelEditorLog.h"
#include "../Selection/LevelSelectionTransform.h"
#include "../Selection/SimulationKeeping.h"
#include "LevelViewportDropLocation.h"
#include "LevelViewportGizmo.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <LevelEditor/LevelEditorIds.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 레벨 viewport의 오른쪽 메뉴다(Docs/Design/RocksStrata 42.13절 — UE
// LevelViewportClickHandlers의 OpenContextMenu와 FLevelEditorContextMenu).
namespace rocks::editor {

namespace LevelViewportPanelMenu_cpp {

namespace {

// Go Here가 카메라에 맞추는 상자의 반 크기(cm)다(UE GoHere_Clicked PushOutSize).
constexpr double GoHereExtent = 500.0;

} // namespace

} // namespace LevelViewportPanelMenu_cpp

using namespace LevelViewportPanelMenu_cpp;

void LevelViewportPanel::OpenMenu(const EditorViewportClick& click,
                                  const render::EditorPickResult& result) noexcept {
    // 결과는 몇 프레임 뒤에 온다. 그사이에 다시 누르기 시작했으면 사용자는 카메라를 움직이는
    // 중이다.
    if (!contextMenu_ || args_.menus == nullptr || tryoutView_ ||
        viewport_->Navigation().AnyButtonDown() || IsDraggingGizmo()) {
        return;
    }

    const IntVec2 size = viewport_->PixelSize();
    const Vec2 shown = viewport_->GetGeometry().size;
    ui::AffineTransform2D toPanel;
    if (size.x <= 0 || size.y <= 0 || !GetGeometry().render.TryInverse(toPanel)) {
        return;
    }

    const Vec2d& pixel = click.pointer.pixel;
    menuContext_ = PlacementContext();
    menuContext_.browsing = args_.browsing;
    menuContext_.notifications = args_.notifications;
    menuContext_.window = this;
    menuContext_.shaper = shaper_;
    menuContext_.location = LevelViewportDropLocation(
        viewport_->Navigation().Camera(), size,
        IntVec2(static_cast<int32>(pixel.x), static_cast<int32>(pixel.y)),
        result.depthValid ? Optional<float>(result.sceneDepth) : Optional<float>());
    const Vec2 inView(static_cast<float>(pixel.x / size.x) * shown.x,
                      static_cast<float>(pixel.y / size.y) * shown.y);
    const Vec2 local = toPanel.Apply(viewport_->GetGeometry().render.Apply(inView));
    if (auto opened = contextMenu_->OpenAt(local, click.pointer.user, ui::FocusCause::Pointer);
        !opened) {
        Log::Warning(LogLevelEditor, "The level viewport menu could not open ({Error})",
                     ErrorCodeName(opened.Error()));
    }
}

Result<SharedPtr<ui::Element>> LevelViewportPanel::MakeMenu() noexcept {
    if (args_.menus == nullptr) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *contextMenu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    MenuFillContext fill;
    Result<void> filled = fill.Add(*this);
    if (filled) {
        filled = fill.Add(menuContext_);
    }

    const SharedPtr<ui::CommandList>* lists[] = {&commands_, &genericCommands_, &levelCommands_};
    for (const SharedPtr<ui::CommandList>* list : lists) {
        if (filled && *list) {
            filled = fill.AddCommands(**list);
        }
    }

    if (filled) {
        const WorldDocument* document = worldSource_->Document();
        const bool selected = document != nullptr && document->Selection().Count() != 0;
        filled = args_.menus->Fill(
            selected ? LevelEditorActorMenuName : LevelEditorEmptySelectionMenuName, menu, fill);
    }

    if (!filled) {
        Log::Warning(LogLevelEditor, "The level viewport menu could not be filled ({Error})",
                     ErrorCodeName(filled.Error()));
        return Result<SharedPtr<ui::Element>>::Failure(filled.Error());
    }

    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

void LevelViewportPanel::FillMenuSection(LevelViewportMenuSection section,
                                         ui::MenuBuilder& menu) noexcept {
    switch (section) {
    case LevelViewportMenuSection::Asset:
        actorMenu_.FillAssetOptions(menu);
        break;
    case LevelViewportMenuSection::View:
        if (commands_) {
            menu.AddCommand(EditorViewportFrameSelectedCommand, *commands_);
        }

        if (levelCommands_) {
            menu.AddCommand(LevelEditorGoHereCommand, *levelCommands_);
            menu.AddCommand(LevelEditorMoveCameraToObjectCommand, *levelCommands_);
            menu.AddCommand(LevelEditorMoveObjectToCameraCommand, *levelCommands_);
        }

        break;
    case LevelViewportMenuSection::Options:
        actorMenu_.FillActorOptions(menu);
        break;
    case LevelViewportMenuSection::Preview:
        if (levelCommands_ && OffersSimulationChanges(*worldSource_, session_)) {
            menu.AddCommand(LevelEditorKeepSimulationChangesCommand, *levelCommands_);
        }

        break;
    case LevelViewportMenuSection::General:
        if (genericCommands_) {
            menu.AddCommand(GenericSelectAllCommand, *genericCommands_);
        }

        break;
    }
}

Result<void> LevelViewportPanel::MapMenuCommands(ui::CommandList& list) noexcept {
    LevelViewportPanel* self = this;
    actorMenu_.Initialize({.owner = this,
                           .source = worldSource_,
                           .context = &menuContext_,
                           .closeMenu = Delegate<void()>::CreateLambda([self]() noexcept {
                               if (self->contextMenu_ && self->contextMenu_->IsOpen()) {
                                   self->contextMenu_->Close();
                               }
                           })});
    auto mapped = actorMenu_.Map(list);
    if (mapped) {
        mapped = list.Map(LevelEditorGoHereCommand,
                          {.execute = Delegate<void()>::CreateLambda(
                               [self]() noexcept { self->GoToMenuLocation(); }),
                           .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                               return self->menuContext_.location.HasValue();
                           })});
    }

    if (mapped) {
        mapped = list.Map(LevelEditorMoveCameraToObjectCommand,
                          {.execute = Delegate<void()>::CreateLambda(
                               [self]() noexcept { self->MoveCameraToObject(); }),
                           .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                               const WorldDocument* document = self->worldSource_->Document();
                               return self->viewport_->Navigation().Camera().IsPerspective() &&
                                      document != nullptr && document->Selection().Count() != 0;
                           })});
    }

    if (mapped) {
        mapped = list.Map(LevelEditorMoveObjectToCameraCommand,
                          {.execute = Delegate<void()>::CreateLambda(
                               [self]() noexcept { self->MoveObjectToCamera(); }),
                           .canExecute = Delegate<bool()>::CreateLambda(
                               [self]() noexcept { return self->CanMoveObjects(); })});
    }

    return mapped;
}

void LevelViewportPanel::GoToMenuLocation() noexcept {
    if (!menuContext_.location.HasValue()) {
        return;
    }

    if (auto framed = viewport_->FrameBox(menuContext_.location.Value(),
                                          Vec3d(GoHereExtent, GoHereExtent, GoHereExtent));
        !framed) {
        Log::Warning(LogLevelEditor, "The camera could not go to the clicked location ({Error})",
                     ErrorCodeName(framed.Error()));
    }
}

void LevelViewportPanel::MoveCameraToObject() noexcept {
    World* world = worldSource_->GetWorld();
    const WorldDocument* document = worldSource_->Document();
    if (world == nullptr || document == nullptr) {
        return;
    }

    LevelSelectionView selected(allocator_);
    Array<ObjectHandle> roots(allocator_);
    Result<void> read = selected.Read(*world, document->Selection().Elements());
    if (read) {
        read = selected.ManipulationRoots(*world, roots);
    }

    if (!read) {
        Log::Warning(LogLevelEditor, "The selection could not be read for the camera ({Error})",
                     ErrorCodeName(read.Error()));
        return;
    }

    EditorViewportCamera camera = viewport_->Navigation().Camera();
    if (roots.IsEmpty() || !camera.IsPerspective()) {
        return;
    }

    auto moved = world->With<SceneComponent>(roots[0], [&camera](SceneComponent& scene) noexcept {
        camera.perspective.location = scene.WorldLocation();
        camera.perspective.rotation = scene.WorldRotation();
    });
    if (!moved) {
        Log::Warning(LogLevelEditor, "The selected object could not be read ({Error})",
                     ErrorCodeName(moved.Error()));
        return;
    }

    ShowCamera(camera);
}

bool LevelViewportPanel::CanMoveObjects() const noexcept {
    const WorldDocument* document = worldSource_->Document();
    return document != nullptr && document->Selection().Count() != 0 && !IsDraggingGizmo();
}

void LevelViewportPanel::MoveObjectToCamera() noexcept {
    const EditorViewportCamera& camera = viewport_->Navigation().Camera();
    const CommandResult moved = MoveLevelSelectionTo(
        allocator_, *worldSource_, camera.ViewLocation(), camera.ViewRotation().ToQuaternion());
    if (!moved.IsSuccess()) {
        Log::Warning(LogLevelEditor,
                     "The selection could not move to the camera ({Status}, {Issue}, {Error})",
                     CommandStatusName(moved.status), CommandIssueName(moved.issue),
                     ErrorCodeName(moved.error));
    }

    viewport_->RequestRedraw();
}

} // namespace rocks::editor
