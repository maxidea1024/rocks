#include "AssistantInput.h"

#include "AssistantStyle.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <TextLayout/TextLayoutModel.h>
#include <UiCore/Geometry.h>
#include <UiCore/Styles/EditableTextStyle.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr bool WrapsToWidth = true;
constexpr usize MaxMentionBytes = 80;
// 이 칸의 힌트는 무엇을 하는 곳인지 알리는 하나뿐인 글이라 보통(0.35)보다 또렷하다.
constexpr float HintOpacity = 0.6f;

// UTF-16 자리를 바이트 자리로 바꾼다.
usize ByteOffsetOf(StringView text, uint32 units) noexcept {
    uint32 passed = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        const uint8 byte = static_cast<uint8>(text.Data()[index]);
        const bool starts = (byte & 0xC0) != 0x80;
        if (starts && passed >= units) {
            return index;
        }

        // 네 바이트 글자는 UTF-16에서 두 자리다.
        passed += starts ? (byte >= 0xF0 ? 2 : 1) : 0;
    }

    return text.ByteCount();
}

bool IsBlank(char letter) noexcept {
    return letter == ' ' || letter == '\n' || letter == '\t' || letter == '\r';
}

} // namespace

AssistantInput::AssistantInput(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

AssistantInput::~AssistantInput() noexcept = default;

Result<void> AssistantInput::Build(AssistantParts& parts) noexcept {
    box_ = parts.Make<ui::EditableTextBox>(parts.Shaper(), parts.GetPlatform(),
                                           /*multiline*/ true);
    if (!box_ || !parts.Check(box_->Initialize({}, AssistantStyle::Body()))) {
        return parts.Take();
    }

    ui::EditableTextBoxStyle style = box_->GetStyle();
    style.normal = ui::StyleBrush::None();
    style.hovered = style.normal;
    style.focused = style.normal;
    style.readOnly = style.normal;
    style.padding = {};
    style.text.hintOpacity = HintOpacity;
    parts.Check(box_->SetStyle(style));
    // Esc는 창이 멈추기에 쓴다.
    Editor().SetRevertTextOnEscape(false);
    parts.Check(
        Editor().Label().SetLayoutOptions(0, rocks::text::TextAlignment::Left, WrapsToWidth));
    parts.Check(TryAddChild(box_));
    return parts.Take();
}

ui::EditableText& AssistantInput::Editor() const noexcept {
    return box_->Editor();
}

StringView AssistantInput::Text() const noexcept {
    return Editor().GetText();
}

Result<void> AssistantInput::SetText(StringView text) noexcept {
    auto set = Editor().SetText(text);
    if (set) {
        Editor().MoveCaret(text.ByteCount(), false);
        InvalidateLayout();
    }

    return set;
}

Result<void> AssistantInput::Replace(usize begin, usize end, StringView text) noexcept {
    const StringView old = Text();
    StringBuilder<512> next(allocator_);
    next.Append(old.SliceBytes(0, begin)).Append(text);
    next.Append(old.SliceBytes(end, old.ByteCount() - end));
    auto written = next.Status();
    if (written) {
        written = Editor().SetText(next.View());
    }

    if (written) {
        Editor().MoveCaret(begin + text.ByteCount(), false);
        InvalidateLayout();
    }

    return written;
}

AssistantInput::Word AssistantInput::MentionWord() const noexcept {
    uint32 begin = 0;
    uint32 length = 0;
    Editor().GetSelection(begin, length);
    if (length != 0 || Editor().IsComposing()) {
        return {};
    }

    const StringView text = Text();
    const usize caret = ByteOffsetOf(text, begin);
    for (usize index = caret; index > 0 && caret - index < MaxMentionBytes; --index) {
        const char letter = text.Data()[index - 1];
        if (letter == '@') {
            const bool alone = index == 1 || IsBlank(text.Data()[index - 2]);
            return {.begin = index - 1, .end = caret, .found = alone};
        }

        if (IsBlank(letter)) {
            break;
        }
    }

    return {};
}

void AssistantInput::SetMaxLines(usize lines) noexcept {
    if (maxLines_ != lines) {
        maxLines_ = lines;
        InvalidateLayout();
    }
}

float AssistantInput::LineHeight() const noexcept {
    return box_ ? Editor().Label().LineStride() : 0;
}

float AssistantInput::HeightFor(float width) const noexcept {
    const float line = Editor().Label().LineStride();
    const float most = line * static_cast<float>(maxLines_);
    float text = 0;
    if (Text().IsEmpty()) {
        // 힌트의 높이다. 좁은 창에서는 힌트도 줄을 바꾼다.
        text = math::Max(line, Editor().GetDesiredSize().y);
    } else if (Editor().GetGeometry().size.x == width) {
        text = Editor().MeasureContentHeight(width);
    } else {
        // 넘친 글은 막대만큼 좁은 폭에 놓여 있다. 놓인 줄은 그대로 두고 잰다. 여기서 줄을 다시
        // 나누면 놓을 때 또 나눠야 해서 배치가 끝나지 않는다.
        text = Editor().Label().MeasureText(math::Max(1.0f, width)).y;
    }

    return math::Ceil(math::Clamp(text, line, math::Max(line, most)));
}

Vec2 AssistantInput::ComputeDesiredSize(float) const noexcept {
    return {0, arrangedHeight_ > 0 ? arrangedHeight_ : (box_ ? box_->GetDesiredSize().y : 0.0f)};
}

Vec2 AssistantInput::MeasureForWidth(float width) noexcept {
    measuredHeight_ = box_ ? HeightFor(width) : 0;
    return {width, measuredHeight_};
}

Result<void> AssistantInput::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!box_) {
        return Result<void>::Success();
    }

    if (const float height = HeightFor(geometry.size.x); height != arrangedHeight_) {
        arrangedHeight_ = height;
        InvalidateLayout();
    }

    return box_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
}

SharedPtr<ui::Element> AssistantInput::FocusDelegate() const noexcept {
    return box_ ? box_->FocusDelegate() : SharedPtr<ui::Element>();
}

} // namespace rocks::editor
