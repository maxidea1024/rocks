#include "GraphRenameBox.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/Geometry.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

namespace rocks::editor {

GraphRenameKey ReadGraphRenameKey(const ui::KeyEvent& key, bool multiline,
                                  bool& swallowText) noexcept {
    // 글자는 키 누름 뒤에 따로 와서 새 초점으로 간다. 누른 채 이어지는 글자도 같다.
    if (key.input.type == input::InputEventType::Text && swallowText) {
        return GraphRenameKey::Swallow;
    }

    if (key.input.type == input::InputEventType::KeyUp ||
        (key.input.type == input::InputEventType::KeyDown && !key.input.repeat)) {
        swallowText = false;
    }

    if (key.input.type != input::InputEventType::KeyDown) {
        return GraphRenameKey::PassOn;
    }

    if (key.input.key == input::Key::Escape) {
        return GraphRenameKey::Cancel;
    }

    const bool enter =
        key.input.key == input::Key::Enter || key.input.key == input::Key::NumpadEnter;
    // Shift+Enter는 여러 줄 칸이 새 줄로 넣는다(UE ModiferKeyForNewLine).
    if (!enter || (multiline && key.chord.shift)) {
        return GraphRenameKey::PassOn;
    }

    // 누른 채 이어지는 Enter는 칸을 연 키다(메뉴에서 Enter로 골랐을 때).
    return key.input.repeat ? GraphRenameKey::Swallow : GraphRenameKey::Commit;
}

Result<void> ArrangeGraphRenameBox(ui::EditableTextBox& box, const ui::Geometry& canvas,
                                   const Box2<float>& title, float scale, bool overText) noexcept {
    ui::EditableText& editor = box.Editor();
    const Vec4 padding = editor.ContentPadding();
    const Vec2 panel = canvas.size;
    const float left = title.min.x - (overText ? padding.x * scale : 0.0f);
    Vec2 at{math::Clamp(left, 0.0f, math::Max(panel.x - GraphRenameMinWidth, 0.0f)), title.min.y};
    const float right = math::Min(title.max.x, panel.x);
    const float width = math::Max(right - at.x, GraphRenameMinWidth) / scale;
    const float titleHeight = (title.max.y - title.min.y) / scale;
    const float height =
        math::Max(titleHeight, editor.MeasureContentHeight(width) + padding.y + padding.w);
    if (overText) {
        at.y -= (height - titleHeight) * scale / 2.0f;
    }

    at.y = math::Clamp(at.y, 0.0f, math::Max(panel.y - height * scale, 0.0f));
    return box.ArrangeIfNeeded(canvas.MakeChild(
        {width, height}, ui::AffineTransform2D{scale, 0, 0, scale, at.x, at.y}, {}, {}));
}

} // namespace rocks::editor
