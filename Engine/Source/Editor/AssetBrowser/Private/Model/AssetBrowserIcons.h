#pragma once

#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 폴더 아이콘이다(에디터 그림 Content/Editor/Icons/AssetBrowser — UE
// ContentBrowser.AssetTreeFolder).
inline constexpr ui::VectorImageKey AssetFolderIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/Folder");
inline constexpr ui::VectorImageKey AssetFolderOpenIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/FolderOpen");
inline constexpr ui::ThemeSlot AssetFolderTint = ui::ThemeSlot::AccentFolder;

// 문맥 메뉴 아이콘이다(UE GenericCommands.Rename·Icons.Duplicate·Icons.OpenSourceLocation·
// Icons.OpenInExternalEditor·Icons.Reimport·ContentBrowser.NewFolderIcon 자리).
inline constexpr ui::VectorImageKey AssetRenameIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/Rename");
inline constexpr ui::VectorImageKey AssetDuplicateIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/Duplicate");
inline constexpr ui::VectorImageKey AssetShowOnDiskIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/ShowOnDisk");
inline constexpr ui::VectorImageKey AssetOpenExternalIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/OpenExternal");
inline constexpr ui::VectorImageKey AssetReimportIcon =
    ui::VectorImageKey::FromPath("MeshEditor/Reimport");
inline constexpr ui::VectorImageKey AssetImportIcon = ui::VectorImageKey::FromPath("Common/Import");
inline constexpr ui::VectorImageKey AssetNewFolderIcon =
    ui::VectorImageKey::FromPath("Outliner/CreateFolder");

// 종류가 등록되지 않은 형식(과 형식을 풀지 못한 에셋)의 일반 아이콘·색이다(엔진 UI 그림 —
// Docs/Design/RocksStrata 33장 STD147, 형식 그림은 AssetKindRegistry가 준다).
inline constexpr ui::VectorImageKey UnknownAssetTypeIcon =
    ui::VectorImageKey::FromPath("Common/File");
inline constexpr ui::ThemeSlot UnknownAssetTypeTint = ui::ThemeSlot::Foreground;

} // namespace rocks::editor
