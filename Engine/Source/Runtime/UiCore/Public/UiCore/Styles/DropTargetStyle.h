#pragma once

#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

// 드롭 대상 표시 스타일 기본값이다(Docs/Design/UiToolkit 36.10절 — UE SDropTarget ValidColor
// AccentBlue·InvalidColor Error, SDropTarget.h 42–43행). 채움은 테마 색의 반투명이고 외곽선은 같은
// 색이다.
inline constexpr float DropTargetCornerRadius = 4.0f;
inline constexpr float DropCandidateFillOpacity = 0.08f;
inline constexpr float DropActiveFillOpacity = 0.22f;
inline constexpr float DropRejectedFillOpacity = 0.16f;
inline constexpr float DropCandidateOutline = 1.0f;
inline constexpr float DropActiveOutline = 2.0f;
inline constexpr float DropRejectedOutline = 2.0f;

// 드롭 대상의 후보·활성·거부 표시 brush다(앱 스타일 키 "DropTarget"). 멤버 기본값이 곧 기본
// 스타일이다(DefaultDropTargetStyle과 같다).
struct ROCKS_UICORE_API DropTargetStyle {
    DropTargetStyle() noexcept;

    StyleBrush candidate;
    StyleBrush active;
    StyleBrush rejected;
    bool operator==(const DropTargetStyle&) const noexcept = default;
};

} // namespace rocks::ui
