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

// 종류가 등록되지 않은 형식(과 형식을 풀지 못한 에셋)의 일반 아이콘·색이다(엔진 UI 그림 —
// Docs/Design/RocksStrata 33장 STD147, 형식 그림은 AssetKindRegistry가 준다).
inline constexpr ui::VectorImageKey UnknownAssetTypeIcon =
    ui::VectorImageKey::FromPath("Common/File");
inline constexpr ui::ThemeSlot UnknownAssetTypeTint = ui::ThemeSlot::Foreground;

} // namespace rocks::editor
