#pragma once

#include <Localization/Loc.h>
#include <UiCore/KeyChord.h>

// Asset Browser 명령 셋 "Strata.AssetBrowser"의 문구와 기본 단축키다(Docs/Design/RocksStrata
// 33.14절 4 — UE FAssetManagerEditorCommands). 모듈이 셋을 정의하고 보기가 메뉴 항목에 같은 글을
// 쓴다.
namespace rocks::editor {

// 단축키 표 범주다.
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

} // namespace rocks::editor
