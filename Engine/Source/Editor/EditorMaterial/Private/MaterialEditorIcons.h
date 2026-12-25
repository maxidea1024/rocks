#pragma once

#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 머티리얼 편집기 툴바의 아이콘이다(Engine/Content/Editor/Icons/MaterialEditor).
inline constexpr ui::VectorImageKey MaterialEditorApplyIcon =
    ui::VectorImageKey::FromPath("MaterialEditor/Apply");
inline constexpr ui::VectorImageKey MaterialEditorHierarchyIcon =
    ui::VectorImageKey::FromPath("MaterialEditor/Hierarchy");
inline constexpr ui::VectorImageKey MaterialEditorLiveUpdateIcon =
    ui::VectorImageKey::FromPath("MaterialEditor/LiveUpdate");
inline constexpr ui::VectorImageKey MaterialEditorCleanGraphIcon =
    ui::VectorImageKey::FromPath("MaterialEditor/CleanGraph");
inline constexpr ui::VectorImageKey MaterialEditorPreviewStateIcon =
    ui::VectorImageKey::FromPath("MaterialEditor/PreviewState");
inline constexpr ui::VectorImageKey MaterialEditorHideUnrelatedIcon =
    ui::VectorImageKey::FromPath("MaterialEditor/HideUnrelated");
inline constexpr ui::VectorImageKey MaterialEditorShowInactiveIcon =
    ui::VectorImageKey::FromPath("MaterialEditor/ShowInactive");

} // namespace rocks::editor
