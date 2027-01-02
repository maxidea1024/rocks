#include "ShellElementTree.h"

#include "../ElementTree/ElementTreeView.h"
#include "ShellContent.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelIcons.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ElementTreeNameText = Loc("Shell.Panel.ElementTree.Name", "Element Tree");

} // namespace

Result<void> RegisterShellElementTree(PanelRegistry& panels, ui::UiWindowSet& windows,
                                      ShellElementTree& tree) noexcept {
    ui::UiWindowSet* set = &windows;
    ShellElementTree* holder = &tree;
    PanelDesc desc{
        .id = ElementTreePanelId,
        .displayName = ElementTreeNameText,
        .owner = ShellModuleName,
        .makeContent = PanelContentFactory::CreateLambda(
            [set, holder](const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
                Allocator& allocator = context.allocator;
                auto view =
                    SharedPtr<ElementTreeView>::TryMake(allocator, allocator, *set, context.shaper);
                if (!view) {
                    return Result<SharedPtr<ui::Element>>::Failure(view.Error());
                }

                if (auto ready = view.Value()->Initialize(); !ready) {
                    Log::Error(LogEditorFramework,
                               "The Element Tree panel could not be built ({Error})",
                               ErrorCodeName(ready.Error()));
                    return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
                }

                holder->view = WeakPtr<ElementTreeView>(view.Value());
                return Result<SharedPtr<ui::Element>>::Success(view.Value());
            }),
        .icon = panel_icons::ElementTree,
        .menu = PanelMenuPlace::Debug};
    if (auto registered = panels.Register(Move(desc)); !registered) {
        Log::Error(LogEditorFramework, "Shell panel '{Panel}' could not be registered ({Error})",
                   ElementTreePanelId, ErrorCodeName(registered.Error()));
        return registered;
    }

    return Result<void>::Success();
}

Result<void> MakeElementTreeCommands(Allocator& allocator, const ui::CommandSet& mainFrame,
                                     const ui::BindingManager& bindings, PanelRegistry& panels,
                                     ShellElementTree& tree) noexcept {
    auto list = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, mainFrame, bindings);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    PanelRegistry* registry = &panels;
    auto mapped = list.Value()->Map(
        MainFrameOpenElementTreeCommand,
        {.execute = Delegate<void()>::CreateLambda([registry]() noexcept {
             if (auto opened = registry->Open(ElementTreePanelId); !opened) {
                 Log::Warning(LogEditorFramework,
                              "Open Element Tree could not open the panel ({Error})",
                              ErrorCodeName(opened.Error()));
             }
         })});
    if (!mapped) {
        return mapped;
    }

    tree.commands = Move(list.Value());
    return Result<void>::Success();
}

} // namespace rocks::editor
