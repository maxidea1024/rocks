#pragma once

#include <Localization/Loc.h>

// Asset Browser 여러 파일이 같이 쓰는 문구다(Docs/Design/RocksStrata 22.5절 ST8a4 7 — 원문 + 안정
// 키). 한 파일만 쓰는 문구는 그 파일에 둔다.
namespace rocks::editor {

inline constexpr TextLiteral AssetBrowserAllText = Loc("AssetBrowser.All", "All");
inline constexpr TextLiteral AssetBrowserGameRootText = Loc("AssetBrowser.Root.Game", "Content");
inline constexpr TextLiteral AssetBrowserEngineRootText = Loc("AssetBrowser.Root.Engine", "Engine");
inline constexpr TextLiteral AssetBrowserFolderTypeText = Loc("AssetBrowser.Type.Folder", "Folder");
// 형식 등록부로 풀지 못한 형식의 표시 이름이다(필터 정체성은 모델 UnknownAssetTypeName 그대로).
inline constexpr TextLiteral AssetBrowserUnknownTypeText =
    Loc("AssetBrowser.Type.Unknown", "Unknown");
// 바닥줄 항목 수다(UE SAssetView::GetAssetCountText 6020–6045행 — 보기와 에셋 선택기).
inline constexpr TextLiteral AssetBrowserFooterText =
    Loc("AssetBrowser.Footer", "{Count, plural, one {# item} other {# items}}");
inline constexpr TextLiteral AssetBrowserFooterSelectedText =
    Loc("AssetBrowser.Footer.Selected",
        "{Count, plural, one {# item} other {# items}} ({Selected} selected)");

} // namespace rocks::editor
