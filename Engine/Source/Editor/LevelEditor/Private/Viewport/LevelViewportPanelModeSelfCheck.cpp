#include "../LevelEditorLog.h"
#include "../Placement/PlacementMenus.h"
#include "LevelViewportPanel.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <LevelEditor/LevelEditorIds.h>
#include <World/Actor.generated.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>

// 등록된 편집 모드마다의 self-check다(Docs/Design/RocksStrata 51.9절): 넓은 바닥을 놓고 모드를
// 하나씩 켜서, 켜지는지와 화면이 열리는지 보고, 모드의 SelfCheck를 부른다.
namespace rocks::editor {

namespace {

constexpr StringView ModeSelfCheckGroundPath = "/Engine/BasicShapes/Cube";
// 바닥은 한 변 100 cm인 큐브를 늘린 것이다. 윗면이 z = 0이다.
constexpr Vec3d ModeSelfCheckGroundLocation(0.0, 0.0, -50.0);
constexpr Vec3d ModeSelfCheckGroundScale(150.0, 150.0, 1.0);
constexpr Vec3d ModeSelfCheckLightLocation(0.0, 0.0, 500.0);
// 바닥 가운데를 내려다본다. 화면 가운데가 원점이다.
constexpr EditorViewportTransform ModeSelfCheckView{Vec3d(-900.0, 0.0, 900.0),
                                                    Rotator<double>(-45.0, 0.0, 0.0), Vec3d()};

} // namespace

bool LevelViewportPanel::CheckRegisteredModes(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {What}", what);
            passed = false;
        }

        return condition;
    };

    WorldDocument* const document = session_.Document();
    World* const world = session_.GetWorld();
    if (!expect(args_.modes != nullptr && context.panels != nullptr && document != nullptr &&
                    world != nullptr,
                "the level viewport has a level and the editor modes")) {
        return false;
    }

    EditorModeManager& modes = *args_.modes;
    CommandHeader header;
    header.document = document->Id();
    const auto undoTo = [this, document, &header](usize count) noexcept {
        while (document->History().UndoCount() > count) {
            if (!session_.Commands().Undo(header).IsSuccess()) {
                return false;
            }
        }

        return document->History().UndoCount() == count;
    };

    const EditorViewportCamera cameraBefore = viewport_->Navigation().Camera();
    EditorViewportCamera camera = cameraBefore;
    camera.type = EditorViewportType::Perspective;
    camera.perspective = ModeSelfCheckView;
    const usize undoBefore = document->History().UndoCount();
    const LevelEditorMenuContext menuContext{
        .levels = &session_, .types = session_.Types(), .assets = args_.assets};
    const SelectionSet& selection = document->Selection();
    const bool lit =
        PlacementMenus::PlaceActor(allocator_, menuContext, GeneratedType<DirectionalLight>::Id(),
                                   ModeSelfCheckLightLocation)
            .IsSuccess();
    const bool placed =
        lit &&
        PlacementMenus::PlaceAsset(allocator_, menuContext, GeneratedType<StaticMeshActor>::Id(),
                                   ModeSelfCheckGroundPath, ModeSelfCheckGroundLocation)
            .IsSuccess() &&
        selection.Count() == 1;
    const ObjectHandle ground = placed ? selection.Elements()[0] : ObjectHandle();
    const auto root =
        world->With<Actor>(ground, [](Actor& value) noexcept { return value.RootComponent(); });
    // 놓기를 되돌리면 Actor가 통째로 사라지므로 크기는 따로 기록하지 않는다.
    const auto scaled = world->With<SceneComponent>(
        root ? root.Value() : ObjectHandle(), [](SceneComponent& value) noexcept {
            return value.SetRelativeTransform(Transform(
                Quatd::Identity(), ModeSelfCheckGroundLocation, ModeSelfCheckGroundScale));
        });
    const IntVec2 size = viewport_->PixelSize();
    const bool ready = expect(scaled.IsOk() && viewport_->SetCamera(camera).IsOk() &&
                                  ClickUntilPicked(context, {size.x / 2, size.y / 2}, ground),
                              "a ground for the editor modes is drawn");

    const usize undoReady = document->History().UndoCount();
    // 0번은 Selection이다.
    for (usize index = 1; ready && index < modes.Count(); ++index) {
        String id(allocator_);
        StringBuilder<128> file(allocator_);
        if (!expect(id.TryAssign(modes.At(index).id).IsOk() &&
                        file.TryAppendFormat("EditorMode{}.ppm", id.View()).IsOk(),
                    "the name of the editor mode is copied")) {
            break;
        }

        const auto started = modes.Activate(id.View());
        if (!started || modes.ActiveId() != id.View() || !context.drawFrames.Execute()) {
            Log::Error(LogLevelEditor,
                       "Shell self-test check failed: the editor mode '{Mode}' starts ({Error})",
                       id.View(), ErrorCodeName(started ? ErrorCode::None : started.Error()));
            passed = false;
            continue;
        }

        EditorMode& mode = *modes.Active();
        expect(context.panels->IsOpen(EditorModesPanelId) == mode.HasPanel(),
               "the Modes panel is open while a mode with a panel is active");
        expect(!context.capture.IsBound() || context.capture.Execute(file.View()),
               "the editor mode is captured");
        if (!mode.SelfCheck(*viewport_, context)) {
            Log::Error(LogLevelEditor,
                       "Shell self-test check failed: the checks of the editor mode '{Mode}' pass",
                       id.View());
            passed = false;
        }

        expect(modes.Activate(SelectionModeId).IsOk() && undoTo(undoReady) &&
                   viewport_->SetCamera(camera).IsOk() && context.drawFrames.Execute(),
               "Selection returns and undo removes what the editor mode left");
    }

    expect(undoTo(undoBefore) && viewport_->SetCamera(cameraBefore).IsOk() &&
               context.drawFrames.Execute(),
           "undo removes the ground of the editor modes");
    return passed;
}

} // namespace rocks::editor
