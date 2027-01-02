#pragma once

#include <EditorFramework/Menus/MenuRegistry.h>
#include <Localization/Loc.h>

namespace rocks::editor {

// Outliner 문맥 메뉴 묶음 이름이다(Docs/Design/RocksStrata 25장 STD82·25.5절 7 — 다른 모듈의 자리
// 대상).
// 동적 묶음 "Outliner"다(Hierarchy 뒤, UE MainSection).
inline constexpr StringView OutlinerItemsSection = "Items";
inline constexpr TextLiteral OutlinerItemsHeading = Loc("LevelEditor.Outliner.Items", "Outliner");
// 묶음 "Asset Options"다(36장 36.3절 20 — UE ActorGeneral). 배치 하위 메뉴도 여기에 든다.
inline constexpr StringView OutlinerActorAssetSection = "ActorAsset";
inline constexpr TextLiteral OutlinerAssetOptionsHeading =
    Loc("LevelEditor.Outliner.AssetOptions", "Asset Options");
// Actor 위 동적 묶음 "Actor Options"다(36장 36.3절 19 — Asset Options 뒤, UE ActorOptions).
inline constexpr StringView OutlinerActorOptionsSection = "ActorOptions";
inline constexpr TextLiteral OutlinerActorOptionsHeading =
    Loc("LevelEditor.Outliner.ActorOptions", "Actor Options");
// 도는 게임의 Actor 위 동적 묶음 "Preview"다(54.7절 — ActorOptions 뒤, UE ActorPreview).
inline constexpr StringView OutlinerActorPreviewSection = "ActorPreview";
inline constexpr TextLiteral OutlinerActorPreviewHeading =
    Loc("LevelEditor.Outliner.ActorPreview", "Preview");
// 동적 묶음 "Hierarchy"다(41장 41.4절 5·46.5절 — 메뉴 맨 앞, UE FillDefaultContextBaseMenu
// "Section" 머리 Hierarchy).
inline constexpr StringView OutlinerWorldSection = "World";
inline constexpr TextLiteral OutlinerHierarchyHeading =
    Loc("LevelEditor.Outliner.Hierarchy", "Hierarchy");
// 동적 묶음 "Current Folder"다(46.6절 — 메뉴 맨 끝, UE Actor Editor Context).
inline constexpr StringView OutlinerCurrentFolderSection = "CurrentFolder";
inline constexpr TextLiteral OutlinerCurrentFolderHeading =
    Loc("LevelEditor.Outliner.CurrentFolder", "Current Folder");

// Outliner 문맥 메뉴 동적 묶음이다(OutlinerView::FillMenuSection이 채운다).
enum class OutlinerMenuSection : uint8 {
    // 고른 것이 있으면 Move To, 폴더만 골랐으면 Edit(Duplicate·Delete·Rename)다.
    Items,
    // Select Immediate Children·Edit·Visibility·Attach To·Detach(36장 36.3절 19 — 고른 레벨 Actor가
    // 있을 때만).
    ActorOptions,
    // Browse to Asset(s)·Edit(36장 36.3절 20 — 고른 Actor가 색인에 있는 에셋을 참조할 때만).
    ActorAsset,
    // Keep Simulation Changes(54.7절 — 도는 게임의 Actor를 골랐을 때만).
    ActorPreview,
    // World 줄 하나를 골랐으면 Browse to Asset·World Settings(41장 41.4절 5), 고른 것이 없거나
    // World 줄이면 Create Folder, 폴더 하나면 Create Sub Folder, 폴더만 골랐으면 Select(46.5절).
    World,
    // Make Current Folder(폴더 하나를 골랐을 때)·Clear Current Folder(46.6절).
    CurrentFolder
};

// LevelEditor 소유자로 `LevelEditor.Outliner.ContextMenu`를 등록한다(UE FActorBrowsingMode와
// FLevelEditorContextMenu의 차례): World(머리 "Hierarchy"), Items(머리 "Outliner"), ActorAsset(머리
// "Asset Options"), ActorOptions(머리 "Actor Options"), ActorPreview(머리 "Preview"),
// CurrentFolder(맨 끝). 모두 문맥 객체 OutlinerView를 찾아 FillMenuSection으로 채우는 동적
// 묶음이다(없으면 NotFound로 그 묶음만 빠진다). Duplicate·Delete·Rename은 Edit 하위 메뉴에 있다.
// lease는 소유자가 남은 동안 이 모듈 코드를 보존한다. 오류는 등록부의 것이다.
Result<MenuOwnerToken> RegisterOutlinerMenus(MenuRegistry& registry, ModuleLease lease) noexcept;

} // namespace rocks::editor
