#pragma once

#include <EditorFramework/Menus/MenuRegistry.h>

namespace rocks::editor {

// Asset Browser 문맥 메뉴 묶음 이름이다(Docs/Design/RocksStrata 25장 STD82·25.5절 7 — 다른 모듈의
// 자리 대상).
inline constexpr StringView AssetBrowserFolderSection = "AssetFolder";
inline constexpr StringView AssetBrowserEditSection = "AssetEdit";
inline constexpr StringView AssetBrowserReimportSection = "AssetReimport";
inline constexpr StringView AssetBrowserExploreSection = "AssetExplore";
inline constexpr StringView AssetBrowserHistorySection = "AssetHistory";
// Add 메뉴 묶음 이름이다(33.12절 4 — UE ContentBrowserNewFolder·ContentBrowserGetContent·
// ContentBrowserNewBasicAsset·ContentBrowserNewAdvancedAsset 차례).
inline constexpr StringView AssetBrowserNewFolderSection = "Folder";
inline constexpr StringView AssetBrowserGetContentSection = "GetContent";
inline constexpr StringView AssetBrowserNewBasicAssetSection = "NewBasicAsset";
inline constexpr StringView AssetBrowserNewAdvancedAssetSection = "NewAdvancedAsset";

// Asset Browser 문맥 메뉴 묶음이다(AssetBrowserView::FillMenuSection이 채운다).
enum class AssetBrowserMenuSection : uint8 {
    // 항목 메뉴: 폴더 카드면 New Folder·New Level(그 폴더 안).
    Folder,
    // 항목 메뉴: Rename·Duplicate·Delete.
    Edit,
    // 항목 메뉴: Reimport·Reimport with New File.
    Reimport,
    // 항목 메뉴: Show in Folder·Copy Path.
    Explore,
    // 빈 자리 메뉴: Undo·Redo(기록 이름).
    History,
    // Add 메뉴: New Folder(지금 폴더 안).
    NewFolder,
    // Add 메뉴: Import to.
    GetContent,
    // Add 메뉴: Basic 범주 새 에셋(ST8d4c까지는 New Level).
    NewBasicAsset,
    // Add 메뉴: Basic 밖 범주 새 에셋(ST8d4c — 그때까지 비어 머리글도 보이지 않는다).
    NewAdvancedAsset
};

// AssetBrowser 소유자로 `AssetBrowser.ItemContextMenu`·`AssetBrowser.AddNewContextMenu`·
// `AssetBrowser.AreaContextMenu`(부모 AddNew — 그 묶음 뒤에 History)와 묶음마다 동적 묶음을
// 등록한다(문맥 객체 AssetBrowserView를 찾아 FillMenuSection — 없으면 NotFound로 그 묶음만
// 빠진다). lease는 소유자가 남은 동안 이 모듈 코드를 보존한다. 오류는 등록부의 것이다.
Result<MenuOwnerToken> RegisterAssetBrowserMenus(MenuRegistry& registry,
                                                 ModuleLease lease) noexcept;

} // namespace rocks::editor
