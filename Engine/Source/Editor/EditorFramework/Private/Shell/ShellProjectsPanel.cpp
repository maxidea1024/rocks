#include "ShellProjectsPanel.h"

#include "../Projects/ProjectsView.h"
#include "ShellContent.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ProjectsNameText = Loc("Shell.Panel.Projects.Name", "Projects");

} // namespace

Result<void> RegisterShellProjects(PanelRegistry& panels, RecentProjects& recent,
                                   ShellProjectSwitch& projects) noexcept {
    RecentProjects* store = &recent;
    ShellProjectSwitch* switcher = &projects;
    PanelDesc desc{.id = ProjectsPanelId,
                   .displayName = ProjectsNameText,
                   .owner = ShellModuleName,
                   .makeContent = PanelContentFactory::CreateLambda(
                       [store, switcher](
                           const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
                           Allocator& allocator = context.allocator;
                           auto view = SharedPtr<ProjectsView>::TryMake(
                               allocator, allocator, context.shaper, *store, *switcher);
                           if (!view) {
                               return Result<SharedPtr<ui::Element>>::Failure(view.Error());
                           }

                           if (auto ready = view.Value()->Initialize(); !ready) {
                               Log::Error(LogEditorFramework,
                                          "The Projects panel could not be built ({Error})",
                                          ErrorCodeName(ready.Error()));
                               return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
                           }

                           return Result<SharedPtr<ui::Element>>::Success(view.Value());
                       })};
    if (auto registered = panels.Register(Move(desc)); !registered) {
        Log::Error(LogEditorFramework, "Shell panel '{Panel}' could not be registered ({Error})",
                   ProjectsPanelId, ErrorCodeName(registered.Error()));
        return registered;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
