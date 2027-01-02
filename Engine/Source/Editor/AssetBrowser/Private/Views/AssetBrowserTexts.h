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
// 풀지 못한 형식의 까닭 글(MissingPluginText)의 주어다.
inline constexpr TextLiteral AssetBrowserUnknownTypeSubjectText =
    Loc("AssetBrowser.Type.UnknownSubject", "This asset");
// 바닥줄 항목 수다(UE SAssetView::GetAssetCountText 6020–6045행 — 보기와 에셋 선택기).
inline constexpr TextLiteral AssetBrowserFooterText =
    Loc("AssetBrowser.Footer", "{Count, plural, one {# item} other {# items}}");
inline constexpr TextLiteral AssetBrowserFooterSelectedText =
    Loc("AssetBrowser.Footer.Selected",
        "{Count, plural, one {# item} other {# items}} ({Selected} selected)");
// 설정 메뉴의 콘텐츠 보이기 항목이다(UE SContentBrowser — 찾아가기가 켠 설정 알림도 쓴다).
inline constexpr TextLiteral AssetBrowserShowEngineText =
    Loc("AssetBrowser.Settings.ShowEngineContent", "Engine Content");
inline constexpr TextLiteral AssetBrowserShowPluginText =
    Loc("AssetBrowser.Settings.ShowPluginContent", "Plugin Content");
// Add 메뉴와 폴더 메뉴가 같이 쓰는 항목 문구다(33.12절 4, 36장 STD182 — UE SContentBrowser·
// NewAssetOrClassContextMenu·PathContextMenu).
inline constexpr TextLiteral AssetBrowserImportToText =
    Loc("AssetBrowser.Menu.ImportTo", "Import to ''{Folder}''...");
inline constexpr TextLiteral AssetBrowserNewFolderText =
    Loc("AssetBrowser.Menu.NewFolder", "New Folder");
inline constexpr TextLiteral AssetBrowserNewFolderToolTipText =
    Loc("AssetBrowser.Menu.NewFolderToolTip", "Create a new folder in {Folder}.");
inline constexpr TextLiteral AssetBrowserNewFolderCannotText =
    Loc("AssetBrowser.Menu.NewFolderCannot", "Cannot create new folders in {Folder}.");
inline constexpr TextLiteral AssetBrowserCopyPathText =
    Loc("AssetBrowser.Menu.CopyPath", "Copy Path");
// 항목 메뉴와 폴더 메뉴의 파일 관리자 항목이다.
inline constexpr TextLiteral AssetBrowserShowInExplorerText =
    Loc("AssetBrowser.Menu.ShowInExplorer", "Show in Explorer");
// Add 메뉴 묶음 머리글이다(AssetBrowserMenus.cpp 등록과 폴더 메뉴 Add/Import 하위 메뉴).
inline constexpr TextLiteral AssetBrowserCreateBasicHeadingText =
    Loc("AssetBrowser.Menu.CreateBasicHeading", "Create Basic Asset");
inline constexpr TextLiteral AssetBrowserCreateAdvancedHeadingText =
    Loc("AssetBrowser.Menu.CreateAdvancedHeading", "Create Advanced Asset");

} // namespace rocks::editor
