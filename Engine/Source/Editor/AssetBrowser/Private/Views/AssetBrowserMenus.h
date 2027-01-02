#pragma once

#include <EditorFramework/Menus/MenuRegistry.h>

namespace rocks::editor {

// Asset Browser 문맥 메뉴 묶음 이름이다(Docs/Design/RocksStrata 25장 STD82·25.5절 7 — 다른 모듈의
// 자리 대상).
inline constexpr StringView AssetBrowserEditSection = "AssetEdit";
inline constexpr StringView AssetBrowserReimportSection = "AssetReimport";
inline constexpr StringView AssetBrowserExploreSection = "AssetExplore";
inline constexpr StringView AssetBrowserReferencesSection = "AssetReferences";
// Add 메뉴 묶음 이름이다(33.12절 4 — UE ContentBrowserNewFolder·ContentBrowserGetContent·
// ContentBrowserNewBasicAsset·ContentBrowserNewAdvancedAsset 차례).
inline constexpr StringView AssetBrowserNewFolderSection = "Folder";
inline constexpr StringView AssetBrowserGetContentSection = "GetContent";
inline constexpr StringView AssetBrowserNewBasicAssetSection = "NewBasicAsset";
inline constexpr StringView AssetBrowserNewAdvancedAssetSection = "NewAdvancedAsset";
// 폴더 메뉴 묶음 이름이다(36장 STD182 — UE 이름 없는 맨 위 묶음·PathViewFolderOptions·
// PathContextBulkOperations 차례).
inline constexpr StringView AssetBrowserFolderNewSection = "AssetFolderNew";
inline constexpr StringView AssetBrowserFolderOptionsSection = "AssetFolderOptions";
inline constexpr StringView AssetBrowserFolderBulkSection = "AssetFolderBulk";
// 끌어 놓기 메뉴 묶음 이름이다(36장 STD189 — UE MoveCopy).
inline constexpr StringView AssetBrowserMoveCopySection = "MoveCopy";

// Asset Browser 문맥 메뉴 묶음이다(AssetBrowserView::FillMenuSection이 채운다).
enum class AssetBrowserMenuSection : uint8 {
    // 항목 메뉴 "Common": Edit·Rename·Duplicate·Save·Delete.
    Edit,
    // 항목 메뉴 "Imported Asset": Reimport·Reimport With New File·원본 보기와 열기.
    Reimport,
    // 항목 메뉴 "Explore": Show in Folder View·Show in Explorer.
    Explore,
    // 항목 메뉴 "References": 참조·경로·파일 경로 복사, Reference Viewer.
    References,
    // Add 메뉴: New Folder(지금 폴더 안).
    NewFolder,
    // Add 메뉴: Import to.
    GetContent,
    // Add 메뉴: Basic 범주 새 에셋(만드는 함수가 있는 종류 — 33.12절 5).
    NewBasicAsset,
    // Add 메뉴: Basic 밖 범주 새 에셋(범주 하위 메뉴 — 없으면 비어 머리글도 보이지 않는다).
    NewAdvancedAsset,
    // 폴더 메뉴: New Folder(대상 폴더 안).
    FolderNew,
    // 폴더 메뉴: Add/Import Content·Show in Explorer·Copy Path·Rename.
    FolderOptions,
    // 폴더 메뉴: Reference Viewer(폴더 삭제·Save All은 PA1c).
    FolderBulk,
    // 끌어 놓기 메뉴: 머리 "Move/Copy to {Folder}"·Move Here·Copy Here(36장 STD189).
    MoveCopy
};

// AssetBrowser 소유자로 `AssetBrowser.ItemContextMenu`·`AssetBrowser.AddNewContextMenu`·
// `AssetBrowser.AreaContextMenu`(부모 AddNew — 빈 자리 메뉴는 Add 메뉴와 같다)·
// `AssetBrowser.FolderContextMenu`·`AssetBrowser.DragDropContextMenu`와 묶음마다 동적 묶음을
// 등록한다(문맥 객체 AssetBrowserView를 찾아 FillMenuSection — 없으면 NotFound로 그 묶음만
// 빠진다). lease는 소유자가 남은 동안 이 모듈 코드를 보존한다. 오류는 등록부의 것이다.
Result<MenuOwnerToken> RegisterAssetBrowserMenus(MenuRegistry& registry,
                                                 ModuleLease lease) noexcept;

} // namespace rocks::editor
