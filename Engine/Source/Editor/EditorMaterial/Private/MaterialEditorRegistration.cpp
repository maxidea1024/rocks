#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorRegistration.h"

#include "Apply/MaterialApplyFlow.h"
#include "EditorMaterialLog.h"
#include "Functions/MaterialFunctionCreate.h"
#include "GraphTools/MaterialNodeActions.h"
#include "Instances/MaterialHierarchyMenu.h"
#include "MaterialEditorCreate.h"
#include "MaterialEditorIcons.h"
#include "MaterialEditorWindow.h"
#include "MaterialNodeKeys.h"
#include "Baking/MaterialNodeBakery.h"
#include "NodePreviews/MaterialNodePreviewBundles.h"
#include "NodePreviews/MaterialNodeTextureAccess.h"
#include "Preview/MaterialPreview.h"
#include "Preview/MaterialPreviewToolBar.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/AssetPreSaveExtension.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellHostProfile.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <EditorViewport/EditorPreviewAssets.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/MeshThumbnail.h>

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <GraphView/GraphEditorActions.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <Localization/Loc.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookFormats.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookTarget.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/ProjectBundlePublication.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <TargetProfiles/TargetProfile.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/KeyChord.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

// Material 종류다(셸 테이블에서 옮겨 왔다 — 같은 Loc 키·아이콘·색·분류, 5.8절 Startup 1).
constexpr TextLiteral MaterialKindText = Loc("AssetKind.Material", "Material");
constexpr ui::VectorImageKey MaterialKindIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/Material");
// MaterialFunction 종류와 레이어·혼합의 만드는 방법이다. 메뉴의 머리글과 처음 이름은 UE와 같다
// (UAssetDefinition_MaterialFunction, UMaterialFunctionMaterialLayerFactory).
constexpr TextLiteral MaterialFunctionKindText =
    Loc("AssetKind.MaterialFunction", "Material Function");
constexpr TextLiteral MaterialLayerKindText = Loc("AssetKind.MaterialLayer", "Material Layer");
constexpr TextLiteral MaterialLayerBlendKindText =
    Loc("AssetKind.MaterialLayerBlend", "Material Layer Blend");
constexpr TextLiteral MaterialAdvancedMenuText = Loc("AssetKind.MaterialMenu.Advanced", "Advanced");
constexpr TextLiteral MaterialLayersMenuText = Loc("AssetKind.MaterialMenu.Layers", "Layers");
constexpr StringView NewMaterialLayerName = "NewMaterialLayer";
constexpr StringView NewMaterialLayerBlendName = "NewMaterialLayerBlend";
// 함수 창의 배치다. 머티리얼 창과 탭이 다르다.
constexpr StringView MaterialFunctionLayoutVariant = "Function";
// 새 머티리얼 만들기 실패 알림 글이다(5.8절 ME1d 세부 2 — UE ContentBrowserAssetDataSource
// Error_FailedToCreateAsset).
constexpr TextLiteral MaterialCreateFailedText =
    Loc("MaterialEditor.CreateFailed", "Failed to create asset");
// 편집기 표시 이름이다(UE FMaterialEditor::GetBaseToolkitName "Material Editor").
constexpr TextLiteral MaterialEditorDisplayText = Loc("MaterialEditor.Name", "Material Editor");
// 배치 판이다(5.8절 Startup 2).
constexpr uint32 MaterialEditorLayoutVersion = 4;
// 머티리얼 썸네일(구)의 카메라 방향(도 — UE 궤도 −35·−180)과 그리는 법의 판이다(그림이 달라지게
// 고치면 올린다).
constexpr double MaterialThumbnailPitch = -35.0;
constexpr double MaterialThumbnailYaw = -90.0;
constexpr uint32 MaterialThumbnailVersion = 1;

// 명령 문구다(5.8절 ME1c2 세부 2 — UE FMaterialEditorCommands CameraHome, 범주는 UE 문맥 표시
// 이름).
constexpr TextLiteral MaterialEditorCommandCategory =
    Loc("MaterialEditor.Commands.Category", "Material Editor");
constexpr TextLiteral MaterialEditorHomeText = Loc("MaterialEditor.Commands.Home", "Home");
constexpr TextLiteral MaterialEditorHomeToolTip =
    Loc("MaterialEditor.Commands.HomeToolTip", "Goes home on the canvas.");
constexpr TextLiteral MaterialEditorSearchText = Loc("MaterialEditor.Commands.Search", "Search");
constexpr TextLiteral MaterialEditorSearchToolTip =
    Loc("MaterialEditor.Commands.SearchToolTip",
        "Finds expressions and comments in the current Material");
constexpr TextLiteral MaterialEditorCurveWiresText =
    Loc("MaterialEditor.Commands.CurveWires", "Curve");
constexpr TextLiteral MaterialEditorCurveWiresToolTip =
    Loc("MaterialEditor.Commands.CurveWiresToolTip", "Draws wires as curves.");
constexpr TextLiteral MaterialEditorLineWiresText =
    Loc("MaterialEditor.Commands.LineWires", "Line");
constexpr TextLiteral MaterialEditorLineWiresToolTip =
    Loc("MaterialEditor.Commands.LineWiresToolTip",
        "Draws wires as straight lines with rounded corners.");

constexpr TextLiteral MaterialEditorStatsCommandText =
    Loc("MaterialEditor.Commands.Stats", "Stats");
constexpr TextLiteral MaterialEditorStatsToolTip =
    Loc("MaterialEditor.Commands.StatsToolTip",
        "Shows or hides the errors and statistics of the current Material");
constexpr TextLiteral MaterialEditorPlatformStatsCommandText =
    Loc("MaterialEditor.Commands.PlatformStats", "Platform Stats");
constexpr TextLiteral MaterialEditorPlatformStatsToolTip =
    Loc("MaterialEditor.Commands.PlatformStatsToolTip",
        "Shows or hides the stats and compilation errors of the current Material for multiple "
        "platforms");

constexpr TextLiteral MaterialEditorApplyText = Loc("MaterialEditor.Commands.Apply", "Apply");
constexpr TextLiteral MaterialEditorApplyToolTip =
    Loc("MaterialEditor.Commands.ApplyToolTip",
        "Apply changes to original material and its use in the world.");
constexpr TextLiteral MaterialEditorLivePreviewText =
    Loc("MaterialEditor.Commands.LivePreview", "Preview Material");
constexpr TextLiteral MaterialEditorLivePreviewToolTip =
    Loc("MaterialEditor.Commands.LivePreviewToolTip",
        "Toggles real time update of the preview material.");
constexpr TextLiteral MaterialEditorRealtimeNodesText =
    Loc("MaterialEditor.Commands.RealtimeNodes", "Realtime Nodes");
constexpr TextLiteral MaterialEditorRealtimeNodesToolTip =
    Loc("MaterialEditor.Commands.RealtimeNodesToolTip",
        "Nodes impacted by time-based functions such as panners, etc. will update realtime.");
constexpr TextLiteral MaterialEditorAllNodePreviewsText =
    Loc("MaterialEditor.Commands.AllNodePreviews", "All Node Previews");
constexpr TextLiteral MaterialEditorAllNodePreviewsToolTip =
    Loc("MaterialEditor.Commands.AllNodePreviewsToolTip",
        "All node previews are updated upon any change to the graph.");
constexpr TextLiteral MaterialEditorRefreshPreviewsText =
    Loc("MaterialEditor.Commands.RefreshPreviews", "Force Refresh Previews");
constexpr TextLiteral MaterialEditorRefreshPreviewsToolTip =
    Loc("MaterialEditor.Commands.RefreshPreviewsToolTip", "Forces a refresh of all previews");
constexpr TextLiteral MaterialEditorPreviewHoveredNodeText =
    Loc("MaterialEditor.Commands.PreviewHoveredNode", "Preview Hovered Node");
constexpr TextLiteral MaterialEditorPreviewHoveredNodeToolTip =
    Loc("MaterialEditor.Commands.PreviewHoveredNodeToolTip", "Previews the currently-hovered node");
// Clean Graph와 Hide Unrelated의 명령이다(13.3절 — 문구는 UE와 같다).
constexpr TextLiteral MaterialEditorCleanUpText =
    Loc("MaterialEditor.Commands.CleanUp", "Clean Up");
constexpr TextLiteral MaterialEditorCleanUpToolTip =
    Loc("MaterialEditor.Commands.CleanUpToolTip", "Cleans up any unused Expressions.");
constexpr TextLiteral MaterialEditorHideUnconnectedPinsText =
    Loc("MaterialEditor.Commands.HideUnconnectedPins", "Hide Unconnected Pins");
constexpr TextLiteral MaterialEditorHideUnconnectedPinsToolTip =
    Loc("MaterialEditor.Commands.HideUnconnectedPinsToolTip", "Hides all pins with no connections");
constexpr TextLiteral MaterialEditorFixSamplersText =
    Loc("MaterialEditor.Commands.FixSamplers", "Fixup mismatched samplers");
constexpr TextLiteral MaterialEditorFixSamplersToolTip =
    Loc("MaterialEditor.Commands.FixSamplersToolTip",
        "Automatically fixes all texture samplers with the wrong type for their texture.");
