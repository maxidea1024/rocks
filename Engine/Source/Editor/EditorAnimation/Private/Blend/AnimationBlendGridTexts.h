#pragma once

#include <Localization/Loc.h>

namespace rocks::editor {

class AnimationBlendGridSource;

// 화면에서 끌거나 숫자 칸으로 표본을 옮긴 편집의 이름이다.
inline constexpr TextLiteral AnimationBlendMoveSampleText =
    Loc("AnimationBlendEditor.Grid.MoveSample", "Move Sample",
        {.note = "Undo entry of the blend editor."});

// 축의 이름이다. 이름이 없으면 "Horizontal"이나 "Vertical"이다.
Text AnimationBlendAxisTitle(const AnimationBlendGridSource& source, uint32 axis) noexcept;

} // namespace rocks::editor
