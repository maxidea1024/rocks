#include <EditorViewport/EditorViewportSnapCommands.h>

#include <Core/Move.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <EditorViewport/EditorViewportSnapping.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

// 바꾸기의 오류는 EditorViewportSnapping이 로그에 남긴다.
Result<void> MapSwitch(ui::CommandList& list, Guid id, EditorViewportSnapping& snapping,
                       EditorViewportSnapKind kind) noexcept {
    EditorViewportSnapping* target = &snapping;
    return list.Map(id, {.execute = Delegate<void()>::CreateLambda([target, kind]() noexcept {
                             (void)target->Set(kind, !target->IsOn(kind));
                         }),
                         .isChecked = Delegate<bool()>::CreateLambda(
                             [target, kind]() noexcept { return target->IsOn(kind); })});
}

Result<void> MapLocationStep(ui::CommandList& list, Guid id, EditorViewportSnapping& snapping,
                             int32 step) noexcept {
    EditorViewportSnapping* target = &snapping;
    return list.Map(id, {.execute = Delegate<void()>::CreateLambda([target, step]() noexcept {
                             (void)target->SetLocationGridIndex(target->LocationGridIndex() + step);
                         })});
}

Result<void> MapRotationStep(ui::CommandList& list, Guid id, EditorViewportSnapping& snapping,
                             int32 step) noexcept {
    EditorViewportSnapping* target = &snapping;
    return list.Map(id, {.execute = Delegate<void()>::CreateLambda([target, step]() noexcept {
                             (void)target->SetRotationGridIndex(target->Values().rotationGridMode,
                                                                target->RotationGridIndex() + step);
                         })});
}

} // namespace

Result<void> MapEditorViewportSnapCommands(ui::CommandList& list,
                                           EditorViewportSnapping& snapping) noexcept {
    Result<void> mapped = MapSwitch(list, EditorViewportLocationGridSnapCommand, snapping,
                                    EditorViewportSnapKind::Location);
    if (mapped) {
        mapped = MapSwitch(list, EditorViewportRotationGridSnapCommand, snapping,
                           EditorViewportSnapKind::Rotation);
    }

    if (mapped) {
        mapped = MapSwitch(list, EditorViewportScaleGridSnapCommand, snapping,
                           EditorViewportSnapKind::Scale);
    }

    if (mapped) {
        mapped = MapSwitch(list, EditorViewportSurfaceSnappingCommand, snapping,
                           EditorViewportSnapKind::Surface);
    }

    EditorViewportSnapping* target = &snapping;
    if (mapped) {
        mapped = list.Map(EditorViewportRotateToSurfaceNormalCommand,
                          {.execute = Delegate<void()>::CreateLambda(
                               [target]() noexcept { (void)target->ToggleRotateToSurface(); }),
                           .isChecked = Delegate<bool()>::CreateLambda(
                               [target]() noexcept { return target->Values().rotateToSurface; })});
    }

    if (mapped) {
        mapped = MapLocationStep(list, EditorViewportDecrementLocationGridCommand, snapping, -1);
    }

    if (mapped) {
        mapped = MapLocationStep(list, EditorViewportIncrementLocationGridCommand, snapping, 1);
    }

    if (mapped) {
        mapped = MapRotationStep(list, EditorViewportDecrementRotationGridCommand, snapping, -1);
    }

    if (mapped) {
        mapped = MapRotationStep(list, EditorViewportIncrementRotationGridCommand, snapping, 1);
    }

    return mapped;
}

Result<void> MapEditorViewportLevelSnapCommands(ui::CommandList& list,
                                                EditorViewportSnapping& snapping) noexcept {
    auto mapped = MapSwitch(list, EditorViewportActorSnappingCommand, snapping,
                            EditorViewportSnapKind::Actor);
    return mapped ? MapSwitch(list, EditorViewportVertexSnappingCommand, snapping,
                              EditorViewportSnapKind::Vertex)
                  : Move(mapped);
}

} // namespace rocks::editor