constexpr TextLiteral MaterialEditorHideUnrelatedText =
    Loc("MaterialEditor.Commands.HideUnrelated", "Hide Unrelated");
constexpr TextLiteral MaterialEditorHideUnrelatedToolTip =
    Loc("MaterialEditor.Commands.HideUnrelatedToolTip",
        "Toggles hiding nodes which are unrelated to the selected nodes automatically.");
constexpr TextLiteral MaterialEditorLockNodeStateText =
    Loc("MaterialEditor.Commands.LockNodeState", "Lock Node State");
constexpr TextLiteral MaterialEditorLockNodeStateToolTip =
    Loc("MaterialEditor.Commands.LockNodeStateToolTip", "Lock the current state of all nodes.");
constexpr TextLiteral MaterialEditorFocusWholeChainText =
    Loc("MaterialEditor.Commands.FocusWholeChain", "Focus Whole Chain");
constexpr TextLiteral MaterialEditorFocusWholeChainToolTip =
    Loc("MaterialEditor.Commands.FocusWholeChainToolTip", "Focus all nodes in the chain.");
constexpr TextLiteral MaterialEditorSelectFocusedNodesText =
    Loc("MaterialEditor.Commands.SelectFocusedNodes", "Select Focused Nodes");
constexpr TextLiteral MaterialEditorSelectFocusedNodesToolTip =
    Loc("MaterialEditor.Commands.SelectFocusedNodesToolTip",
        "Select focused nodes in the chain. \nThis only works if Focus Whole Chain is also "
        "enabled.");

// Preview State의 이름과 툴팁이다(14.3절 — UE FMaterialEditorCommands). UE의 첫 툴팁 끝에 남은
// 괄호는 뺐다.
constexpr TextLiteral MaterialEditorQualityAllText =
    Loc("MaterialEditor.Commands.QualityAll", "All");
constexpr TextLiteral MaterialEditorQualityAllToolTip = Loc(
    "MaterialEditor.Commands.QualityAllToolTip", "Sets node preview to show all quality levels.");
constexpr TextLiteral MaterialEditorQualityEpicText =
    Loc("MaterialEditor.Commands.QualityEpic", "Epic");
constexpr TextLiteral MaterialEditorQualityEpicToolTip =
    Loc("MaterialEditor.Commands.QualityEpicToolTip", "Sets node preview to Epic quality.");
constexpr TextLiteral MaterialEditorQualityHighText =
    Loc("MaterialEditor.Commands.QualityHigh", "High");
constexpr TextLiteral MaterialEditorQualityHighToolTip =
    Loc("MaterialEditor.Commands.QualityHighToolTip", "Sets node preview to high quality.");
constexpr TextLiteral MaterialEditorQualityMediumText =
    Loc("MaterialEditor.Commands.QualityMedium", "Medium");
constexpr TextLiteral MaterialEditorQualityMediumToolTip =
    Loc("MaterialEditor.Commands.QualityMediumToolTip", "Sets node preview to medium quality.");
constexpr TextLiteral MaterialEditorQualityLowText =
    Loc("MaterialEditor.Commands.QualityLow", "Low");
constexpr TextLiteral MaterialEditorQualityLowToolTip =
    Loc("MaterialEditor.Commands.QualityLowToolTip", "Sets node preview to low quality.");
constexpr TextLiteral MaterialEditorTierAllText = Loc("MaterialEditor.Commands.TierAll", "All");
constexpr TextLiteral MaterialEditorTierAllToolTip =
    Loc("MaterialEditor.Commands.TierAllToolTip", "Sets node preview to show all feature levels.");
constexpr TextLiteral MaterialEditorTierMobileText =
    Loc("MaterialEditor.Commands.TierMobile", "Mobile");
constexpr TextLiteral MaterialEditorTierMobileToolTip =
    Loc("MaterialEditor.Commands.TierMobileToolTip",
        "Sets node preview to show the Mobile feature level.");
constexpr TextLiteral MaterialEditorTierSm5Text = Loc("MaterialEditor.Commands.TierSm5", "SM5");
constexpr TextLiteral MaterialEditorTierSm5ToolTip = Loc(
    "MaterialEditor.Commands.TierSm5ToolTip", "Sets node preview to show the SM5 feature level.");
constexpr TextLiteral MaterialEditorTierSm6Text = Loc("MaterialEditor.Commands.TierSm6", "SM6");
constexpr TextLiteral MaterialEditorTierSm6ToolTip = Loc(
    "MaterialEditor.Commands.TierSm6ToolTip", "Sets node preview to show the SM6 feature level.");
constexpr TextLiteral MaterialEditorHideDisabledText =
    Loc("MaterialEditor.Commands.HideDisabled", "Hide Disabled");
constexpr TextLiteral MaterialEditorHideDisabledToolTip =
    Loc("MaterialEditor.Commands.HideDisabledToolTip",
        "Hide disabled nodes in the graph, according to switch params.");

// 명령 정의 한 줄이다(단축키는 UE와 같다).
struct MaterialEditorCommandRow {
    Guid id;
    TextLiteral label;
    TextLiteral toolTip;
    ui::CommandChords chords{};
};

constexpr MaterialEditorCommandRow MaterialEditorCommandRows[] = {
    {MaterialEditorHomeCommand, MaterialEditorHomeText, MaterialEditorHomeToolTip},
    {MaterialEditorCurveWiresCommand, MaterialEditorCurveWiresText,
     MaterialEditorCurveWiresToolTip},
    {MaterialEditorLineWiresCommand, MaterialEditorLineWiresText, MaterialEditorLineWiresToolTip},
    {MaterialEditorSearchCommand,
     MaterialEditorSearchText,
     MaterialEditorSearchToolTip,
     {.primary = {.key = input::Key::F, .control = true}, .secondary = {}}},
    {MaterialEditorStatsCommand, MaterialEditorStatsCommandText, MaterialEditorStatsToolTip},
    {MaterialEditorPlatformStatsCommand, MaterialEditorPlatformStatsCommandText,
     MaterialEditorPlatformStatsToolTip},
    {MaterialEditorApplyCommand, MaterialEditorApplyText, MaterialEditorApplyToolTip},
    {MaterialEditorLivePreviewCommand, MaterialEditorLivePreviewText,
     MaterialEditorLivePreviewToolTip},
    {MaterialEditorRealtimeNodesCommand, MaterialEditorRealtimeNodesText,
     MaterialEditorRealtimeNodesToolTip},
    {MaterialEditorAllNodePreviewsCommand, MaterialEditorAllNodePreviewsText,
     MaterialEditorAllNodePreviewsToolTip},
    {MaterialEditorRefreshPreviewsCommand,
     MaterialEditorRefreshPreviewsText,
     MaterialEditorRefreshPreviewsToolTip,
     {.primary = {.key = input::Key::Space}, .secondary = {}}},
    {MaterialEditorPreviewHoveredNodeCommand,
     MaterialEditorPreviewHoveredNodeText,
     MaterialEditorPreviewHoveredNodeToolTip,
     {.primary = {.key = input::Key::Space, .shift = true}, .secondary = {}}},
    {MaterialEditorCleanUpCommand, MaterialEditorCleanUpText, MaterialEditorCleanUpToolTip},
    {MaterialEditorHideUnconnectedPinsCommand, MaterialEditorHideUnconnectedPinsText,
     MaterialEditorHideUnconnectedPinsToolTip},
    {MaterialEditorFixSamplersCommand, MaterialEditorFixSamplersText,
     MaterialEditorFixSamplersToolTip},
    {MaterialEditorHideUnrelatedCommand, MaterialEditorHideUnrelatedText,
     MaterialEditorHideUnrelatedToolTip},
    {MaterialEditorLockNodeStateCommand, MaterialEditorLockNodeStateText,
     MaterialEditorLockNodeStateToolTip},
    {MaterialEditorFocusWholeChainCommand, MaterialEditorFocusWholeChainText,
     MaterialEditorFocusWholeChainToolTip},
    {MaterialEditorSelectFocusedNodesCommand, MaterialEditorSelectFocusedNodesText,
     MaterialEditorSelectFocusedNodesToolTip},
    {MaterialEditorQualityAllCommand, MaterialEditorQualityAllText,
     MaterialEditorQualityAllToolTip},
    {MaterialEditorQualityEpicCommand, MaterialEditorQualityEpicText,
     MaterialEditorQualityEpicToolTip},
    {MaterialEditorQualityHighCommand, MaterialEditorQualityHighText,
     MaterialEditorQualityHighToolTip},
    {MaterialEditorQualityMediumCommand, MaterialEditorQualityMediumText,
     MaterialEditorQualityMediumToolTip},
    {MaterialEditorQualityLowCommand, MaterialEditorQualityLowText,
     MaterialEditorQualityLowToolTip},
    {MaterialEditorTierAllCommand, MaterialEditorTierAllText, MaterialEditorTierAllToolTip},
    {MaterialEditorTierMobileCommand, MaterialEditorTierMobileText,
     MaterialEditorTierMobileToolTip},
    {MaterialEditorTierSm5Command, MaterialEditorTierSm5Text, MaterialEditorTierSm5ToolTip},
    {MaterialEditorTierSm6Command, MaterialEditorTierSm6Text, MaterialEditorTierSm6ToolTip},
    {MaterialEditorHideDisabledCommand, MaterialEditorHideDisabledText,
     MaterialEditorHideDisabledToolTip},
};

