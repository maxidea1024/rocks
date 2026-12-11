#pragma once

// 자산 보기 칸 수치다(Docs/Design/RocksStrata 22.5절 ST8a4 1 — 견본과 같다, UE SAssetView 기본
// 타일). Asset Browser 보기와 에셋 선택기가 같이 쓴다.
namespace rocks::editor {

inline constexpr float AssetBrowserTileWidth = 122.0f;
inline constexpr float AssetBrowserTileHeight = 164.0f;
inline constexpr float AssetBrowserListRowHeight = 22.0f;

} // namespace rocks::editor
