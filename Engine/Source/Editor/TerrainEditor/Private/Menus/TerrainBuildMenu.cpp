// Build 메뉴의 지형 묶음(Docs/Design/Terrain 6.8.5절).
#include "TerrainBuildMenu.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Grass/TerrainGrassReport.h"
#include "../TerrainEditorLog.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Localization/Loc.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/Grass/TerrainGrassBuilder.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <UiFramework/Menus/MenuAction.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView TerrainBuildMenuOwner = "TerrainEditor.BuildMenu";
constexpr TextLiteral TerrainBuildHeading = Loc("TerrainEditor.BuildMenu.Heading", "Terrain");
constexpr TextLiteral BuildGrassLabel =
    Loc("TerrainEditor.BuildMenu.GrassMaps", "Build Grass Maps");
constexpr TextLiteral BuildGrassTip = Loc("TerrainEditor.BuildMenu.GrassMapsTip",
                                          "Builds the terrain grass maps that are out of date, "
                                          "with the physical materials and collision heights "
                                          "that come from the terrain material");
constexpr TextLiteral BuildGrassCountTip =
    Loc("TerrainEditor.BuildMenu.GrassMapsCount",
        "Builds the terrain grass maps that are out of date ({Count}), with the physical "
        "materials and collision heights that come from the terrain material");
constexpr TextLiteral BuildGrassNoLevelTip =
    Loc("TerrainEditor.BuildMenu.GrassMapsNoLevel", "Open a level to build its grass maps");
constexpr TextLiteral BuildGrassTryoutTip =
    Loc("TerrainEditor.BuildMenu.GrassMapsTryout", "Stop the tryout to build grass maps");
constexpr TextLiteral BuildGrassReadOnlyTip =
    Loc("TerrainEditor.BuildMenu.GrassMapsReadOnly",
        "The level is read-only, so its grass maps cannot be saved");
constexpr TextLiteral BuildGrassNoRendererTip =
    Loc("TerrainEditor.BuildMenu.GrassMapsNoRenderer",
        "Show the level in a viewport to build grass maps");
constexpr TextLiteral BuildGrassMaterialsTip =
    Loc("TerrainEditor.BuildMenu.GrassMapsMaterials",
        "Save or repair the terrain materials to build their grass maps");
constexpr TextLiteral BuildGrassUpToDateTip =
    Loc("TerrainEditor.BuildMenu.GrassMapsUpToDate", "The grass maps are up to date");
constexpr TextLiteral GrassIncompleteText =
    Loc("TerrainEditor.BuildMenu.GrassMapsIncomplete",
        "Some terrain grass maps could not be built. The log lists them.");

} // namespace

Result<void> TerrainBuildMenu::Register(editor::MenuRegistry& menus, Desc&& desc,
                                        ModuleLease lease) noexcept {
    auto owner = menus.CreateOwner(TerrainBuildMenuOwner, Move(lease));
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    desc_ = Move(desc);
    Result<void> added = menus.AddSection(owner.Value(), editor::ShellBuildMenuName,
                                          {.name = SectionName, .heading = TerrainBuildHeading});
    if (added) {
        TerrainBuildMenu* self = this;
        added = menus.AddEntry(
            owner.Value(), editor::ShellBuildMenuName, SectionName,
            {.kind = editor::MenuEntryKind::Action,
             .name = GrassEntryName,
             .label = BuildGrassLabel,
             .action = {.execute = Delegate<void()>::CreateLambda(
                            [self]() noexcept { self->BuildGrass(); }),
                        .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                            return self->GrassOffReason() == OffReason::None;
                        }),
                        .toolTip = Text(BuildGrassTip),
                        .describe = Delegate<Text()>::CreateLambda(
                            [self]() noexcept { return self->GrassToolTip(); })}});
    }

    if (added) {
        owner_ = Move(owner.Value());
    }

    return added;
}