// 노드 명령 가운데 하나만 단축키가 있다(UE CreateComponentMaskNode — Shift+C).
constexpr ui::CommandChords MaterialEditorComponentMaskChords{
    .primary = {.key = input::Key::C, .shift = true}, .secondary = {}};

// 메뉴 소유자 이름은 모듈 이름이다(다른 편집기 모듈과 같은 관례 — AssetBrowser·Inspector).
constexpr StringView MaterialEditorMenuOwnerName = "EditorMaterial";
// 툴바 항목이다(5.8절 ME1c2 세부 7·8).
constexpr StringView MaterialEditorApplyEntry = "Apply";
constexpr StringView MaterialEditorSearchEntry = "Search";
constexpr StringView MaterialEditorLiveUpdateEntry = "LiveUpdate";
constexpr StringView MaterialEditorLivePreviewEntry = "LivePreview";
constexpr StringView MaterialEditorRealtimeNodesEntry = "RealtimeNodes";
constexpr StringView MaterialEditorAllNodePreviewsEntry = "AllNodePreviews";
constexpr StringView MaterialEditorHomeEntry = "Home";
constexpr StringView MaterialEditorAutoArrangeEntry = "AutoArrange";
constexpr StringView MaterialEditorStatsEntry = "Stats";
constexpr StringView MaterialEditorPlatformStatsEntry = "PlatformStats";
constexpr StringView MaterialEditorWiresEntry = "Wires";
constexpr StringView MaterialEditorCurveWiresEntry = "CurveWires";
constexpr StringView MaterialEditorLineWiresEntry = "LineWires";
constexpr TextLiteral MaterialEditorWiresText = Loc("MaterialEditor.ToolBar.Wires", "Wires");
constexpr TextLiteral MaterialEditorWiresToolTip =
    Loc("MaterialEditor.ToolBar.WiresToolTip", "Choose how wires are drawn");
constexpr TextLiteral MaterialEditorLiveUpdateText =
    Loc("MaterialEditor.ToolBar.LiveUpdate", "Live Update");
constexpr TextLiteral MaterialEditorLiveUpdateToolTip =
    Loc("MaterialEditor.ToolBar.LiveUpdateToolTip",
        "Set the elements of the Material Editor UI to update in realtime");
// 그래프 정리 항목이다(13.3절 — 이름과 순서는 UE와 같다).
constexpr StringView MaterialEditorCleanGraphEntry = "CleanGraph";
constexpr StringView MaterialEditorPreviewStateEntry = "NodePreview";
constexpr StringView MaterialEditorHideUnrelatedEntry = "HideUnrelated";
constexpr StringView MaterialEditorHideUnrelatedOptionsEntry = "HideUnrelatedNodesOptions";
constexpr TextLiteral MaterialEditorCleanGraphText =
    Loc("MaterialEditor.ToolBar.CleanGraph", "Clean Graph");
constexpr TextLiteral MaterialEditorCleanGraphToolTip =
    Loc("MaterialEditor.ToolBar.CleanGraphToolTip",
        "Tools to help clean up graph nodes and connections");
constexpr TextLiteral MaterialEditorPreviewStateText =
    Loc("MaterialEditor.ToolBar.PreviewState", "Preview State");
constexpr TextLiteral MaterialEditorPreviewStateToolTip =
    Loc("MaterialEditor.ToolBar.PreviewStateToolTip",
        "Preview the graph state for a given feature level, material quality, or static switch "
        "value.");
constexpr TextLiteral MaterialEditorPreviewQualityHeading =
    Loc("MaterialEditor.ToolBar.PreviewQualityHeading", "Quality Level");
constexpr TextLiteral MaterialEditorPreviewTierHeading =
    Loc("MaterialEditor.ToolBar.PreviewTierHeading", "Feature Level");
constexpr TextLiteral MaterialEditorPreviewSwitchHeading =
    Loc("MaterialEditor.ToolBar.PreviewSwitchHeading", "Switch Params");
constexpr TextLiteral MaterialEditorHideUnrelatedOptionsText =
    Loc("MaterialEditor.ToolBar.HideUnrelatedOptions", "Hide Unrelated Nodes Options");
constexpr TextLiteral MaterialEditorHideUnrelatedOptionsToolTip =
    Loc("MaterialEditor.ToolBar.HideUnrelatedOptionsToolTip", "Hide Unrelated Nodes options menu");
constexpr TextLiteral MaterialEditorHideUnrelatedHeading =
    Loc("MaterialEditor.ToolBar.HideUnrelatedHeading", "Hide Unrelated Options");

MenuEntryDesc
MaterialEditorCommandEntry(StringView name, Guid command, ui::VectorImageKey icon = {},
                           ui::MenuCheckKind check = ui::MenuCheckKind::None) noexcept {
    return MenuEntryDesc{.kind = MenuEntryKind::Command,
                         .name = name,
                         .action = {.check = check, .icon = icon},
                         .command = command};
}

// Preview State 콤보의 메뉴를 등록한다(14.3절).
Result<void> RegisterPreviewStateMenu(MenuRegistry& menus, const MenuOwnerToken& token) noexcept {
    struct Row {
        StringView section;
        StringView name;
        Guid command;
    };
    constexpr Row Rows[] = {
        {MaterialEditorPreviewQualitySection, "QualityAll", MaterialEditorQualityAllCommand},
        {MaterialEditorPreviewQualitySection, "QualityEpic", MaterialEditorQualityEpicCommand},
        {MaterialEditorPreviewQualitySection, "QualityHigh", MaterialEditorQualityHighCommand},
        {MaterialEditorPreviewQualitySection, "QualityMedium", MaterialEditorQualityMediumCommand},
        {MaterialEditorPreviewQualitySection, "QualityLow", MaterialEditorQualityLowCommand},
        {MaterialEditorPreviewTierSection, "TierAll", MaterialEditorTierAllCommand},
        {MaterialEditorPreviewTierSection, "TierMobile", MaterialEditorTierMobileCommand},
        {MaterialEditorPreviewTierSection, "TierSm5", MaterialEditorTierSm5Command},
        {MaterialEditorPreviewTierSection, "TierSm6", MaterialEditorTierSm6Command},
    };
    struct Section {
        StringView name;
        TextLiteral heading;
    };
    constexpr Section Sections[] = {
        {MaterialEditorPreviewQualitySection, MaterialEditorPreviewQualityHeading},
        {MaterialEditorPreviewTierSection, MaterialEditorPreviewTierHeading},
        {MaterialEditorPreviewSwitchSection, MaterialEditorPreviewSwitchHeading},
    };
    Result<void> added = menus.RegisterMenu(token, MaterialEditorPreviewStateMenuName);
    for (const Section& section : Sections) {
        if (added) {
            added = menus.AddSection(token, MaterialEditorPreviewStateMenuName,
                                     {.name = section.name, .heading = Text(section.heading)});
        }
    }

    for (const Row& row : Rows) {
        if (added) {
            added = menus.AddEntry(
                token, MaterialEditorPreviewStateMenuName, row.section,
                MaterialEditorCommandEntry(row.name, row.command, {}, ui::MenuCheckKind::Radio));
        }
    }

    if (!added) {
        return added;
    }

    // UE의 체크 상자처럼 눌러도 메뉴가 닫히지 않는다.
    MenuEntryDesc hide = MaterialEditorCommandEntry(
        "HideDisabled", MaterialEditorHideDisabledCommand, {}, ui::MenuCheckKind::Check);
    hide.action.keepsMenuOpen = true;
    return menus.AddEntry(token, MaterialEditorPreviewStateMenuName,
                          MaterialEditorPreviewSwitchSection, Move(hide));
}

