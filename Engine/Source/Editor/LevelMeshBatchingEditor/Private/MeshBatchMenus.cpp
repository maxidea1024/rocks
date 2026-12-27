#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshBatchMenus.h"

#include "MeshBatchCommands.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral LevelHeadingText = Loc("LevelMeshBatchingEditor.Menu.LevelHeading", "Level");
constexpr TextLiteral BatchHeadingText =
    Loc("LevelMeshBatchingEditor.Menu.BatchHeading", "Mesh Batch");
constexpr TextLiteral BuildHeadingText =
    Loc("LevelMeshBatchingEditor.Menu.BuildHeading", "Mesh Batches");
constexpr TextLiteral CreateText =
    Loc("LevelMeshBatchingEditor.Menu.Create", "Create Mesh Batch...");
constexpr TextLiteral CreateTip =
    Loc("LevelMeshBatchingEditor.Menu.CreateTip",
        "Creates a prefab that draws the static meshes of this level as instances.");
constexpr TextLiteral UpdateText =
    Loc("LevelMeshBatchingEditor.Menu.Update", "Update Mesh Batches");
constexpr TextLiteral UpdateTip = Loc("LevelMeshBatchingEditor.Menu.UpdateTip",
                                      "Updates every mesh batch that was made from this level.");
constexpr TextLiteral NoBatchesTip =
    Loc("LevelMeshBatchingEditor.Menu.NoBatchesTip", "No mesh batch was made from this level.");
constexpr TextLiteral RebuildText =
    Loc("LevelMeshBatchingEditor.Menu.Rebuild", "Rebuild Mesh Batch");
constexpr TextLiteral RebuildTip =
    Loc("LevelMeshBatchingEditor.Menu.RebuildTip",
        "Makes the mesh batch again from its source level. Changes made by hand are lost.");
constexpr TextLiteral ReadOnlyTip =
    Loc("LevelMeshBatchingEditor.Menu.ReadOnlyTip",
        "The open level is read-only, so its mesh batches cannot be saved.");
constexpr TextLiteral BuildTip =
    Loc("LevelMeshBatchingEditor.Menu.BuildTip",
        "Updates the mesh batches that the open level uses, if their source levels changed.");
constexpr TextLiteral NoLevelTip =
    Loc("LevelMeshBatchingEditor.Menu.NoLevelTip", "Open a level to update its mesh batches.");
constexpr TextLiteral TryoutTip =
    Loc("LevelMeshBatchingEditor.Menu.TryoutTip", "Stop the Tryout to update mesh batches.");

// 형식별 에셋 메뉴의 이름이다(AssetContextMenuPrefix + 형식 이름).
constexpr StringView LevelAssetMenu = "AssetBrowser.AssetContextMenu.LevelAsset";
constexpr StringView PrefabAssetMenu = "AssetBrowser.AssetContextMenu.PrefabAsset";

Delegate<bool()> Always(bool enabled) noexcept {
    return Delegate<bool()>::CreateLambda([enabled]() noexcept { return enabled; });
}

using AssetFill = Result<void> (*)(MeshBatchCommands&, ui::MenuBuilder&,
                                   const MenuFillContext&) noexcept;

Result<void> AddAssetSection(MenuRegistry& menus, const MenuOwnerToken& owner,
                             MeshBatchCommands& commands, StringView menu,
                             const TextLiteral& heading, AssetFill fill) noexcept {
    MeshBatchCommands* target = &commands;
    return menus.AddDynamicSection(
        owner, menu,
        {.name = MeshBatchMenuSection,
         .heading = Text(heading),
         .insert = {.position = MenuInsertPosition::Last}},
        {.menu = MenuDynamicFill::CreateLambda(
             [target, fill](ui::MenuBuilder& builder, const MenuFillContext& context) noexcept {
                 return fill(*target, builder, context);
             })});
}

Result<void> AddBuildSection(MenuRegistry& menus, const MenuOwnerToken& owner,
                             MeshBatchCommands& commands) noexcept {
    if (auto added =
            menus.AddSection(owner, ShellBuildMenuName,
                             {.name = MeshBatchMenuSection, .heading = Text(BuildHeadingText)});
        !added) {
        return added;
    }

    MeshBatchCommands* target = &commands;
    return menus.AddEntry(
        owner, ShellBuildMenuName, MeshBatchMenuSection,
        {.kind = MenuEntryKind::Action,
         .name = MeshBatchUpdateLevelEntry,
         .label = UpdateText,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [target]() noexcept { target->UpdateOpenLevel(); }),
                    .canExecute = Delegate<bool()>::CreateLambda([target]() noexcept {
                        return target->OpenLevelOffReason() == MeshBatchOffReason::None;
                    }),
                    .toolTip = Text(BuildTip),
                    .describe = Delegate<Text()>::CreateLambda([target]() noexcept {
                        return MeshBatchUpdateToolTip(target->OpenLevelOffReason());
                    })}});
}

} // namespace

