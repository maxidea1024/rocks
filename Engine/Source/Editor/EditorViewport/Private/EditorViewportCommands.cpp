#include <EditorViewport/EditorViewportCommands.h>

#include <UiFramework/Application/Commands.h>

// 편집 viewport 명령 정의다(Docs/Design/RocksStrata 37.12절 3).
namespace rocks::editor {

namespace {

// 테이블이 보기 종류 일곱·렌더러 보기 모드 전부를 덮는다(아래 찾기가 늘 맞는다).
static_assert(sizeof(EditorViewportTypeCommands) / sizeof(EditorViewportTypeCommands[0]) ==
              static_cast<size_t>(EditorViewportType::Back) + 1);
static_assert(sizeof(EditorViewportViewModeCommands) / sizeof(EditorViewportViewModeCommands[0]) ==
              static_cast<size_t>(render::LastRenderViewMode) + 1);
static_assert(sizeof(EditorViewportGizmoModeCommands) /
                  sizeof(EditorViewportGizmoModeCommands[0]) ==
              static_cast<size_t>(EditorViewportGizmoMode::Scale) + 1);
static_assert(sizeof(EditorViewportGizmoSpaceCommands) /
                  sizeof(EditorViewportGizmoSpaceCommands[0]) ==
              static_cast<size_t>(EditorViewportGizmoSpace::Parent) + 1);
static_assert(static_cast<size_t>(EditorViewportType::Back) + 1 + render::LastRenderViewMode + 1 +
                  5 + static_cast<size_t>(EditorViewportGizmoMode::Scale) + 1 + 2 +
                  static_cast<size_t>(EditorViewportGizmoSpace::Parent) + 1 + 7 +
                  sizeof(EditorViewportSnapCommands) / sizeof(EditorViewportSnapCommands[0]) ==
              EditorViewportCommandCount);

Result<void> AddViewportCommand(ui::CommandSet& set, Guid id, TextLiteral label,
                                TextLiteral description, ui::KeyChord chord) noexcept {
    if (set.Find(id) != nullptr) {
        return Result<void>::Success();
    }

    return set.Add(id, Text(label), Text(description), {.primary = chord, .secondary = {}},
                   Text(EditorViewportCommandsCategoryText));
}

} // namespace

Result<void> DefineEditorViewportCommands(ui::CommandSet& set) noexcept {
    for (const EditorViewportTypeCommand& command : EditorViewportTypeCommands) {
        if (auto added = AddViewportCommand(set, command.id, command.label, command.description,
                                            command.chord);
            !added) {
            return added;
        }
    }

    for (const EditorViewportViewModeCommand& command : EditorViewportViewModeCommands) {
        if (auto added = AddViewportCommand(set, command.id, command.label, command.description,
                                            command.chord);
            !added) {
            return added;
        }
    }

    if (auto added = AddViewportCommand(
            set, EditorViewportToggleRealtimeCommand, EditorViewportRealtimeLabelText,
            EditorViewportRealtimeDescriptionText, EditorViewportRealtimeChord);
        !added) {
        return added;
    }

    if (auto added = AddViewportCommand(
            set, EditorViewportFrameSelectedCommand, EditorViewportFrameSelectedLabelText,
            EditorViewportFrameSelectedDescriptionText, EditorViewportFrameSelectedChord);
        !added) {
        return added;
    }

    if (auto added =
            AddViewportCommand(set, EditorViewportToggleGridCommand, EditorViewportGridLabelText,
                               EditorViewportGridDescriptionText, ui::KeyChord{});
        !added) {
        return added;
    }

    if (auto added =
            AddViewportCommand(set, EditorViewportUseDefaultShowFlagsCommand,
                               EditorViewportUseDefaultShowFlagsLabelText,
                               EditorViewportUseDefaultShowFlagsDescriptionText, ui::KeyChord{});
        !added) {
        return added;
    }

    if (auto added =
            AddViewportCommand(set, EditorViewportToggleVolumeLightmapSamplesCommand,
                               EditorViewportVolumeLightmapSamplesLabelText,
                               EditorViewportVolumeLightmapSamplesDescriptionText, ui::KeyChord{});
        !added) {
        return added;
    }

    if (auto added = AddViewportCommand(set, EditorViewportToggleVirtualTexturePrimitivesCommand,
                                        EditorViewportVirtualTexturePrimitivesLabelText,
                                        EditorViewportVirtualTexturePrimitivesDescriptionText,
                                        ui::KeyChord{});
        !added) {
        return added;
    }

    if (auto added = AddViewportCommand(set, EditorViewportToggleGameExposureCommand,
                                        EditorViewportGameExposureLabelText,
                                        EditorViewportGameExposureDescriptionText, ui::KeyChord{});
        !added) {
        return added;
    }

    if (auto added =
            AddViewportCommand(set, EditorViewportToggleFloorCommand, EditorViewportFloorLabelText,
                               EditorViewportFloorDescriptionText, EditorViewportFloorChord);
        !added) {
        return added;
    }

    if (auto added = AddViewportCommand(
            set, EditorViewportToggleEnvironmentCommand, EditorViewportEnvironmentLabelText,
            EditorViewportEnvironmentDescriptionText, EditorViewportEnvironmentChord);
        !added) {
        return added;
    }

    if (auto added = AddViewportCommand(
            set, EditorViewportTogglePostProcessingCommand, EditorViewportPostProcessingLabelText,
            EditorViewportPostProcessingDescriptionText, EditorViewportPostProcessingChord);
        !added) {
        return added;
    }

    if (auto added = AddViewportCommand(
            set, EditorViewportNextProfileCommand, EditorViewportNextProfileLabelText,
            EditorViewportNextProfileDescriptionText, EditorViewportNextProfileChord);
        !added) {
        return added;
    }

    if (auto added = AddViewportCommand(
            set, EditorViewportPreviousProfileCommand, EditorViewportPreviousProfileLabelText,
            EditorViewportPreviousProfileDescriptionText, EditorViewportPreviousProfileChord);
        !added) {
        return added;
    }

    for (const EditorViewportGizmoModeCommand& command : EditorViewportGizmoModeCommands) {
        if (auto added = AddViewportCommand(set, command.id, command.label, command.description,
                                            command.chord);
            !added) {
            return added;
        }
    }

    if (auto added = AddViewportCommand(
            set, EditorViewportCycleGizmoModeCommand, EditorViewportCycleGizmoModeLabelText,
            EditorViewportCycleGizmoModeDescriptionText, EditorViewportCycleGizmoModeChord);
        !added) {
        return added;
    }

    for (const EditorViewportGizmoSpaceCommand& command : EditorViewportGizmoSpaceCommands) {
        if (auto added = AddViewportCommand(set, command.id, command.label, command.description,
                                            ui::KeyChord{});
            !added) {
            return added;
        }
    }

    for (const EditorViewportSnapCommand& command : EditorViewportSnapCommands) {
        if (auto added = AddViewportCommand(set, command.id, command.label, command.description,
                                            command.chord);
            !added) {
            return added;
        }
    }

    return AddViewportCommand(set, EditorViewportCycleCoordinateSystemCommand,
                              EditorViewportCycleCoordinateSystemLabelText,
                              EditorViewportCycleCoordinateSystemDescriptionText,
                              EditorViewportCycleCoordinateSystemChord);
}

const EditorViewportTypeCommand& EditorViewportTypeCommandOf(EditorViewportType type) noexcept {
    for (const EditorViewportTypeCommand& command : EditorViewportTypeCommands) {
        if (command.type == type) {
            return command;
        }
    }

    // 보기 종류 일곱이 모두 테이블에 있다 — 여기 오지 않는다.
    return EditorViewportTypeCommands[0];
}

const EditorViewportViewModeCommand&
EditorViewportViewModeCommandOf(render::RenderViewMode mode) noexcept {
    for (const EditorViewportViewModeCommand& command : EditorViewportViewModeCommands) {
        if (command.mode == mode) {
            return command;
        }
    }

    // 렌더러 보기 모드가 모두 테이블에 있다 — 여기 오지 않는다.
    return EditorViewportViewModeCommands[0];
}

} // namespace rocks::editor