// Graph 묶음의 앞쪽 넷(Clean Graph, Preview State, Hide Unrelated, 그 옵션)과 그 메뉴를
// 등록한다(13.3절).
Result<void> RegisterGraphToolMenus(MenuRegistry& menus, const MenuOwnerToken& token) noexcept {
    Result<void> added = menus.RegisterMenu(token, MaterialEditorCleanGraphMenuName);
    if (added) {
        added = menus.RegisterMenu(token, MaterialEditorHideUnrelatedMenuName);
    }

    if (added) {
        added = menus.AddSection(token, MaterialEditorHideUnrelatedMenuName,
                                 {.name = MaterialEditorHideUnrelatedSection,
                                  .heading = Text(MaterialEditorHideUnrelatedHeading)});
    }

    if (added) {
        added = menus.AddEntry(token, MaterialEditorToolBarName, MaterialEditorGraphSection,
                               {.kind = MenuEntryKind::SubMenu,
                                .name = MaterialEditorCleanGraphEntry,
                                .label = Text(MaterialEditorCleanGraphText),
                                .action = {.icon = MaterialEditorCleanGraphIcon,
                                           .toolTip = Text(MaterialEditorCleanGraphToolTip)},
                                .subMenu = MaterialEditorCleanGraphMenuName});
    }

    if (added) {
        added = RegisterPreviewStateMenu(menus, token);
    }

    if (added) {
        added = menus.AddEntry(token, MaterialEditorToolBarName, MaterialEditorGraphSection,
                               {.kind = MenuEntryKind::SubMenu,
                                .name = MaterialEditorPreviewStateEntry,
                                .label = Text(MaterialEditorPreviewStateText),
                                .action = {.icon = MaterialEditorPreviewStateIcon,
                                           .toolTip = Text(MaterialEditorPreviewStateToolTip)},
                                .subMenu = MaterialEditorPreviewStateMenuName});
    }

    if (added) {
        added = menus.AddEntry(token, MaterialEditorToolBarName, MaterialEditorGraphSection,
                               MaterialEditorCommandEntry(MaterialEditorHideUnrelatedEntry,
                                                          MaterialEditorHideUnrelatedCommand,
                                                          MaterialEditorHideUnrelatedIcon,
                                                          ui::MenuCheckKind::Check));
    }

    if (added) {
        added =
            menus.AddEntry(token, MaterialEditorToolBarName, MaterialEditorGraphSection,
                           {.kind = MenuEntryKind::SubMenu,
                            .name = MaterialEditorHideUnrelatedOptionsEntry,
                            .label = Text(MaterialEditorHideUnrelatedOptionsText),
                            .action = {.toolTip = Text(MaterialEditorHideUnrelatedOptionsToolTip)},
                            .subMenu = MaterialEditorHideUnrelatedMenuName,
                            .settingsCombo = true});
    }

    struct Row {
        StringView menu;
        StringView section;
        StringView name;
        Guid command;
        ui::MenuCheckKind check = ui::MenuCheckKind::None;
        bool keepsMenuOpen = false;
    };
    constexpr Row Rows[] = {
        {MaterialEditorCleanGraphMenuName, MaterialEditorCleanGraphSection, "CleanUp",
         MaterialEditorCleanUpCommand},
        {MaterialEditorCleanGraphMenuName, MaterialEditorCleanGraphSection, "HideUnconnectedPins",
         MaterialEditorHideUnconnectedPinsCommand, ui::MenuCheckKind::Check},
        {MaterialEditorCleanGraphMenuName, MaterialEditorCleanGraphSection, "FixSamplers",
         MaterialEditorFixSamplersCommand},
        // 옵션 셋은 함께 고르는 일이 많아 눌러도 메뉴가 닫히지 않는다.
        {MaterialEditorHideUnrelatedMenuName, MaterialEditorHideUnrelatedSection, "LockNodeState",
         MaterialEditorLockNodeStateCommand, ui::MenuCheckKind::Check, true},
        {MaterialEditorHideUnrelatedMenuName, MaterialEditorHideUnrelatedSection, "FocusWholeChain",
         MaterialEditorFocusWholeChainCommand, ui::MenuCheckKind::Check, true},
        {MaterialEditorHideUnrelatedMenuName, MaterialEditorHideUnrelatedSection,
         "SelectFocusedNodes", MaterialEditorSelectFocusedNodesCommand, ui::MenuCheckKind::Check,
         true},
    };
    for (const Row& row : Rows) {
        if (!added) {
            break;
        }

        MenuEntryDesc entry = MaterialEditorCommandEntry(row.name, row.command, {}, row.check);
        entry.action.keepsMenuOpen = row.keepsMenuOpen;
        added = menus.AddEntry(token, row.menu, row.section, Move(entry));
    }

    return added;
}

} // namespace

MaterialEditorRegistration::MaterialEditorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), favorites_(allocator), platformChoice_(allocator), windows_(allocator),
      bakeries_(allocator),
      catalog_(allocator, {.context = this,
                           .anyWindow = &MaterialEditorRegistration::AnyWindow,
                           .closeSessions = &MaterialEditorRegistration::CloseSessions}),
      instances_(allocator) {
}

MaterialEditorRegistration::~MaterialEditorRegistration() noexcept {
    Release();
}

