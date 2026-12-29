#pragma once

#include <Localization/Loc.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 지켜보는 노드의 눈이다(Docs/Design/AnimationGraph 28.4, 28.5절). 노드의 표시와 Pose Watch 탭의
// 줄이 같은 그림과 글을 쓴다.
inline constexpr TextLiteral AnimationGraphPoseWatchEyeToolTip =
    Loc("AnimationGraphEditor.PoseWatch.ToggleVisibleToolTip", "Click to toggle visibility");

constexpr ui::VectorImageKey AnimationGraphPoseWatchEyeImage(bool isVisible) noexcept {
    return isVisible ? ui::VectorImageKey::FromPath("Common/Visible")
                     : ui::VectorImageKey::FromPath("Common/Hidden");
}

} // namespace rocks::editor
