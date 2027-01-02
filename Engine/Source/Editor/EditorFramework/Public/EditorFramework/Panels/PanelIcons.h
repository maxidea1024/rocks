#pragma once

#include <UiCore/VectorImageKey.h>

// 에디터 패널과 에셋 에디터 탭의 아이콘 키다(Docs/Design/RocksStrata 44.4.4절 7 — 그림은
// Engine/Content/Editor/Icons/Tabs의 SVG). PanelDesc::icon과 DockManager::SetTabIcon에 넘긴다.
namespace rocks::editor::panel_icons {

inline constexpr ui::VectorImageKey Viewport = ui::VectorImageKey::FromPath("Tabs/Viewport");
inline constexpr ui::VectorImageKey Outliner = ui::VectorImageKey::FromPath("Tabs/Outliner");
inline constexpr ui::VectorImageKey Details = ui::VectorImageKey::FromPath("Tabs/Details");
inline constexpr ui::VectorImageKey Graph = ui::VectorImageKey::FromPath("Tabs/Graph");
inline constexpr ui::VectorImageKey Debug = ui::VectorImageKey::FromPath("Tabs/Debug");
inline constexpr ui::VectorImageKey ElementTree = ui::VectorImageKey::FromPath("Tabs/ElementTree");
inline constexpr ui::VectorImageKey KeyboardShortcuts =
    ui::VectorImageKey::FromPath("Tabs/KeyboardShortcuts");
inline constexpr ui::VectorImageKey Members = ui::VectorImageKey::FromPath("Tabs/Members");
inline constexpr ui::VectorImageKey Parts = ui::VectorImageKey::FromPath("Tabs/Parts");
inline constexpr ui::VectorImageKey Parameters = ui::VectorImageKey::FromPath("Tabs/Parameters");
inline constexpr ui::VectorImageKey Overview = ui::VectorImageKey::FromPath("Tabs/Overview");
inline constexpr ui::VectorImageKey CustomPrimitiveData =
    ui::VectorImageKey::FromPath("Tabs/CustomPrimitiveData");
inline constexpr ui::VectorImageKey NamedReroutes =
    ui::VectorImageKey::FromPath("Tabs/NamedReroutes");
inline constexpr ui::VectorImageKey Palette = ui::VectorImageKey::FromPath("Tabs/Palette");
inline constexpr ui::VectorImageKey ReferenceViewer =
    ui::VectorImageKey::FromPath("Tabs/ReferenceViewer");
inline constexpr ui::VectorImageKey MessageLog = ui::VectorImageKey::FromPath("Tabs/MessageLog");
inline constexpr ui::VectorImageKey ShaderCode = ui::VectorImageKey::FromPath("Tabs/ShaderCode");
inline constexpr ui::VectorImageKey Stats = ui::VectorImageKey::FromPath("Tabs/Stats");
inline constexpr ui::VectorImageKey PlatformStats =
    ui::VectorImageKey::FromPath("Tabs/PlatformStats");
inline constexpr ui::VectorImageKey Clothing = ui::VectorImageKey::FromPath("Tabs/Clothing");
inline constexpr ui::VectorImageKey PreviewScene =
    ui::VectorImageKey::FromPath("Tabs/PreviewScene");
inline constexpr ui::VectorImageKey SkeletonTree =
    ui::VectorImageKey::FromPath("Tabs/SkeletonTree");
inline constexpr ui::VectorImageKey MorphTargets =
    ui::VectorImageKey::FromPath("Tabs/MorphTargets");
inline constexpr ui::VectorImageKey AnimCurves = ui::VectorImageKey::FromPath("Tabs/AnimCurves");
inline constexpr ui::VectorImageKey ConvexDecomposition =
    ui::VectorImageKey::FromPath("Tabs/ConvexDecomposition");
// 정적 메시 viewport의 소켓 그림과 같다.
inline constexpr ui::VectorImageKey SocketManager =
    ui::VectorImageKey::FromPath("MeshEditor/MeshSocket");
// 검색 칸의 돋보기와 같은 그림이다.
inline constexpr ui::VectorImageKey FindResults = ui::VectorImageKey::FromPath("Common/Search");
// SoundGraph 편집기 툴바의 Analyzers 단추와 같은 그림이다.
inline constexpr ui::VectorImageKey Analyzers =
    ui::VectorImageKey::FromPath("SoundGraphEditor/Analyzers");
// 주 툴바 Settings 메뉴의 그림을 함께 쓴다.
inline constexpr ui::VectorImageKey WorldSettings =
    ui::VectorImageKey::FromPath("Toolbar/WorldSettings");

} // namespace rocks::editor::panel_icons