Result<void> MaterialEditorRegistration::Register(const Shell& shell, ModuleLease lease) noexcept {
    if (IsRegistered()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 명령 셋과 툴바를 먼저 올린다(창 공장이 셋으로 창 명령 목록을 만든다). 뒤 등록이 실패하면
    // 놓는다.
    if (auto commands = RegisterCommands(shell, lease); !commands) {
        return commands;
    }

    if (auto toolBar = RegisterToolBar(shell, lease); !toolBar) {
        ReleaseCommands();
        return toolBar;
    }

    const auto unwind = [this]() noexcept {
        menuOwner_.Reset();
        hierarchy_.Reset();
        ReleaseCommands();
    };
    const TypeId material = ObjectTypeIdOf<Material>();
    auto kind = shell.kinds.Register(
        {.type = material,
         .displayName = Text(MaterialKindText),
         .icon = MaterialKindIcon,
         .tint = ui::ThemeSlot::AccentGreen,
         .categories = AssetCategoryBit(AssetCategory::Material),
         .open = {},
         .create = AssetCreator::CreateLambda(
             [this](const AssetCreateArgs& args) noexcept { return Create(args); }),
         .lease = lease});
    if (!kind) {
        Log::Error(LogEditorMaterial, "The Material asset kind could not be registered ({Error})",
                   ErrorCodeName(kind.Error()));
        unwind();
        return Result<void>::Failure(kind.Error());
    }

    MaterialEditorRegistration* self = this;
    // 함수도 같은 창에서 고친다(UE CreateMaterialEditor — Docs/Design/MaterialEditor 15.6절).
    const TypeId editedTypes[] = {material, ObjectTypeIdOf<MaterialFunction>()};
    auto editor = shell.extensions.RegisterAssetEditor(
        Span<const TypeId>(editedTypes),
        {.name = MaterialEditorName,
         .displayName = Text(MaterialEditorDisplayText),
         .make = AssetEditorFactory::CreateLambda(
             [self](const AssetEditorArgs& args) noexcept { return self->Make(args); }),
         .layoutVersion = MaterialEditorLayoutVersion,
         .selfCheck = AssetEditorSelfCheck::CreateLambda(
             [self](ui::Element& content, const PanelSelfCheckContext& context) noexcept {
                 return self->SelfCheck(content, context);
             }),
         .lease = lease});
    if (!editor) {
        Log::Error(LogEditorMaterial, "The material editor could not be registered ({Error})",
                   ErrorCodeName(editor.Error()));
        unwind();
        return Result<void>::Failure(editor.Error());
    }

    auto preSave = shell.extensions.RegisterAssetPreSave(
        {.type = material,
         .hook = AssetPreSaveHook::CreateLambda([](const AssetPreSaveArgs& args) noexcept {
             return MaterialEditorRegistration::SyncReferences(args);
         }),
         .lease = lease});
    if (!preSave) {
        Log::Error(LogEditorMaterial,
                   "The material pre-save reference sync could not be registered ({Error})",
                   ErrorCodeName(preSave.Error()));
        unwind();
        return Result<void>::Failure(preSave.Error());
    }

    // 머티리얼과 인스턴스는 같은 구에 입혀 찍는다(Docs/Design/RocksStrata 52.4절 3).
    const TypeId thumbnailTypes[] = {material, ObjectTypeIdOf<MaterialInstance>()};
    auto thumbnail = shell.extensions.RegisterAssetThumbnail(
        Span<const TypeId>(thumbnailTypes),
        {.make = AssetThumbnailMaker::CreateLambda([](const AssetThumbnailArgs& args) noexcept {
             return MakeMeshThumbnail(args, {.mesh = PreviewSphereMeshId,
                                             .material = args.asset,
                                             .pitch = MaterialThumbnailPitch,
                                             .yaw = MaterialThumbnailYaw});
         }),
         .version = MaterialThumbnailVersion,
         .lease = lease});
    if (!thumbnail) {
        Log::Error(LogEditorMaterial, "The material thumbnails could not be registered ({Error})",
                   ErrorCodeName(thumbnail.Error()));
        unwind();
        return Result<void>::Failure(thumbnail.Error());
    }

    auto frame = shell.extensions.RegisterFrameExtension(
        {.owner = MaterialEditorMenuOwnerName,
         .update = Delegate<void()>::CreateRaw(this, &MaterialEditorRegistration::Tick),
         .needsFrames = Delegate<bool()>::CreateRaw(this, &MaterialEditorRegistration::NeedsFrames),
         .detach = {},
         .lease = lease});
    if (!frame) {
        Log::Error(LogEditorMaterial,
                   "The material editor frame update could not be registered ({Error})",
                   ErrorCodeName(frame.Error()));
        unwind();
        return Result<void>::Failure(frame.Error());
    }

    // 인스턴스 창은 이 등록의 설정과 catalog를 쓴다.
    if (auto instances = instances_.Register(
            {.extensions = shell.extensions,
             .kinds = shell.kinds,
             .commands = shell.commands,
             .menus = shell.menus,
             .preferences = preferences_,
             .catalog = Delegate<Result<const MaterialCookCatalog*>(NamePool*)>::CreateLambda(
                 [self](NamePool* names) noexcept {
                     using CatalogResult = Result<const MaterialCookCatalog*>;
                     const Result<void> ready = self->catalog_.Ensure(names);
                     return ready ? CatalogResult::Success(self->catalog_.Get())
                                  : CatalogResult::Failure(ready.Error());
                 }),
             .notifications = shell.notifications,
             .viewports = shell.viewports,
             .openSettings = shell.openSettings,
             .targets = Delegate<MaterialInstanceTargets(ShellHostProfile*)>::CreateLambda(
                 [self](ShellHostProfile* host) noexcept {
                     Targets targets{.nodeFormatId = String(self->allocator_)};
                     self->ReadTargets(host, targets);
                     return MaterialInstanceTargets{.material = targets.material,
                                                    .platforms = Move(targets.platforms)};
                 }),
             .platformChoice = &platformChoice_},
            lease);
        !instances) {
        unwind();
        return instances;
    }

    if (auto functions = RegisterFunctions(shell, lease); !functions) {
        instances_.Release();
        unwind();
        return functions;
    }

    kind_ = Move(kind.Value());
    frame_ = Move(frame.Value());
    thumbnail_ = Move(thumbnail.Value());
    editor_ = Move(editor.Value());
    preSave_ = Move(preSave.Value());
    extensions_ = &shell.extensions;
    commands_ = &shell.commands;
    notifications_ = shell.notifications;
    viewports_ = shell.viewports;
    openSettings_ = shell.openSettings;
    reveal_ = MaterialNodeReveal::CreateRaw(this, &MaterialEditorRegistration::RevealNode);
    shaders_ = shell.shaders;
    return Result<void>::Success();
}

Result<void> MaterialEditorRegistration::RegisterFunctions(const Shell& shell,
                                                           const ModuleLease& lease) noexcept {
    using material::MaterialFunctionUsage;
    MaterialEditorRegistration* self = this;
    const TypeId function = ObjectTypeIdOf<MaterialFunction>();
    const auto creator = [self](MaterialFunctionUsage usage) noexcept {
        return AssetCreator::CreateLambda([self, usage](const AssetCreateArgs& args) noexcept {
            return self->CreateFunction(args, usage);
        });
    };
    const auto keep = [](auto&& registered, auto& token) noexcept {
        if (registered) {
            token = Move(registered.Value());
            return Result<void>::Success();
        }

        return Result<void>::Failure(registered.Error());
    };
    Result<void> done =
        keep(shell.kinds.Register({.type = function,
                                   .displayName = Text(MaterialFunctionKindText),
                                   .icon = MaterialKindIcon,
                                   .tint = ui::ThemeSlot::AccentGreen,
                                   .categories = AssetCategoryBit(AssetCategory::Material),
                                   .open = {},
                                   .create = creator(MaterialFunctionUsage::General),
                                   .createSection = Text(MaterialAdvancedMenuText),
                                   .lease = lease}),
             functionKind_);
    if (done) {
        done = keep(
            shell.kinds.RegisterCreation({.type = function,
                                          .displayName = Text(MaterialLayerKindText),
                                          .defaultName = NewMaterialLayerName,
                                          .icon = MaterialKindIcon,
                                          .categories = AssetCategoryBit(AssetCategory::Material),
                                          .create = creator(MaterialFunctionUsage::Layer),
                                          .createSection = Text(MaterialLayersMenuText),
                                          .lease = lease}),
            layerCreation_);
    }

    if (done) {
        done = keep(
            shell.kinds.RegisterCreation({.type = function,
                                          .displayName = Text(MaterialLayerBlendKindText),
                                          .defaultName = NewMaterialLayerBlendName,
                                          .icon = MaterialKindIcon,
                                          .categories = AssetCategoryBit(AssetCategory::Material),
                                          .create = creator(MaterialFunctionUsage::LayerBlend),
                                          .createSection = Text(MaterialLayersMenuText),
                                          .lease = lease}),
            layerBlendCreation_);
    }

    if (!done) {
        Log::Error(LogEditorMaterial,
                   "The Material Function asset kind could not be registered ({Error})",
                   ErrorCodeName(done.Error()));
        ReleaseFunctions();
    }

    return done;
}

void MaterialEditorRegistration::ReleaseFunctions() noexcept {
    layerBlendCreation_.Reset();
    layerCreation_.Reset();
    functionKind_.Reset();
}

void MaterialEditorRegistration::Tick() noexcept {
    for (const WeakPtr<MaterialEditorWindow>& weak : windows_) {
        if (const SharedPtr<MaterialEditorWindow> window = weak.Lock()) {
            window->Update();
        }
    }

    instances_.Tick();
    PublishPreviewBundles();
}

void MaterialEditorRegistration::PublishPreviewBundles() noexcept {
    if (!previewBundles_) {
        return;
    }

    bool isOpen = AnyBakery();
    bool isUpdating = false;
    for (const WeakPtr<MaterialEditorWindow>& weak : windows_) {
        const SharedPtr<MaterialEditorWindow> window = weak.Lock();
        isOpen = isOpen || window;
        isUpdating =
            isUpdating || (window && window->Applying() && window->Applying()->IsUpdating());
    }

    if (!isOpen) {
        previewBundles_->ReleaseUnused();
        return;
    }

    // 편집한 머티리얼이 먼저다. 그 셰이더가 표에 오른 뒤 함께 컴파일한다.
    if (!isUpdating && previewBundles_->CanPublish()) {
        previewBundles_->Publish();
    }
}

MaterialNodePreviewBundles* MaterialEditorRegistration::EnsurePreviewBundles() noexcept {
    if (shaders_ == nullptr || shaders_->Provider() == nullptr) {
        return nullptr;
    }

    if (!previewBundles_) {
        const render::EngineShaderHost* host = shaders_;
        auto made = UniquePtr<MaterialNodePreviewBundles>::TryMake(
            allocator_, allocator_, shader::DevelopmentMaterialBundles(),
            MaterialNodePreviewBundles::IsAdopted::CreateLambda(
                [host](uint64 bundle) noexcept { return host->ProjectBundles().Contains(bundle); }),
            MaterialNodePreviewBundles::Adoptions::CreateLambda(
                [host]() noexcept { return host->ProjectBundles().Generation(); }));
        if (!made) {
            Log::Error(LogEditorMaterial, "The material node previews could not start ({Error})",
                       ErrorCodeName(made.Error()));
            return nullptr;
        }

        previewBundles_ = Move(made.Value());
    }

    return previewBundles_.Get();
}

bool MaterialEditorRegistration::AnyBakery() const noexcept {
    for (const WeakPtr<MaterialBakery>& weak : bakeries_) {
        if (weak.Lock()) {
            return true;
        }
    }

    return false;
}

Result<SharedPtr<MaterialBakery>>
MaterialEditorRegistration::MakeBakery(const AssetEditorArgs& args) noexcept {
    using Made = Result<SharedPtr<MaterialBakery>>;
    const AssetEditorPreviewArgs& preview = args.preview;
    if (args.details.assets == nullptr || preview.renderer == nullptr ||
        preview.textures == nullptr) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    EditorPackageSet& packages = args.details.assets->Packages();
    if (auto ready = catalog_.Ensure(packages.Registry().Names()); !ready) {
        return Made::Failure(ready.Error());
    }

    Targets targets{.nodeFormatId = String(allocator_)};
    ReadTargets(args.hostProfile, targets);
    MaterialNodePreviewBundles* const bundles = EnsurePreviewBundles();
    if (bundles == nullptr || !targets.nodes || targets.nodeFormatId.IsEmpty()) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    auto textures = MakeShellNodeTextureAccess(allocator_, *preview.textures);
    if (!textures) {
        return Made::Failure(textures.Error());
    }

    auto bakery = SharedPtr<MaterialNodeBakery>::TryMake(
        allocator_, allocator_,
        MaterialNodeBakery::Args{.packages = packages,
                                 .catalog = *catalog_.Get(),
                                 .target = targets.nodes.Value(),
                                 .formatId = targets.nodeFormatId.View(),
                                 .renderer = *preview.renderer,
                                 .bundles = *bundles,
                                 .textures = Move(textures.Value()),
                                 .applied = args.appliedEdits});
    if (!bakery) {
        return Made::Failure(bakery.Error());
    }

    if (auto ready = bakery.Value()->Initialize(); !ready) {
        return Made::Failure(ready.Error());
    }

    for (usize at = bakeries_.Size(); at > 0; --at) {
        if (!bakeries_[at - 1].Lock()) {
            (void)bakeries_.TryRemoveAtSwap(at - 1);
        }
    }

    SharedPtr<MaterialBakery> made(Move(bakery.Value()));
    if (auto kept = bakeries_.TryPushBack(WeakPtr<MaterialBakery>(made)); !kept) {
        return Made::Failure(kept.Error());
    }

    return Made::Success(Move(made));
}

bool MaterialEditorRegistration::NeedsFrames() const noexcept {
    for (const WeakPtr<MaterialEditorWindow>& weak : windows_) {
        const SharedPtr<MaterialEditorWindow> window = weak.Lock();
        if (window && window->NeedsFrames()) {
            return true;
        }
    }

    return instances_.NeedsFrames() || (previewBundles_ && previewBundles_->CanPublish());
}

void MaterialEditorRegistration::Release() noexcept {
    frame_.Reset();
    thumbnail_.Reset();
    // 편집기 등록을 먼저 놓는다(host가 그 창 내용을 놓는다 — 내용은 catalog 등록부를 가리킨다).
    editor_.Reset();
    ReleaseFunctions();
    instances_.Release();
    preSave_.Reset();
    kind_.Reset();
    menuOwner_.Reset();
    hierarchy_.Reset();
    ReleaseCommands();
    // 다른 편집기가 아직 쥔 것도 catalog와 묶음 표를 놓기 전에 멈춘다.
    for (const WeakPtr<MaterialBakery>& weak : bakeries_) {
        if (const SharedPtr<MaterialBakery> bakery = weak.Lock()) {
            bakery->Stop();
        }
    }

    bakeries_.Clear();
    // extensions_를 비우기 전에 놓는다(셸이 살아 있으면 그래프 세션을 닫아야 한다).
    catalog_.Release();
    previewBundles_.Reset();
    shaders_ = nullptr;
    preferences_.Detach();
    favorites_.Detach();
    platformChoice_.Detach();
    extensions_ = nullptr;
    commands_ = nullptr;
    notifications_ = nullptr;
    viewports_ = nullptr;
    openSettings_ = nullptr;
    reveal_ = {};
}

Result<void> MaterialEditorRegistration::RegisterCommands(const Shell& shell,
                                                          const ModuleLease& lease) noexcept {
    // 셋은 첫 Register에서 한 번 만든다(다시 올리면 같은 셋 — 열린 창 명령 목록도 같은 셋을 쥔다).
    if (!commandSet_) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        if (!made) {
            Log::Error(LogEditorMaterial,
                       "The material editor command set could not be made ({Error})",
                       ErrorCodeName(made.Error()));
            return Result<void>::Failure(made.Error());
        }

        commandSet_ = Move(made.Value());
    }

    ui::CommandSet& set = *commandSet_;
    const auto define = [&set](const MaterialEditorCommandRow& row) noexcept {
        if (set.Find(row.id) != nullptr) {
            return Result<void>::Success();
        }

        auto added =
            set.Add(row.id, row.label, row.toolTip, row.chords, MaterialEditorCommandCategory);
        if (!added) {
            Log::Error(LogEditorMaterial,
                       "The material editor commands could not be defined ({Error})",
                       ErrorCodeName(added.Error()));
        }

        return added;
    };
    for (const MaterialEditorCommandRow& row : MaterialEditorCommandRows) {
        if (auto defined = define(row); !defined) {
            return defined;
        }
    }

    for (usize index = 0; index < static_cast<usize>(MaterialNodeAction::Count); ++index) {
        const auto action = static_cast<MaterialNodeAction>(index);
        const MaterialNodeActionInfo& info = MaterialNodeActionInfoOf(action);
        if (auto defined = define({.id = info.command,
                                   .label = info.label,
                                   .toolTip = info.toolTip,
                                   .chords = action == MaterialNodeAction::CreateComponentMask
                                                 ? MaterialEditorComponentMaskChords
                                                 : ui::CommandChords{}});
            !defined) {
            return defined;
        }
    }

    // 부모는 GraphEditor 셋이다(단축키 겹침 검사 범위). 없으면 창이 NotReady로 열리지 않는다.
    const ui::CommandSet* graphEditor = shell.commands.FindSet(GraphEditorCommandSetName);
    if (graphEditor == nullptr) {
        Log::Warning(LogEditorMaterial, "The material editor commands have no graph editor command "
                                        "set to check shortcut clashes against");
    }

    if (auto parented = set.SetParent(graphEditor); !parented) {
        Log::Error(LogEditorMaterial,
                   "The material editor commands could not take the graph editor parent ({Error})",
                   ErrorCodeName(parented.Error()));
        return parented;
    }

    auto token = shell.commands.RegisterSet(MaterialEditorCommandSetName, set, lease);
    if (!token) {
        Log::Error(LogEditorMaterial,
                   "The material editor commands could not be registered ({Error})",
                   ErrorCodeName(token.Error()));
        ReleaseCommands();
        return Result<void>::Failure(token.Error());
    }

    commandsToken_ = Move(token.Value());
    if (!nodeCommandSet_) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        if (!made) {
            Log::Error(LogEditorMaterial, "The material node key set could not be made ({Error})",
                       ErrorCodeName(made.Error()));
            ReleaseCommands();
            return Result<void>::Failure(made.Error());
        }

        nodeCommandSet_ = Move(made.Value());
    }

    auto defined = DefineMaterialNodeCommands(*nodeCommandSet_);
    if (defined) {
        auto registered =
            shell.commands.RegisterSet(MaterialNodeCommandSetName, *nodeCommandSet_, lease);
        defined = registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
        if (registered) {
            nodeCommandsToken_ = Move(registered.Value());
        }
    }

    if (!defined) {
        Log::Error(LogEditorMaterial, "The material node keys could not be registered ({Error})",
                   ErrorCodeName(defined.Error()));
        ReleaseCommands();
    }

    return defined;
}

