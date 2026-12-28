#include <EditorViewport/EditorViewportWorldView.h>

#include <EnginePlume/PlumeWorldSubsystem.h>
#include <World/World.h>

// 편집 viewport의 시점을 World에 알린다(Docs/Design/RocksStrata 37.21절 STD414).
namespace rocks::editor {

void ShareEditorViewportView(World& world, const EditorViewportCamera& camera,
                             IntVec2 size) noexcept {
    auto* plume = world.GetSubsystem<PlumeWorldSubsystem>();
    if (plume == nullptr) {
        return;
    }

    PlumeEditorView view;
    view.location = camera.ViewLocation();
    view.rotation = camera.ViewRotation();
    view.fov = camera.fovDegrees;
    view.viewportSize = Vec2(static_cast<float>(size.x), static_cast<float>(size.y));
    // 유한하지 않은 카메라만 거절된다. 조작이 그런 카메라를 받지 않으므로 따로 알리지 않는다.
    (void)plume->SetEditorView(view);
}

void ForgetEditorViewportView(World& world) noexcept {
    if (auto* plume = world.GetSubsystem<PlumeWorldSubsystem>(); plume != nullptr) {
        plume->ClearEditorView();
    }
}

} // namespace rocks::editor
