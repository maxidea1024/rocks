#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialHierarchyMenu.h"

#include "../EditorMaterialLog.h"
#include "../MaterialEditorIcons.h"
#include "MaterialHierarchy.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Object/NativeClass.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral HierarchyText = Loc("MaterialEditor.Hierarchy", "Hierarchy");
constexpr TextLiteral HierarchyToolTip =
    Loc("MaterialEditor.HierarchyToolTip", "Open the parents and the instances in their editors");
constexpr TextLiteral HierarchyParentsHeading =
    Loc("MaterialEditor.Hierarchy.ParentChain", "Parent Chain");
constexpr TextLiteral HierarchyInstancesHeading =
    Loc("MaterialEditor.Hierarchy.Instances", "Material Instances");
constexpr TextLiteral HierarchyFunctionInstancesHeading =
    Loc("MaterialEditor.Hierarchy.FunctionInstances", "Function Instances");
constexpr TextLiteral HierarchyNoParentText =
    Loc("MaterialEditor.Hierarchy.NoParent", "No Parent Found");
constexpr TextLiteral HierarchyNoInstancesText =
    Loc("MaterialEditor.Hierarchy.NoInstances", "No Instances Found");
constexpr TextLiteral HierarchyOpenToolTip = Loc("MaterialEditor.Hierarchy.Open", "Open In Editor");
constexpr TextLiteral HierarchyOpenFailedText =
    Loc("MaterialEditor.Hierarchy.OpenFailed", "The material could not be opened");

constexpr StringView HierarchyEntryName = "Hierarchy";
constexpr StringView HierarchySectionName = "Inheritance";

// 누를 수 없는 글 한 줄이다.
void AddHierarchyNote(ui::MenuBuilder& menu, const TextLiteral& text) noexcept {
    menu.AddEntry(Text(text),
                  {.canExecute = Delegate<bool()>::CreateLambda([]() noexcept { return false; })});
}

} // namespace

Result<void> MaterialHierarchyMenu::Register(MenuRegistry& menus, const MenuOwnerToken& owner,
                                             Place place) noexcept {
    Result<void> added = menus.RegisterMenu(owner, place.menu);
    if (added) {
        added = menus.AddEntry(
            owner, place.toolBar, place.section,
            {.kind = MenuEntryKind::SubMenu,
             .name = HierarchyEntryName,
             .label = Text(HierarchyText),
             .action = {.icon = MaterialEditorHierarchyIcon, .toolTip = Text(HierarchyToolTip)},
             .subMenu = place.menu});
    }

    if (!added) {
        return added;
    }

    MaterialHierarchyMenu* self = this;
    const bool showsParents = place.showsParents;
    return menus.AddDynamicSection(
        owner, place.menu, {.name = HierarchySectionName},
        {.menu = MenuDynamicFill::CreateLambda(
             [self, showsParents](ui::MenuBuilder& menu, const MenuFillContext& context) noexcept {
                 const auto* editor = context.Find<AssetEditorMenuContext>();
                 return editor != nullptr ? self->Fill(menu, editor->asset, showsParents)
                                          : Result<void>::Failure(ErrorCode::NotFound);
             })});
}

Result<void> MaterialHierarchyMenu::Fill(ui::MenuBuilder& menu, AssetId asset,
                                         bool showsParents) noexcept {
    EditorAssetSession* session = shell_.extensions.AssetSession();
    if (session == nullptr || !session->IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    MaterialHierarchy found(allocator_);
    if (auto read =
            ReadMaterialHierarchy(session->Packages(), session->Service().Index(), asset, found);
        !read) {
        return read;
    }

    if (showsParents) {
        menu.BeginSection(Text(HierarchyParentsHeading));
        for (const MaterialHierarchyItem& parent : found.parents) {
            AddItem(menu, parent);
        }

        if (found.parents.IsEmpty()) {
            AddHierarchyNote(menu, HierarchyNoParentText);
        }
    }

    const auto entry = session->Service().Index().FindById(asset);
    const bool isFunction =
        entry && (entry.Value()->type == ObjectTypeIdOf<MaterialFunction>() ||
                  entry.Value()->type == ObjectTypeIdOf<MaterialFunctionInstance>());
    menu.BeginSection(
        Text(isFunction ? HierarchyFunctionInstancesHeading : HierarchyInstancesHeading));
    for (const MaterialHierarchyItem& instance : found.instances) {
        AddItem(menu, instance);
    }

    if (found.instances.IsEmpty()) {
        AddHierarchyNote(menu, HierarchyNoInstancesText);
    }

    return Result<void>::Success();
}

void MaterialHierarchyMenu::AddItem(ui::MenuBuilder& menu,
                                    const MaterialHierarchyItem& item) noexcept {
    MaterialHierarchyMenu* self = this;
    menu.AddEntry(
        Text::FromValue(item.name.View()),
        {.execute = Delegate<void()>::CreateLambda(
             [self, type = item.type, asset = item.asset]() noexcept { self->Open(type, asset); }),
         .toolTip = Text(HierarchyOpenToolTip)});
}

void MaterialHierarchyMenu::Open(TypeId type, AssetId asset) noexcept {
    const Result<void> opened = shell_.kinds.Open(type, asset);
    if (opened) {
        return;
    }

    Log::Error(LogEditorMaterial, "The material {Asset} could not be opened ({Error})", asset,
               ErrorCodeName(opened.Error()));
    if (shell_.notifications == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(HierarchyOpenFailedText);
    info.subText = Text::FromValue(ErrorCodeName(opened.Error()));
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)shell_.notifications->AddShowLogLink(info);
    // 띄우지 못하면 Add가 원인을 남긴다.
    (void)shell_.notifications->Add(Move(info));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