void MaterialEditorRegistration::ReleaseCommands() noexcept {
    nodeCommandsToken_.Reset();
    commandsToken_.Reset();
    // 부모(GraphEditor)는 GraphView 모듈이 쥐므로 끊는다(다음 Register가 다시 잇는다 — SetParent
    // 수명 계약). 셋은 열린 창 명령 목록이 놓을 때까지 산다.
    if (commandSet_) {
        (void)commandSet_->SetParent(nullptr);
    }
}

Result<void> MaterialEditorRegistration::RegisterToolBar(const Shell& shell,
                                                         const ModuleLease& lease) noexcept {
    auto owner = shell.menus.CreateOwner(MaterialEditorMenuOwnerName, lease);
    if (!owner) {
        Log::Error(LogEditorMaterial, "The material editor menu owner could not be made ({Error})",
                   ErrorCodeName(owner.Error()));
        return Result<void>::Failure(owner.Error());
    }

    // 툴바는 host가 창을 열 때 등록한다(등록 전 이름에도 더한다 — 25장 STD74). 묶음 순서는
    // 부모 CommonActions 뒤 MaterialTools·Graph다.
    MenuRegistry& menus = shell.menus;
    const MenuOwnerToken& token = owner.Value();
    const auto shownForMaterials = [this]() noexcept {
        return Delegate<bool(const MenuFillContext&)>::CreateLambda(
            [this](const MenuFillContext& context) noexcept { return !IsFunctionWindow(context); });
    };
    Result<void> added =
        menus.AddSection(token, MaterialEditorToolBarName, {.name = MaterialEditorToolsSection});
    if (added) {
        added = menus.AddSection(token, MaterialEditorToolBarName,
                                 {.name = MaterialEditorGraphSection});
    }

    if (added) {
        added = menus.AddSection(token, MaterialEditorToolBarName,
                                 {.name = MaterialEditorStatsSection});
    }

    // UE와 같은 순서다: Apply, Search, Home, Hierarchy, Live Update.
    if (added) {
        added = menus.AddEntry(token, MaterialEditorToolBarName, MaterialEditorToolsSection,
                               MaterialEditorCommandEntry(MaterialEditorApplyEntry,
                                                          MaterialEditorApplyCommand,
                                                          MaterialEditorApplyIcon));
    }

    if (added) {
        added = menus.AddEntry(token, MaterialEditorToolBarName, MaterialEditorToolsSection,
                               MaterialEditorCommandEntry(MaterialEditorSearchEntry,
                                                          MaterialEditorSearchCommand,
                                                          ui::icons::Search));
    }

    if (added) {
        added =
            menus.AddEntry(token, MaterialEditorToolBarName, MaterialEditorToolsSection,
                           MaterialEditorCommandEntry(MaterialEditorHomeEntry,
                                                      MaterialEditorHomeCommand, GraphHomeIcon));
    }

    if (added) {
        auto hierarchy = UniquePtr<MaterialHierarchyMenu>::TryMake(
            allocator_, allocator_,
            MaterialHierarchyMenu::Shell{.extensions = shell.extensions,
                                         .kinds = shell.kinds,
                                         .notifications = shell.notifications});
        if (hierarchy) {
            hierarchy_ = Move(hierarchy.Value());
            added = hierarchy_->Register(menus, token,
                                         {.toolBar = MaterialEditorToolBarName,
                                          .section = MaterialEditorToolsSection,
                                          .menu = MaterialEditorHierarchyMenuName});
        } else {
            added = Result<void>::Failure(hierarchy.Error());
        }
    }

    if (added) {
        added = menus.RegisterMenu(token, MaterialEditorLiveUpdateMenuName);
    }

    if (added) {
        added = menus.AddEntry(token, MaterialEditorToolBarName, MaterialEditorToolsSection,
                               {.kind = MenuEntryKind::SubMenu,
                                .name = MaterialEditorLiveUpdateEntry,
                                .label = Text(MaterialEditorLiveUpdateText),
                                .action = {.icon = MaterialEditorLiveUpdateIcon,
                                           .toolTip = Text(MaterialEditorLiveUpdateToolTip)},
                                .subMenu = MaterialEditorLiveUpdateMenuName});
    }

    if (added) {
        added =
            menus.AddEntry(token, MaterialEditorLiveUpdateMenuName, MaterialEditorLiveUpdateSection,
                           MaterialEditorCommandEntry(MaterialEditorLivePreviewEntry,
                                                      MaterialEditorLivePreviewCommand, {},
                                                      ui::MenuCheckKind::Check));
    }

    if (added) {
        added =
            menus.AddEntry(token, MaterialEditorLiveUpdateMenuName, MaterialEditorLiveUpdateSection,
                           MaterialEditorCommandEntry(MaterialEditorRealtimeNodesEntry,
                                                      MaterialEditorRealtimeNodesCommand, {},
                                                      ui::MenuCheckKind::Check));
    }

    if (added) {
        added =
            menus.AddEntry(token, MaterialEditorLiveUpdateMenuName, MaterialEditorLiveUpdateSection,
                           MaterialEditorCommandEntry(MaterialEditorAllNodePreviewsEntry,
                                                      MaterialEditorAllNodePreviewsCommand, {},
                                                      ui::MenuCheckKind::Check));
    }

    if (added) {
        added = RegisterGraphToolMenus(menus, token);
    }

    // Auto Arrange는 캔버스 GraphEditor 목록에서 찾는다(창 내용 elementCommands — 세부 4).
    if (added) {
        added = menus.AddEntry(token, MaterialEditorToolBarName, MaterialEditorGraphSection,
                               MaterialEditorCommandEntry(MaterialEditorAutoArrangeEntry,
                                                          GraphAutoArrangeCommand,
                                                          GraphAutoArrangeIcon));
    }

    if (added) {
        added = menus.AddEntry(
            token, MaterialEditorToolBarName, MaterialEditorStatsSection,
            MaterialEditorCommandEntry(MaterialEditorStatsEntry, MaterialEditorStatsCommand,
                                       panel_icons::Stats, ui::MenuCheckKind::Check));
    }

    if (added) {
        MenuEntryDesc platformStats = MaterialEditorCommandEntry(
            MaterialEditorPlatformStatsEntry, MaterialEditorPlatformStatsCommand,
            panel_icons::PlatformStats, ui::MenuCheckKind::Check);
        platformStats.isShown = shownForMaterials();
        added = menus.AddEntry(token, MaterialEditorToolBarName, MaterialEditorStatsSection,
                               Move(platformStats));
    }

    if (added) {
        added = menus.RegisterMenu(token, MaterialEditorWiresMenuName);
    }

    if (added) {
        added = menus.AddEntry(
            token, MaterialEditorToolBarName, MaterialEditorGraphSection,
            {.kind = MenuEntryKind::SubMenu,
             .name = MaterialEditorWiresEntry,
             .label = Text(MaterialEditorWiresText),
             .action = {.icon = GraphWireStyleIcon, .toolTip = Text(MaterialEditorWiresToolTip)},
             .subMenu = MaterialEditorWiresMenuName});
    }

    if (added) {
        added = menus.AddEntry(token, MaterialEditorWiresMenuName, MaterialEditorWireShapeSection,
                               MaterialEditorCommandEntry(MaterialEditorCurveWiresEntry,
                                                          MaterialEditorCurveWiresCommand, {},
                                                          ui::MenuCheckKind::Radio));
    }

    if (added) {
        added = menus.AddEntry(token, MaterialEditorWiresMenuName, MaterialEditorWireShapeSection,
                               MaterialEditorCommandEntry(MaterialEditorLineWiresEntry,
                                                          MaterialEditorLineWiresCommand, {},
                                                          ui::MenuCheckKind::Radio));
    }

    if (added) {
        added = RegisterPreviewToolBar(shell, token);
    }

    if (!added) {
        Log::Error(LogEditorMaterial,
                   "The material editor toolbar could not be registered ({Error})",
                   ErrorCodeName(added.Error()));
        return added;
    }

    menuOwner_ = Move(owner.Value());
    return Result<void>::Success();
}

