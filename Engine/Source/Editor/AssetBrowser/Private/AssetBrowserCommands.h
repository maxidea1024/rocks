#pragma once

#include <Localization/Loc.h>
#include <UiCore/KeyChord.h>

// Asset Browser 명령 셋 "Strata.AssetBrowser"의 문구와 기본 단축키다(Docs/Design/RocksStrata
// 33.14절 4 — UE FAssetManagerEditorCommands). 모듈이 셋을 정의하고 보기가 메뉴 항목에 같은 글을
// 쓴다.
namespace rocks::editor {

// 단축키 테이블 범주다.
inline constexpr TextLiteral AssetBrowserCommandsCategoryText =
    Loc("AssetBrowser.Commands.Category", "Asset Browser");
// Reference Viewer...다(UE ViewReferences — AssetManagerEditorCommands.cpp 23행).
inline constexpr TextLiteral AssetBrowserReferenceViewerCommandText =
    Loc("AssetBrowser.Commands.ReferenceViewer", "Reference Viewer...");
inline constexpr TextLiteral AssetBrowserReferenceViewerToolTipText =
    Loc("AssetBrowser.Commands.ReferenceViewerToolTip",
        "Launches the reference viewer showing the selected assets' references");
// Shift+Alt+R이다(UE 기본값과 같다).
inline constexpr ui::KeyChord AssetBrowserReferenceViewerChord{
    .key = input::Key::R, .shift = true, .alt = true};
// Preview Assets다(UE ContentBrowserCommands.cpp 19행).
inline constexpr TextLiteral AssetBrowserPreviewAssetsCommandText =
    Loc("AssetBrowser.Commands.PreviewAssets", "Preview Assets");
inline constexpr TextLiteral AssetBrowserPreviewAssetsToolTipText =
    Loc("AssetBrowser.Commands.PreviewAssetsToolTip",
        "Loads the selected assets and previews them if possible");
inline constexpr ui::KeyChord AssetBrowserPreviewAssetsChord{.key = input::Key::Space};
// 아래 여섯은 UE FContentBrowserCommands(18–30행)와 글로벌 FindInContentBrowser의 이름과 키다.
inline constexpr TextLiteral AssetBrowserOpenCommandText =
    Loc("AssetBrowser.Commands.Open", "Open Assets or Folders");
inline constexpr TextLiteral AssetBrowserOpenCommandToolTipText =
    Loc("AssetBrowser.Commands.OpenToolTip",
        "Opens the selected assets or folders, depending on the selection");
inline constexpr TextLiteral AssetBrowserNewFolderCommandText =
    Loc("AssetBrowser.Commands.NewFolder", "Create New Folder");
inline constexpr TextLiteral AssetBrowserNewFolderCommandToolTipText =
    Loc("AssetBrowser.Commands.NewFolderToolTip", "Creates new folder in selected path");
inline constexpr TextLiteral AssetBrowserParentFolderCommandText =
    Loc("AssetBrowser.Commands.ParentFolder", "Go Up to Parent Folder");
inline constexpr TextLiteral AssetBrowserParentFolderCommandToolTipText =
    Loc("AssetBrowser.Commands.ParentFolderToolTip",
        "Opens the folder that contains the currently open one");
inline constexpr TextLiteral AssetBrowserSaveCommandText =
    Loc("AssetBrowser.Commands.Save", "Save Selected Item");
inline constexpr TextLiteral AssetBrowserSaveCommandToolTipText =
    Loc("AssetBrowser.Commands.SaveToolTip", "Save the selected item");
inline constexpr TextLiteral AssetBrowserShowInFolderCommandText =
    Loc("AssetBrowser.Commands.ShowInFolder", "Show in Folder View");
inline constexpr TextLiteral AssetBrowserShowInFolderCommandToolTipText =
    Loc("AssetBrowser.Commands.ShowInFolderToolTip",
        "Selects the folder that contains this asset in the Asset Browser sources panel.");
inline constexpr TextLiteral AssetBrowserCopyPathCommandText =
    Loc("AssetBrowser.Commands.CopyPath", "Copy Selected Path");
inline constexpr TextLiteral AssetBrowserCopyPathCommandToolTipText =
    Loc("AssetBrowser.Commands.CopyPathToolTip", "Copy the paths of the selected items");

} // namespace rocks::editor
