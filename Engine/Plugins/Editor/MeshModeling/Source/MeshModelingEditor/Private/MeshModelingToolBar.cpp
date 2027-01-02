#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshModelingToolBar.h"

#include "MeshModelingWindows.h"
#include "SkeletalMeshModeling.h"

#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Move.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Localization/Loc.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Menus/MenuAction.h>

namespace rocks::editor {

namespace {

constexpr StringView ToolBarOwner = "MeshModeling";
constexpr StringView ToolBarSection = "MeshModeling";
constexpr ui::VectorImageKey EditingToolsIcon =
    ui::VectorImageKey::FromPath("MeshModeling/EditingTools");
// UE FSkeletalMeshModelingToolsCommands의 이름과 도움말이다.
constexpr TextLiteral EditingToolsText = Loc("MeshTools.EditingTools", "Enable Editing Tools");
constexpr TextLiteral EditingToolsToolTip =
    Loc("MeshTools.EditingTools.ToolTip", "Toggles editing tools on or off.");

Result<void> FillToolBar(const MeshModelingWindows& windows, ui::ToolBarBuilder& bar,
                         const MenuFillContext& fill) noexcept {
    const auto* const context = fill.Find<AssetEditorMenuContext>();
    const SharedPtr<SkeletalMeshModelingLink> link =
        windows.Find(context != nullptr ? context->docks : nullptr);
    if (!link) {
        return Result<void>::Success();
    }

    bar.BeginSection(ToolBarSection);
    bar.AddButton(Text(EditingToolsText), EditingToolsIcon,
                  {.execute = Delegate<void()>::CreateLambda([link]() noexcept {
                       if (link->modeling != nullptr) {
                           link->modeling->SetToolsOn(!link->modeling->AreToolsOn());
                       }
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda([link]() noexcept {
                       return link->modeling != nullptr && link->modeling->CanToggleTools();
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda([link]() noexcept {
                       return link->modeling != nullptr && link->modeling->AreToolsOn();
                   }),
                   .check = ui::MenuCheckKind::Check},
                  Text(EditingToolsToolTip));
    return Result<void>::Success();
}

} // namespace

Result<MenuOwnerToken> AddMeshModelingToolBar(MenuRegistry& menus,
                                              const MeshModelingWindows& windows,
                                              const ModuleLease& lease) noexcept {
    auto owner = menus.CreateOwner(ToolBarOwner, lease);
    if (!owner) {
        return owner;
    }

    auto added = menus.AddDynamicSection(
        owner.Value(), SkeletalMeshEditorToolBarName, {.name = ToolBarSection},
        {.toolBar = ToolBarDynamicFill::CreateLambda(
             [&windows](ui::ToolBarBuilder& bar, const MenuFillContext& fill) noexcept {
                 return FillToolBar(windows, bar, fill);
             })});
    return added ? Move(owner) : Result<MenuOwnerToken>::Failure(added.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