Result<void>
MaterialEditorRegistration::RegisterPreviewToolBar(const Shell& shell,
                                                   const MenuOwnerToken& owner) noexcept {
    MaterialEditorRegistration* self = this;
    return shell.menus.AddDynamicSection(
        owner, EditorPreviewToolbarMenuName,
        {.name = MaterialPreviewMeshSection,
         .insert = {.position = MenuInsertPosition::Before,
                    .target = EditorPreviewToolbarViewSection}},
        {.toolBar = ToolBarDynamicFill::CreateLambda(
             [self](ui::ToolBarBuilder& bar, const MenuFillContext& context) noexcept {
                 return self->FillPreviewToolBar(bar, context);
             })});
}

Result<void>
MaterialEditorRegistration::FillPreviewToolBar(ui::ToolBarBuilder& bar,
                                               const MenuFillContext& context) noexcept {
    const auto* shown = context.Find<EditorPreviewViewportContext>();
    if (shown == nullptr || shown->viewport == nullptr) {
        return Result<void>::Success();
    }

    for (const WeakPtr<MaterialEditorWindow>& weak : windows_) {
        const SharedPtr<MaterialEditorWindow> window = weak.Lock();
        if (window && window->Preview() && window->Preview()->Viewport().Get() == shown->viewport) {
            return AppendMaterialPreviewToolBar(bar, allocator_, window->Preview());
        }
    }

    if (const SharedPtr<MaterialPreview> preview = instances_.FindPreview(shown->viewport)) {
        return AppendMaterialPreviewToolBar(bar, allocator_, preview);
    }

    // 다른 편집기의 미리보기다.
    return Result<void>::Success();
}

Result<void> MaterialEditorRegistration::SyncReferences(const AssetPreSaveArgs& args) noexcept {
    // 참조 맞춤이 연 의존 패키지는 열어 둔다(5.4절 — 닫으면 저장 경로가 다시 연다).
    uint64 opens = 0;
    EditorDependencyOpener opener(args.packages, opens);
    auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    const MaterialCookGatherContext gather{.registry = &args.packages.Registry(),
                                           .access = args.packages.Access(),
                                           .opener = &opener,
                                           .nodes = nodes.Value().Get()};
    bool changed = false;
    return SyncMaterialReferences(gather, args.object, changed);
}

void MaterialEditorRegistration::ReadTargets(ShellHostProfile* host, Targets& out) noexcept {
    if (host == nullptr) {
        Log::Info(LogEditorMaterial,
                  "The material editor has no host profile; materials are not checked");
        return;
    }

    TargetProfile profile(allocator_);
    Array<shader::ShaderFormatFacts> formats(allocator_);
    Array<String> compilable(allocator_);
    uint32 renderPaths = 0;
    // 실패의 까닭은 읽는 쪽이 남긴다.
    if (!host->Read(profile, formats, &compilable) || !host->ReadRenderPaths(renderPaths)) {
        return;
    }

    const shader::ShaderFormatFacts* format = FindHostMaterialFormat(profile, formats.View());
    if (format == nullptr) {
        Log::Error(LogEditorMaterial, "The target profile has no known shader format; materials "
                                      "are not checked");
    } else {
        out.material = MakeMaterialCookTarget(material::MaterialQualityLevel::None, *format,
                                              profile.shaderSettings, renderPaths);
    }

    // 렌더러가 쓰는 형식이다(셰이더 호스트가 없으면 비었다).
    char used[shader::MaxShaderFormatIdBytes] = {};
    if (shaders_ != nullptr) {
        shaders_->ProjectBundles().CopyFormatId(used);
    }

    auto platforms = MakeMaterialPlatforms(allocator_, {.formats = formats.View(),
                                                        .compilable = compilable.View(),
                                                        .drawnFormat = used,
                                                        .shaderSettings = &profile.shaderSettings,
                                                        .renderPaths = renderPaths});
    if (platforms) {
        out.platforms = Move(platforms.Value());
    } else {
        Log::Error(LogEditorMaterial,
                   "The platforms of the material platform stats could not be listed ({Error})",
                   ErrorCodeName(platforms.Error()));
    }

    if (shaders_ == nullptr) {
        return;
    }

    // 개발 셰이더 공급자는 렌더러가 쓰는 형식만 컴파일한다. 프로필의 첫 형식과 다를 수
    // 있다(D3D11이나 Vulkan으로 켠 에디터).
    const shader::ShaderFormatFacts* drawn = FindMaterialCookFormat(formats.View(), used);
    if (drawn == nullptr) {
        Log::Warning(LogEditorMaterial,
                     "The renderer's shader format '{Format}' is not known; the material nodes "
                     "show no previews",
                     StringView(used));
        return;
    }

    if (auto named = out.nodeFormatId.TryAssign(drawn->FormatId()); !named) {
        Log::Error(LogEditorMaterial, "The shader format could not be named ({Error})",
                   ErrorCodeName(named.Error()));
        return;
    }

    out.nodes = MakeMaterialCookTarget(material::MaterialQualityLevel::None, *drawn,
                                       profile.shaderSettings, renderPaths);
}

