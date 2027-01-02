#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// Asset Browser 모듈 이름이다(호스트 기능 모듈 목록 — Docs/Design/RocksStrata 22장 STD46).
inline constexpr StringView AssetBrowserModuleName = "AssetBrowser";
// Asset Browser 패널 ID다(배치 저장·다른 패널의 PanelPlacement::relativeTo — 표시 이름과 분리).
inline constexpr StringView AssetBrowserPanelId = "AssetBrowser";
// Asset Browser 문맥 메뉴 이름이다(메뉴 등록부 — Docs/Design/RocksStrata 25장 STD82, UE
// ContentBrowser.AssetContextMenu·ContentBrowser.AddNewContextMenu). 항목(카드·행) 메뉴와 빈 자리
// 메뉴다. 다른 모듈이 이 이름에 묶음·항목을 더한다.
inline constexpr StringView AssetBrowserItemContextMenuName = "AssetBrowser.ItemContextMenu";
inline constexpr StringView AssetBrowserAreaContextMenuName = "AssetBrowser.AreaContextMenu";
// Add 단추 메뉴다(Docs/Design/RocksStrata 33.12절 4 — UE ContentBrowser.AddNewContextMenu). 빈
// 자리 메뉴가 이것을 부모로 물려받는다. 묶음은 Folder·GetContent·NewBasicAsset·NewAdvancedAsset
// 차례다.
inline constexpr StringView AssetBrowserAddNewContextMenuName = "AssetBrowser.AddNewContextMenu";
// 폴더 메뉴다(Docs/Design/RocksStrata 36장 STD182 — UE ContentBrowser.FolderContextMenu). 폴더
// 트리 행과 자산 보기의 폴더 카드(고른 것이 모두 폴더일 때)가 연다. 묶음은 AssetFolderNew·
// AssetFolderOptions("Folder Options")·AssetFolderBulk("Bulk Operations") 차례다.
inline constexpr StringView AssetBrowserFolderContextMenuName = "AssetBrowser.FolderContextMenu";
// 끌어 놓기 메뉴다(Docs/Design/RocksStrata 36장 STD189 — UE ContentBrowser.DragDropContextMenu).
// Asset Browser 항목을 폴더에 놓으면 그 자리에 연다. 묶음은 MoveCopy("Move/Copy to {Folder}" —
// Move Here·Copy Here) 하나다.
inline constexpr StringView AssetBrowserDragDropContextMenuName =
    "AssetBrowser.DragDropContextMenu";
// Reference Viewer 패널 ID다(Docs/Design/RocksStrata 33.14절 4).
inline constexpr StringView ReferenceViewerPanelId = "ReferenceViewer";

// Asset Browser 명령 셋 이름이다(33.14절 4 — UE FAssetManagerEditorCommands). AssetBrowser 모듈이
// 시작할 때 등록한다.
inline constexpr StringView AssetBrowserCommandSetName = "Strata.AssetBrowser";
// 명령 id 영역이다("STRAASBR" — 사용자 단축키 파일이 id로 가리키므로 바꾸지 않는다).
inline constexpr uint64 AssetBrowserCommandDomain = 0x5354524141534252ull;
// Reference Viewer...(Shift+Alt+R — UE ViewReferences)다.
inline constexpr Guid AssetBrowserReferenceViewerCommand{AssetBrowserCommandDomain, 1};
// Preview Assets(Space — UE FContentBrowserCommands::PreviewAssets)다.
inline constexpr Guid AssetBrowserPreviewAssetsCommand{AssetBrowserCommandDomain, 2};
// 고른 에셋이나 폴더를 연다(Enter, Ctrl+E — UE OpenAssetsOrFolders)다.
inline constexpr Guid AssetBrowserOpenCommand{AssetBrowserCommandDomain, 3};
// 지금 폴더에 새 폴더를 만든다(Ctrl+Shift+N — UE CreateNewFolder)다.
inline constexpr Guid AssetBrowserNewFolderCommand{AssetBrowserCommandDomain, 4};
// 위 폴더로 간다(Ctrl+Backspace — UE GoUpToParentFolder)다.
inline constexpr Guid AssetBrowserParentFolderCommand{AssetBrowserCommandDomain, 5};
// 고른 에셋을 저장한다(Ctrl+S — UE SaveSelectedAsset)다.
inline constexpr Guid AssetBrowserSaveCommand{AssetBrowserCommandDomain, 6};
// 고른 에셋이 든 폴더를 보인다(Ctrl+B — UE FindInContentBrowser)다.
inline constexpr Guid AssetBrowserShowInFolderCommand{AssetBrowserCommandDomain, 7};
// 고른 것의 경로를 복사한다(Ctrl+Shift+C — UE AssetViewCopyObjectPath)다.
inline constexpr Guid AssetBrowserCopyPathCommand{AssetBrowserCommandDomain, 8};

} // namespace rocks::editor
