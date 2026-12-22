#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 고정 노출 EV100의 범위와 기본값이다(UE SEditorViewport::BuildFixedEV100Menu −10–20,
// FExposureSettings::FixedEV100 1).
inline constexpr float EditorViewportMinFixedEv100 = -10.0f;
inline constexpr float EditorViewportMaxFixedEv100 = 20.0f;
inline constexpr float EditorViewportDefaultFixedEv100 = 1.0f;

// 편집 viewport의 노출 덮어쓰기다(Docs/Design/Renderer 51.4.6절 PP1f5 — UE FExposureSettings).
// fixed가 거짓이면 게임 설정(자동 노출과 후처리 값)을 따르고, 참이면 노출을 ev100에 고정한다(노출 =
// 1 ÷ (1.2 × 2^ev100), 보정·커브 없음). 편집 view에만 쓴다 — Tryout 게임 view는 늘 게임 설정이다.
//
// 사용 예:
//   (void)viewport.SetExposure({.fixed = true, .ev100 = 8.0f});
struct EditorViewportExposure {
    bool fixed = false;
    float ev100 = EditorViewportDefaultFixedEv100;

    friend bool operator==(const EditorViewportExposure&,
                           const EditorViewportExposure&) noexcept = default;
};

} // namespace rocks::editor