Result<AssetEditorContent> MaterialEditorRegistration::Make(const AssetEditorArgs& args) noexcept {
    // 그래프 세션 Open은 결합 등록부와 에셋 Registry의 Name pool이 같기를 요구한다.
    NamePool* names = args.details.assets != nullptr
                          ? args.details.assets->Packages().Registry().Names()
                          : nullptr;
    if (auto ready = catalog_.Ensure(names); !ready) {
        return Result<AssetEditorContent>::Failure(ready.Error());
    }

    // 설정 문맥은 셸이 창 재료로 준다. 붙이지 못한 까닭은 preferences가 남긴다 — 값은 이 실행
    // 동안만 남는다.
    if (args.preview.settings != nullptr) {
        (void)preferences_.Attach(*args.preview.settings, platform::PhysicalFileSystem());
        (void)favorites_.Attach(*args.preview.settings, platform::PhysicalFileSystem());
        (void)platformChoice_.Attach(*args.preview.settings, platform::PhysicalFileSystem());
    }

    auto window = SharedPtr<MaterialEditorWindow>::TryMake(allocator_, allocator_);
    if (!window) {
        return Result<AssetEditorContent>::Failure(window.Error());
    }

    Targets targets{.nodeFormatId = String(allocator_)};
    ReadTargets(args.hostProfile, targets);
    const MaterialEditorWindowArgs windowArgs{
        .editor = &args,
        .commandSet = commandSet_,
        .extensions = extensions_,
        .registry = &catalog_.Get()->MutableRegistry(),
        .nodes = &catalog_.Get()->Catalog(),
        .catalog = catalog_.Get(),
        .target = targets.material,
        .nodeTarget = targets.nodes,
        .nodeFormatId = targets.nodeFormatId.View(),
        .previewBundles = EnsurePreviewBundles(),
        .visuals = catalog_.Visuals(),
        .generic = commands_ != nullptr ? commands_->FindSet(GenericCommandSetName) : nullptr,
        .graphEditor =
            commands_ != nullptr ? commands_->FindSet(GraphEditorCommandSetName) : nullptr,
        .nodeCommands = nodeCommandSet_,
        .bindings = commands_ != nullptr ? &commands_->Bindings() : nullptr,
        .preferences = &preferences_,
        .favorites = &favorites_,
        .platforms = targets.platforms,
        .platformChoice = &platformChoice_,
        .viewports = viewports_,
        .openSettings = openSettings_,
        .notifications = notifications_,
        .reveal = &reveal_};
    if (auto built = window.Value()->Build(windowArgs); !built) {
        return Result<AssetEditorContent>::Failure(built.Error());
    }

    // self-test 검사가 찾을 수 있게 약하게 쥔다(놓인 창은 여기서 치운다).
    for (usize index = windows_.Size(); index > 0; --index) {
        if (!windows_[index - 1].Lock()) {
            (void)windows_.TryRemoveAt(index - 1);
        }
    }

    if (auto kept = windows_.TryPushBack(WeakPtr<MaterialEditorWindow>(window.Value())); !kept) {
        window.Value()->Release();
        return Result<AssetEditorContent>::Failure(kept.Error());
    }

    // 창 내용 객체는 release가 쥔다(host가 release를 부른 뒤 놓는다).
    SharedPtr<MaterialEditorWindow> kept = window.Value();
    auto release = Delegate<void()>::TryCreateLambda(
        allocator_, [kept = Move(kept)]() noexcept { kept->Release(); });
    if (!release) {
        window.Value()->Release();
        return Result<AssetEditorContent>::Failure(release.Error());
    }

    const SharedPtr<ui::DockManager>& docks = window.Value()->Docks();
    AssetEditorContent content{.element = SharedPtr<ui::Element>(docks),
                               .commands = window.Value()->Commands(),
                               .elementCommands = window.Value()->ElementCommands(),
                               .docks = docks,
                               .layoutVariant = IsFunctionSubject(window.Value()->SubjectKind())
                                                    ? MaterialFunctionLayoutVariant
                                                    : StringView(),
                               .release = Move(release.Value())};
    ConnectApplying(window.Value()->Applying(), content);
    return Result<AssetEditorContent>::Success(Move(content));
}

bool MaterialEditorRegistration::RevealNode(AssetId asset, Guid node) noexcept {
    for (const WeakPtr<MaterialEditorWindow>& weak : windows_) {
        const SharedPtr<MaterialEditorWindow> window = weak.Lock();
        if (window && window->Asset() == asset && window->RevealNode(node)) {
            return true;
        }
    }

    return false;
}

GraphEditing* MaterialEditorRegistration::Graphs() const noexcept {
    return extensions_ != nullptr ? extensions_->Graphs() : nullptr;
}

Result<nodegraph::NodeTypeRegistry*> MaterialEditorRegistration::NodeTypes() noexcept {
    EditorAssetSession* const session =
        extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    if (session == nullptr || !session->IsOpen()) {
        return Result<nodegraph::NodeTypeRegistry*>::Failure(ErrorCode::NotReady);
    }

    if (auto ready = catalog_.Ensure(session->Packages().Registry().Names()); !ready) {
        return Result<nodegraph::NodeTypeRegistry*>::Failure(ready.Error());
    }

    return Result<nodegraph::NodeTypeRegistry*>::Success(&catalog_.Get()->MutableRegistry());
}

Result<AssetId> MaterialEditorRegistration::Create(const AssetCreateArgs& args) noexcept {
    MaterialEditorRegistration* self = this;
    return CreateWith(
        args,
        AssetCreateInitializer::CreateLambda([self](const AssetCreateInitArgs& initArgs) noexcept {
            return FillNewMaterial(self->catalog_.Get()->Registry(), initArgs);
        }));
}

Result<AssetId>
MaterialEditorRegistration::CreateFunction(const AssetCreateArgs& args,
                                           material::MaterialFunctionUsage usage) noexcept {
    MaterialEditorRegistration* self = this;
    return CreateWith(args, AssetCreateInitializer::CreateLambda(
                                [self, usage](const AssetCreateInitArgs& initArgs) noexcept {
                                    return FillNewMaterialFunction(*self->catalog_.Get(), usage,
                                                                   initArgs);
                                }));
}

Result<AssetId>
MaterialEditorRegistration::CreateWith(const AssetCreateArgs& args,
                                       const AssetCreateInitializer& init) noexcept {
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    if (session == nullptr || !session->IsOpen()) {
        Log::Error(LogEditorMaterial,
                   "The material asset '{Path}' could not be created: the editor asset session is "
                   "not attached or not open",
                   args.path);
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    if (auto ready = catalog_.Ensure(session->Packages().Registry().Names()); !ready) {
        Log::Error(LogEditorMaterial,
                   "The material asset '{Path}' could not be created: the material node catalog is "
                   "not ready ({Error})",
                   args.path, ErrorCodeName(ready.Error()));
        NotifyCreateFailed(ready.Error());
        return Result<AssetId>::Failure(ready.Error());
    }

    AssetOperationReport report(allocator_);
    if (auto created = session->CreateAsset(args.path, args.type, init, report); !created) {
        Log::Error(LogEditorMaterial,
                   "The material asset '{Path}' could not be created ({Error}, {Diagnostic})",
                   args.path, ErrorCodeName(created.Error()),
                   AssetDiagnosticName(report.diagnostic.code));
        NotifyCreateFailed(created.Error());
        return Result<AssetId>::Failure(created.Error());
    }

    // 편집기는 열지 않는다(UE OnFinalizeCreateAsset — Asset Browser가 새 항목을 고른다).
    return Result<AssetId>::Success(report.id);
}

bool MaterialEditorRegistration::IsFunctionWindow(const MenuFillContext& context) const noexcept {
    const auto* editor = context.Find<AssetEditorMenuContext>();
    for (const WeakPtr<MaterialEditorWindow>& weak : windows_) {
        const SharedPtr<MaterialEditorWindow> window = weak.Lock();
        if (editor != nullptr && window && window->Docks().Get() == editor->docks) {
            return IsFunctionSubject(window->SubjectKind());
        }
    }

    return false;
}

void MaterialEditorRegistration::NotifyCreateFailed(ErrorCode error) noexcept {
    if (notifications_ == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(MaterialCreateFailedText);
    info.subText = Text::FromValue(ErrorCodeName(error));
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications_->AddShowLogLink(info);
    // 띄우지 못하면 Add가 원인 Warning을 남긴다.
    (void)notifications_->Add(Move(info));
}

bool MaterialEditorRegistration::SelfCheck(ui::Element& content,
                                           const PanelSelfCheckContext& context) noexcept {
    for (const WeakPtr<MaterialEditorWindow>& weak : windows_) {
        SharedPtr<MaterialEditorWindow> window = weak.Lock();
        if (window && window->Docks().Get() == &content) {
            return window->SelfCheck(context);
        }
    }

    Log::Error(LogEditorMaterial, "The material editor self check got content it did not make");
    return false;
}

bool MaterialEditorRegistration::AnyWindow(void* context) noexcept {
    const auto& self = *static_cast<const MaterialEditorRegistration*>(context);
    for (const WeakPtr<MaterialEditorWindow>& weak : self.windows_) {
        if (weak.Lock()) {
            return true;
        }
    }

    return self.AnyBakery();
}

Result<usize>
MaterialEditorRegistration::CloseSessions(void* context,
                                          const nodegraph::NodeTypeRegistry& registry) noexcept {
    const auto& self = *static_cast<const MaterialEditorRegistration*>(context);
    GraphEditing* const graphs = self.Graphs();
    return graphs != nullptr ? graphs->CloseSessions(registry) : Result<usize>::Success(0);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
