#include "ProjectRebuildPrompt.h"

namespace rocks::editor {

ProjectRebuildButtons ProjectRebuildPrompt::Buttons(ProjectRebuildPhase phase,
                                                    bool toolAvailable) noexcept {
    const bool prompt = phase == ProjectRebuildPhase::Prompt;
    const bool building = phase == ProjectRebuildPhase::Building;
    return ProjectRebuildButtons{
        .rebuild = {.visible = !building, .enabled = prompt && toolAvailable},
        .openWithout = {.visible = !building, .enabled = prompt},
        .quit = {.visible = !building,
                 .enabled = prompt || phase == ProjectRebuildPhase::RelaunchFailed},
        .cancel = {.visible = building, .enabled = building},
    };
}

} // namespace rocks::editor
