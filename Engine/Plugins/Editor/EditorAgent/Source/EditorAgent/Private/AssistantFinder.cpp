#include "AssistantFinder.h"

#include <Core/Move.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Element.h>
#include <UiCore/Geometry.h>
#include <UiFramework/Text/RichText/RichText.h>

namespace rocks::editor {

namespace {

bool HasSelection(const ui::RichText& text) noexcept {
    usize begin = 0;
    usize end = 0;
    text.GetSelection(begin, end);
    return begin != end;
}

} // namespace

AssistantFinder::AssistantFinder(Allocator& allocator) noexcept
    : allocator_(allocator), text_(allocator), matches_(allocator) {
}

AssistantFinder::~AssistantFinder() noexcept = default;

void AssistantFinder::SetText(StringView text) noexcept {
    if (text == text_.View()) {
        return;
    }

    Unpaint();
    ForgetCurrent();
    matches_.Clear();
    current_ = 0;
    if (!text_.TryAssign(text)) {
        text_.Clear();
    }
}

void AssistantFinder::Unpaint() noexcept {
    for (const Match& match : matches_) {
        // 지우기는 실패해도 다음에 칠할 때 바뀐다.
        static_cast<void>(match.text->SetHighlightRanges({}, {}));
    }
}

void AssistantFinder::ForgetCurrent() noexcept {
    if (current_ < matches_.Size()) {
        matches_[current_].text->ClearSelection();
    }
}

void AssistantFinder::FindIn(const SharedPtr<ui::RichText>& text) noexcept {
    const StringView plain = text->GetPlainText();
    Array<ui::TextByteRange> found(allocator_);
    usize at = plain.Find(text_.View());
    while (at != IndexNone) {
        const usize end = at + text_.ByteCount();
        if (!found.TryPushBack({at, end}) ||
            !matches_.TryPushBack({.text = text, .begin = at, .end = end})) {
            break;
        }

        at = plain.Find(text_.View(), StringComparison::IgnoreAsciiCase,
                        StringSearchDirection::FromStart, end);
    }

    if (!found.IsEmpty()) {
        static_cast<void>(text->SetHighlightRanges(
            found.View(), ui::ColorRef::FromTheme(ui::ThemeSlot::Highlight)));
    }
}

void AssistantFinder::Collect(ui::Element& element) noexcept {
    for (usize index = 0; index < element.ChildCount(); ++index) {
        const SharedPtr<ui::Element> child = element.ChildRefAt(index);
        if (!child || child->GetVisibility() == ui::Visibility::Collapsed) {
            continue;
        }

        if (child->IsA<ui::RichText>()) {
            FindIn(SharedPtr<ui::RichText>(child, static_cast<ui::RichText*>(child.Get())));
        } else {
            Collect(*child);
        }
    }
}

Optional<Box2<float>> AssistantFinder::BoundsOf(const Match& match) noexcept {
    const Optional<Box2<float>> local = match.text->RangeBounds(match.begin, match.end);
    if (!local) {
        return {};
    }

    const auto& render = match.text->GetGeometry().render;
    return Box2<float>(render.Apply(local->min), render.Apply(local->max));
}

void AssistantFinder::Update(ui::Element& root, float top) noexcept {
    Match kept;
    const bool had = current_ < matches_.Size();
    if (had) {
        kept = matches_[current_];
    }

    Unpaint();
    matches_.Clear();
    if (text_.IsEmpty()) {
        return;
    }

    Collect(root);
    current_ = matches_.IsEmpty() ? 0 : matches_.Size() - 1;
    bool isKept = false;
    for (usize index = 0; index < matches_.Size(); ++index) {
        const Match& match = matches_[index];
        if (had) {
            if (match.text == kept.text && match.begin == kept.begin) {
                current_ = index;
                isKept = true;
                break;
            }

            continue;
        }

        if (const Optional<Box2<float>> bounds = BoundsOf(match); bounds && bounds->max.y > top) {
            current_ = index;
            break;
        }
    }

    // 그대로 있으면 사용자가 그 뒤에 고른 글을 풀지 않는다.
    if (isKept && HasSelection(*kept.text)) {
        return;
    }

    if (had && !isKept) {
        kept.text->ClearSelection();
    }

    ShowCurrent();
}

bool AssistantFinder::Step(bool forward) noexcept {
    if (matches_.IsEmpty()) {
        return false;
    }

    ForgetCurrent();
    const usize count = matches_.Size();
    current_ = (current_ + (forward ? 1 : count - 1)) % count;
    ShowCurrent();
    return true;
}

void AssistantFinder::ShowCurrent() noexcept {
    if (current_ < matches_.Size()) {
        const Match& match = matches_[current_];
        // 고른 글이 되므로 Ctrl+C로 복사할 수 있다. 고를 수 없는 글이면 칠한 것만 보인다.
        static_cast<void>(match.text->Select(match.begin, match.end));
    }
}

Optional<ui::SearchResultInfo> AssistantFinder::Result() const noexcept {
    if (text_.IsEmpty()) {
        return {};
    }

    return ui::SearchResultInfo{.current =
                                    matches_.IsEmpty() ? 0 : static_cast<uint32>(current_ + 1),
                                .total = static_cast<uint32>(matches_.Size())};
}

Optional<Box2<float>> AssistantFinder::CurrentBounds() const noexcept {
    return current_ < matches_.Size() ? BoundsOf(matches_[current_]) : Optional<Box2<float>>{};
}

} // namespace rocks::editor
