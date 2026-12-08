#pragma once

#include <Core/Text/StringView.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 에셋 형식 아이콘 하나다(Docs/Design/RocksStrata 22.5절 ST8a4 4): 대표 타입의 도구 이름 → 아이콘·
// 색. ST8d 종류별 동작 등록(UE AssetDefinition)이 생기기 전까지 AssetBrowser 안 표다.
struct AssetTypeIcon {
    StringView toolName;
    ui::VectorImageKey icon;
    ui::ThemeSlot tint;
};

// 폴더 아이콘이다(에디터 그림 Content/Editor/Icons/AssetBrowser — UE
// ContentBrowser.AssetTreeFolder).
inline constexpr ui::VectorImageKey AssetFolderIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/Folder");
inline constexpr ui::VectorImageKey AssetFolderOpenIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/FolderOpen");
inline constexpr ui::ThemeSlot AssetFolderTint = ui::ThemeSlot::AccentFolder;

// 표에 없는 형식(과 형식을 풀지 못한 에셋)의 일반 아이콘이다(엔진 UI 그림).
inline constexpr AssetTypeIcon UnknownAssetTypeIcon{
    {}, ui::VectorImageKey::FromPath("Common/File"), ui::ThemeSlot::Foreground};

// 도구 이름의 아이콘이다(대소문자를 가린다 — 도구 이름은 등록된 그대로). 없으면
// UnknownAssetTypeIcon이다.
const AssetTypeIcon& FindAssetTypeIcon(StringView toolName) noexcept;

} // namespace rocks::editor
