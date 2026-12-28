#include <EditorViewport/EditorViewportViewCommands.h>

#include "EditorViewportLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportDisplay.h>
#include <EditorViewport/EditorViewportView.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

// group의 보기 모드를 넣는다.
Result<void> MapViewModes(ui::CommandList& list, EditorViewportDisplay& display,
                          EditorViewportViewModeGroup group) noexcept {
    EditorViewportDisplay* target = &display;
    for (const EditorViewportViewModeCommand& command : EditorViewportViewModeCommands) {
        if (command.group != group) {
            continue;
        }

        const render::RenderViewMode mode = command.mode;
        auto mapped = list.Map(
            command.id, {.execute = Delegate<void()>::CreateLambda([target, mode]() noexcept {
                             if (auto changed = target->SetViewMode(mode); !changed) {
                                 Log::Warning(LogEditorViewport,
                                              "The view mode could not be changed ({Error})",
                                              ErrorCodeName(changed.Error()));
                             }
                         }),
                         .isChecked = Delegate<bool()>::CreateLambda([target, mode]() noexcept {
                             return target->ViewMode() == mode && target->Visualization().IsNone();
                         })});
        if (!mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> MapEditorViewportDisplayCommands(ui::CommandList& list,
                                              EditorViewportDisplay& display) noexcept {
    if (auto mapped = MapViewModes(list, display, EditorViewportViewModeGroup::Common); !mapped) {
        return mapped;
    }

    EditorViewportDisplay* target = &display;
    return list.Map(EditorViewportUseDefaultShowFlagsCommand,
                    {.execute = Delegate<void()>::CreateLambda(
                         [target]() noexcept { target->UseDefaultShowFlags(); })});
}

Result<void> MapEditorViewportViewCommands(ui::CommandList& list,
                                           EditorViewportView& view) noexcept {
    EditorViewportView* target = &view;
    for (const EditorViewportTypeCommand& command : EditorViewportTypeCommands) {
        const EditorViewportType type = command.type;
        auto mapped = list.Map(
            command.id, {.execute = Delegate<void()>::CreateLambda(
                             [target, type]() noexcept { target->SetViewportType(type); }),
                         .isChecked = Delegate<bool()>::CreateLambda([target, type]() noexcept {
                             return target->ViewportType() == type;
                         })});
        if (!mapped) {
            return mapped;
        }
    }

    if (auto mapped = MapEditorViewportDisplayCommands(list, view); !mapped) {
        return mapped;
    }

    if (auto mapped = list.Map(EditorViewportToggleRealtimeCommand,
                               {.execute = Delegate<void()>::CreateLambda([target]() noexcept {
                                    target->SetRealtime(!target->IsRealtime());
                                }),
                                .canExecute = Delegate<bool()>::CreateLambda(
                                    [target]() noexcept { return !target->HasRealtimeOverride(); }),
                                .isChecked = Delegate<bool()>::CreateLambda(
                                    [target]() noexcept { return target->IsRealtime(); })});
        !mapped) {
        return mapped;
    }

    // 노출 토글이다(UE SEditorViewport::ChangeExposureSetting — 켜짐 = 게임 설정).
    if (auto mapped =
            list.Map(EditorViewportToggleGameExposureCommand,
                     {.execute = Delegate<void()>::CreateLambda([target]() noexcept {
                          EditorViewportExposure exposure = target->Exposure();
                          exposure.fixed = !exposure.fixed;
                          if (auto changed = target->SetExposure(exposure); !changed) {
                              Log::Warning(LogEditorViewport,
                                           "The viewport exposure could not be changed ({Error})",
                                           ErrorCodeName(changed.Error()));
                              return;
                          }

                          target->CommitExposure();
                      }),
                      .isChecked = Delegate<bool()>::CreateLambda(
                          [target]() noexcept { return !target->Exposure().fixed; })});
        !mapped) {
        return mapped;
    }

    return list.Map(EditorViewportToggleGridCommand,
                    {.execute = Delegate<void()>::CreateLambda(
                         [target]() noexcept { target->SetGridVisible(!target->IsGridVisible()); }),
                     .isChecked = Delegate<bool()>::CreateLambda(
                         [target]() noexcept { return target->IsGridVisible(); })});
}

Result<void> MapEditorViewportLevelCommands(ui::CommandList& list,
                                            EditorViewportView& view) noexcept {
    if (auto mapped = MapViewModes(list, view, EditorViewportViewModeGroup::Optimization);
        !mapped) {
        return mapped;
    }

    EditorViewportView* target = &view;
    if (auto mapped = list.Map(EditorViewportToggleVolumeLightmapSamplesCommand,
                               {.execute = Delegate<void()>::CreateLambda([target]() noexcept {
                                    target->SetVolumeLightmapSamplesVisible(
                                        !target->IsVolumeLightmapSamplesVisible());
                                }),
                                .isChecked = Delegate<bool()>::CreateLambda([target]() noexcept {
                                    return target->IsVolumeLightmapSamplesVisible();
                                })});
        !mapped) {
        return mapped;
    }

    return list.Map(EditorViewportToggleVirtualTexturePrimitivesCommand,
                    {.execute = Delegate<void()>::CreateLambda([target]() noexcept {
                         target->SetVirtualTexturePrimitivesVisible(
                             !target->IsVirtualTexturePrimitivesVisible());
                     }),
                     .isChecked = Delegate<bool()>::CreateLambda([target]() noexcept {
                         return target->IsVirtualTexturePrimitivesVisible();
                     })});
}

} // namespace rocks::editor
