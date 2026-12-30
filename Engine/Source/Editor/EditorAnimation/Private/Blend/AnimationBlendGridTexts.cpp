#include "AnimationBlendGridTexts.h"

#include "AnimationBlendGridSource.h"

namespace rocks::editor {

namespace animation_blend_grid_texts {

constexpr TextLiteral HorizontalText =
    Loc("AnimationBlendEditor.Grid.Horizontal", "Horizontal",
        {.note = "Name of the first blend axis when it has no name."});
constexpr TextLiteral VerticalText =
    Loc("AnimationBlendEditor.Grid.Vertical", "Vertical",
        {.note = "Name of the second blend axis when it has no name."});

} // namespace animation_blend_grid_texts

Text AnimationBlendAxisTitle(const AnimationBlendGridSource& source, uint32 axis) noexcept {
    using namespace animation_blend_grid_texts;
    Text name = source.AxisName(axis);
    return name.IsEmpty() ? Text(axis == 0 ? HorizontalText : VerticalText) : Move(name);
}

} // namespace rocks::editor