Text MeshBatchUpdateToolTip(MeshBatchOffReason reason) noexcept {
    switch (reason) {
    case MeshBatchOffReason::None:
        return Text(BuildTip);
    case MeshBatchOffReason::NoLevel:
        return Text(NoLevelTip);
    case MeshBatchOffReason::ReadOnlyLevel:
        return Text(ReadOnlyTip);
    case MeshBatchOffReason::Tryout:
        return Text(TryoutTip);
    }

    return Text(BuildTip);
}

Result<void> FillLevelMeshBatchMenu(MeshBatchCommands& commands, ui::MenuBuilder& menu,
                                    const MenuFillContext& context) noexcept {
    const AssetContextMenuContext* selected = context.Find<AssetContextMenuContext>();
    if (selected == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const AssetId level = commands.LevelToBatch(selected->assets);
    if (level.IsNull()) {
        return Result<void>::Success();
    }

    MeshBatchCommands* target = &commands;
    menu.AddEntry(CreateText, {.execute = Delegate<void()>::CreateLambda(
                                   [target, level, owner = selected->owner]() noexcept {
                                       target->CreateFrom(level, owner);
                                   }),
                               .canExecute = Always(static_cast<bool>(selected->owner.Lock())),
                               .toolTip = Text(CreateTip)});
    const bool used = commands.HasBatchesOf(level);
    menu.AddEntry(UpdateText, {.execute = Delegate<void()>::CreateLambda(
                                   [target, level]() noexcept { target->UpdateBatchesOf(level); }),
                               .canExecute = Always(used),
                               .toolTip = Text(used ? UpdateTip : NoBatchesTip)});
    return Result<void>::Success();
}

Result<void> FillPrefabMeshBatchMenu(MeshBatchCommands& commands, ui::MenuBuilder& menu,
                                     const MenuFillContext& context) noexcept {
    const AssetContextMenuContext* selected = context.Find<AssetContextMenuContext>();
    if (selected == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const AssetId prefab = commands.PrefabToRebuild(selected->assets);
    if (prefab.IsNull()) {
        return Result<void>::Success();
    }

    MeshBatchCommands* target = &commands;
    menu.AddEntry(RebuildText, {.execute = Delegate<void()>::CreateLambda(
                                    [target, prefab]() noexcept { target->RebuildPrefab(prefab); }),
                                .toolTip = Text(RebuildTip)});
    return Result<void>::Success();
}

Result<void> FillActorMeshBatchMenu(MeshBatchCommands& commands, ui::MenuBuilder& menu) noexcept {
    if (!commands.HasSelectedActors()) {
        return Result<void>::Success();
    }

    MeshBatchCommands* target = &commands;
    const bool editable = commands.OpenLevelOffReason() == MeshBatchOffReason::None;
    menu.AddEntry(RebuildText, {.execute = Delegate<void()>::CreateLambda(
                                    [target]() noexcept { target->RebuildSelectedActors(); }),
                                .canExecute = Always(editable),
                                .toolTip = Text(editable ? RebuildTip : ReadOnlyTip)});
    return Result<void>::Success();
}

Result<MenuOwnerToken> RegisterMeshBatchMenus(MenuRegistry& menus, MeshBatchCommands& commands,
                                              ModuleLease lease) noexcept {
    auto owner = menus.CreateOwner("LevelMeshBatchingEditor", Move(lease));
    if (!owner) {
        return owner;
    }

    Result<void> added = AddAssetSection(menus, owner.Value(), commands, LevelAssetMenu,
                                         LevelHeadingText, &FillLevelMeshBatchMenu);
    if (added) {
        added = AddAssetSection(menus, owner.Value(), commands, PrefabAssetMenu, BatchHeadingText,
                                &FillPrefabMeshBatchMenu);
    }

    if (added) {
        MeshBatchCommands* target = &commands;
        added = menus.AddDynamicSection(
            owner.Value(), OutlinerContextMenuName,
            {.name = MeshBatchMenuSection,
             .heading = Text(BatchHeadingText),
             .insert = {.position = MenuInsertPosition::Last}},
            {.menu = MenuDynamicFill::CreateLambda(
                 [target](ui::MenuBuilder& builder, const MenuFillContext&) noexcept {
                     return FillActorMeshBatchMenu(*target, builder);
                 })});
    }

    if (added) {
        added = AddBuildSection(menus, owner.Value(), commands);
    }

    return added ? Move(owner) : Result<MenuOwnerToken>::Failure(added.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
