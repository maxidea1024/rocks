#pragma once

#include <Localization/Loc.h>

// Reference Viewer 문구다(Docs/Design/RocksStrata 33.14절 4 — 현지화 원문 + 안정 키, UE
// AssetManagerEditor 문구).
namespace rocks::editor {

inline constexpr TextLiteral ReferenceViewerNameText =
    Loc("ReferenceViewer.Panel.Name", "Reference Viewer");
inline constexpr TextLiteral ReferenceViewerReferencersText =
    Loc("ReferenceViewer.Referencers", "Referencers");
inline constexpr TextLiteral ReferenceViewerDependenciesText =
    Loc("ReferenceViewer.Dependencies", "Dependencies");
inline constexpr TextLiteral ReferenceViewerFiltersText = Loc("ReferenceViewer.Filters", "Filters");
inline constexpr TextLiteral ReferenceViewerShowHardText =
    Loc("ReferenceViewer.ShowHard", "Show Hard References");
inline constexpr TextLiteral ReferenceViewerShowSoftText =
    Loc("ReferenceViewer.ShowSoft", "Show Soft References");
inline constexpr TextLiteral ReferenceViewerShowEditorOnlyText =
    Loc("ReferenceViewer.ShowEditorOnly", "Show Editor Only References");
inline constexpr TextLiteral ReferenceViewerShowBuildText =
    Loc("ReferenceViewer.ShowBuild", "Show Build References");
inline constexpr TextLiteral ReferenceViewerShowImportOwnerText =
    Loc("ReferenceViewer.ShowImportOwner", "Show Import Owner References");
inline constexpr TextLiteral ReferenceViewerKindHardText = Loc("ReferenceViewer.Kind.Hard", "Hard");
inline constexpr TextLiteral ReferenceViewerKindSoftText = Loc("ReferenceViewer.Kind.Soft", "Soft");
inline constexpr TextLiteral ReferenceViewerKindEditorOnlyText =
    Loc("ReferenceViewer.Kind.EditorOnly", "Editor Only");
inline constexpr TextLiteral ReferenceViewerKindBuildText =
    Loc("ReferenceViewer.Kind.Build", "Build");
inline constexpr TextLiteral ReferenceViewerKindImportOwnerText =
    Loc("ReferenceViewer.Kind.ImportOwner", "Import Owner");
// 이음 종류 둘을 잇는 글이다(여럿이면 앞에서부터 접는다 — 언어마다 구분 글이 다르다).
inline constexpr TextLiteral ReferenceViewerKindJoinText =
    Loc("ReferenceViewer.Kind.Join", "{Left}, {Right}");
inline constexpr TextLiteral ReferenceViewerMissingText =
    Loc("ReferenceViewer.Missing", "Missing: {Id}");
inline constexpr TextLiteral ReferenceViewerMoreText = Loc("ReferenceViewer.More", "{Count} more");
inline constexpr TextLiteral ReferenceViewerRootCountText =
    Loc("ReferenceViewer.RootCount", "{Count} assets");
inline constexpr TextLiteral ReferenceViewerEmptyText =
    Loc("ReferenceViewer.Empty", "Select assets and choose Reference Viewer...");
inline constexpr TextLiteral ReferenceViewerEditText = Loc("ReferenceViewer.Menu.Edit", "Edit...");
inline constexpr TextLiteral ReferenceViewerBrowseText =
    Loc("ReferenceViewer.Menu.BrowseToAsset", "Browse to Asset");
inline constexpr TextLiteral ReferenceViewerMakeRootText =
    Loc("ReferenceViewer.Menu.MakeRoot", "Make Root");
inline constexpr TextLiteral ReferenceViewerMakeRootToolTipText =
    Loc("ReferenceViewer.Menu.MakeRoot.ToolTip",
        "Shows the referencers and dependencies of this asset instead");

} // namespace rocks::editor