World* TerrainBuildMenu::OpenWorld() const noexcept {
    const editor::PanelServices* services = desc_.services.Execute();
    return services != nullptr && services->levels != nullptr && services->levels->IsOpen()
               ? services->levels->GetWorld()
               : nullptr;
}

TerrainBuildMenu::OffReason TerrainBuildMenu::GrassOffReason() const noexcept {
    World* world = OpenWorld();
    if (world == nullptr) {
        return OffReason::NoLevel;
    }

    if (desc_.modes->Block() == editor::EditorModeBlock::Tryout) {
        return OffReason::Tryout;
    }

    if (desc_.services.Execute()->levels->IsReadOnly()) {
        return OffReason::ReadOnly;
    }

    const TerrainGrassBuilder* builder = desc_.service->FindGrassBuilder(*world);
    if (builder == nullptr || !builder->CanRender()) {
        return OffReason::NoRenderer;
    }

    // 견주지 않은 것은 낡았을 수 있다. 누르면 견준 뒤 낡은 것만 만든다.
    if (builder->OutdatedCount() != 0 || builder->UncheckedCount() != 0) {
        return OffReason::None;
    }

    return builder->WaitingCount() == 0 ? OffReason::UpToDate : OffReason::Materials;
}

Text TerrainBuildMenu::GrassToolTip() const noexcept {
    switch (GrassOffReason()) {
    case OffReason::None:
        break;
    case OffReason::NoLevel:
        return Text(BuildGrassNoLevelTip);
    case OffReason::Tryout:
        return Text(BuildGrassTryoutTip);
    case OffReason::ReadOnly:
        return Text(BuildGrassReadOnlyTip);
    case OffReason::NoRenderer:
        return Text(BuildGrassNoRendererTip);
    case OffReason::Materials:
        return Text(BuildGrassMaterialsTip);
    case OffReason::UpToDate:
        return Text(BuildGrassUpToDateTip);
    }

    const usize count = desc_.service->FindGrassBuilder(*OpenWorld())->OutdatedCount();
    if (count == 0) {
        return Text(BuildGrassTip);
    }

    return BuildGrassCountTip.Format({{"Count", static_cast<uint64>(count)}});
}

void TerrainBuildMenu::BuildGrass() noexcept {
    // 메뉴가 열린 뒤 사정이 바뀌었을 수 있다.
    if (GrassOffReason() != OffReason::None) {
        return;
    }

    World& world = *OpenWorld();
    const TerrainGrassBuildSummary summary = desc_.service->BuildGrassMaps(world);
    if (!summary.IsComplete() && !summary.isCancelled) {
        ReportGrass(*desc_.service->FindGrassBuilder(world), summary);
    }
}

void TerrainBuildMenu::ReportGrass(const TerrainGrassBuilder& builder,
                                   const TerrainGrassBuildSummary& summary) noexcept {
    // 목록을 만들 메모리가 없으면 담긴 데까지만 알린다.
    Array<TerrainGrassOutdated> outdated(TerrainAllocator());
    (void)builder.CollectOutdated(outdated);
    for (usize index = 0; index < outdated.Size() && index < MaxGrassReportLines; ++index) {
        const TerrainGrassOutdated& entry = outdated[index];
        Log::Warning(LogTerrainEditor,
                     "The grass map of component ({X}, {Y}) of terrain {Terrain} was not built: "
                     "{Reason}",
                     entry.cell.x, entry.cell.y, entry.terrain,
                     TerrainGrassOutdatedText(entry.reason));
    }

    Log::Warning(LogTerrainEditor, "{Count} terrain grass maps were not built",
                 summary.outdated + summary.waiting + summary.failed + summary.notRebuilt);
    ui::NotificationInfo info(TerrainAllocator());
    info.text = Text(GrassIncompleteText);
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)desc_.notifications->AddShowLogLink(info);
    (void)desc_.notifications->Add(Move(info));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
