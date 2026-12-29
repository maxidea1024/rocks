#pragma once

#include <UiCore/VectorImageKey.h>

// 상태 기계 그래프의 노드에 그리는 그림이다(Docs/Design/AnimationGraph 25.2절 —
// Engine/Content/Editor/Icons/AnimationGraphEditor 아래 SVG).
namespace rocks::editor::icons {

inline constexpr ui::VectorImageKey AnimationState =
    ui::VectorImageKey::FromPath("AnimationGraphEditor/State");
inline constexpr ui::VectorImageKey AnimationStateJunction =
    ui::VectorImageKey::FromPath("AnimationGraphEditor/StateJunction");
inline constexpr ui::VectorImageKey AnimationStateAlias =
    ui::VectorImageKey::FromPath("AnimationGraphEditor/StateAlias");
inline constexpr ui::VectorImageKey AnimationStateEntry =
    ui::VectorImageKey::FromPath("AnimationGraphEditor/StateEntry");

// 전이의 화살표다. 진행 방향으로 돌아가므로 오른쪽을 본다.
inline constexpr ui::VectorImageKey AnimationTransition =
    ui::VectorImageKey::FromPath("AnimationGraphEditor/Transition");
inline constexpr ui::VectorImageKey AnimationTransitionInertial =
    ui::VectorImageKey::FromPath("AnimationGraphEditor/TransitionInertial");
// 화살표의 모서리에 붙는 작은 표시다. 돌아가지 않는다.
inline constexpr ui::VectorImageKey AnimationTransitionGraphBadge =
    ui::VectorImageKey::FromPath("AnimationGraphEditor/TransitionGraphBadge");
inline constexpr ui::VectorImageKey AnimationTransitionAutomaticBadge =
    ui::VectorImageKey::FromPath("AnimationGraphEditor/TransitionAutomaticBadge");

} // namespace rocks::editor::icons
