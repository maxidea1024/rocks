#include "AssistantFinder.h"

#include <Core/Move.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Geometry.h>
#include <UiFramework/Text/RichText/RichText.h>

namespace rocks::editor {

namespace {

// 글 안에 놓인 칩이나 아이콘의 자리다(U+FFFC).
constexpr StringView ObjectMark = "\xEF\xBF\xBC";

// 찾은 곳의 바탕은 어둡게 둔다. 지금 보는 하나는 고른 글의 밝은 바탕이 겹쳐 눈에 띈다.
constexpr float FoundBrightness = 0.4f;

ui::ColorRef FoundColor() noexcept {
    const auto color =
        ui::ColorRef::FromThemeScaled(ui::ThemeSlot::Highlight, 1.0f, FoundBrightness);
    return color ? color.Value() : ui::ColorRef::FromTheme(ui::ThemeSlot::Highlight);
}

// from부터 처음 나오는 자리다. 끝을 넘은 from은 없음이다: StringView::Find는 그런 시작 위치를
// 마지막 글자로 되돌리므로, 글이 찾는 한 글자로 끝나면 같은 자리를 끝없이 돌려준다.
usize FindNext(StringView text, StringView wanted, usize from) noexcept {
    return from < text.ByteCount() ? text.Find(wanted, StringComparison::IgnoreAsciiCase,
                                               StringSearchDirection::FromStart, from)
                                   : IndexNone;
}

// 대화의 글과 화면의 글을 앞에서부터 나란히 걸으며 자리를 옮긴다. 둘은 칩과 아이콘의 자리에서만
// 다르다: 대화의 글에는 그 이름이 있고 화면의 글에는 ObjectMark가 있다. 자리를 커지는 순서로
// 물어야 한다.
class ShownPlace final {
public:
    explicit ShownPlace(const AssistantSaid::Part& part) noexcept
        : rich_(*part.shown), shown_(rich_.GetPlainText()), same_(part.text == shown_) {
    }

    // at은 대화의 글의 자리다. 칩 안이면 ends에 따라 칩의 끝이나 처음이다.
    usize Of(usize at, bool ends) noexcept {
        while (!same_) {
            const usize mark = shown_.Find(ObjectMark, StringComparison::CaseSensitive,
                                           StringSearchDirection::FromStart, from_);
            const usize literal = (mark == IndexNone ? shown_.ByteCount() : mark) - from_;
            if (at < textFrom_ + literal || (at == textFrom_ + literal && ends) ||
                mark == IndexNone) {
                break;
            }

            // 글에 처음부터 있던 U+FFFC는 칩이 아니라 두 글에 똑같이 있다.
            const usize name = rich_.ObjectAlternateAt(mark).ValueOr(ObjectMark).ByteCount();
            const usize after = mark + ObjectMark.ByteCount();
            const usize resumed = textFrom_ + literal + name;
            if (at < resumed || (at == resumed && ends)) {
                return ends ? after : mark;
            }

            from_ = after;
            textFrom_ = resumed;
        }

        const usize place = from_ + (at > textFrom_ ? at - textFrom_ : 0);
        return place < shown_.ByteCount() ? place : shown_.ByteCount();
    }

private:
    const ui::RichText& rich_;
    StringView shown_;
    bool same_;
    // 맞춘 데까지다. 여기서부터 다음 ObjectMark까지는 두 글이 같다.
    usize textFrom_ = 0;
    usize from_ = 0;
};

// 화면의 글의 구간이 놓인 창 좌표다. 보이지 않으면 비어 있다.
Optional<Box2<float>> BoundsOf(const ui::RichText& shown, usize begin, usize end) noexcept {
    const Optional<Box2<float>> local = shown.RangeBounds(begin, end);
    if (!local) {
        return {};
    }

    const ui::AffineTransform2D& render = shown.GetGeometry().render;
    return Box2<float>(render.Apply(local->min), render.Apply(local->max));
}

} // namespace

AssistantFinder::AssistantFinder(Allocator& allocator) noexcept
    : allocator_(allocator), document_(allocator), text_(allocator), said_(allocator) {
}

AssistantFinder::~AssistantFinder() noexcept = default;

void AssistantFinder::SetText(StringView text) noexcept {
    if (text == text_.View()) {
        return;
    }

    Unselect();
    pick_.Reset();
    recounts_ = true;
    if (!text_.TryAssign(text)) {
        text_.Clear();
    }

    if (text_.IsEmpty()) {
        said_.Clear();
    }
}

void AssistantFinder::Unselect() noexcept {
    if (const SharedPtr<ui::RichText> selected = selected_.Lock()) {
        selected->ClearSelection();
    }

    selected_ = {};
}

void AssistantFinder::Keep(usize count) noexcept {
    while (said_.Size() > count) {
        static_cast<void>(said_.TryPopBack());
    }
}

uint32 AssistantFinder::Count(StringView text) const noexcept {
    uint32 count = 0;
    for (usize at = FindNext(text, text_.View(), 0); at != IndexNone;
         at = FindNext(text, text_.View(), at + text_.ByteCount())) {
        ++count;
    }

    return count;
}

Result<void> AssistantFinder::Read(Span<const AgentChatEntry> entries) noexcept {
    usize kept = 0;
    for (const AgentChatEntry& entry : entries) {
        if (!AssistantSaid::IsSaid(entry)) {
            continue;
        }

        // 항목은 끝에 더해진다. 가운데가 달라졌으면 거기부터 다시 읽는다.
        if (kept < said_.Size() && said_[kept].entry != entry.number) {
            Keep(kept);
        }

        const bool isNew = kept == said_.Size();
        if (isNew) {
            if (auto added = said_.TryPushBack(
                    Said{.entry = entry.number, .revision = 0, .text = String(allocator_)});
                !added) {
                return added;
            }
        }

        Said& said = said_[kept++];
        if (isNew || said.revision != entry.revision) {
            if (auto written = AssistantSaid::Write(entry, document_, said.text); !written) {
                return written;
            }

            said.revision = entry.revision;
            said.count = Count(said.text.View());
        } else if (recounts_) {
            said.count = Count(said.text.View());
        }
    }

    recounts_ = false;
    Keep(kept);
    return rocks::Result<void>::Success();
}

Optional<AssistantFinder::Pick> AssistantFinder::PickFrom(Span<const AgentChatEntry> entries,
                                                          uint64 from) const noexcept {
    // 보던 항목이 말이 아닐 수 있다(도구 카드). 그 뒤의 첫 말부터 본다.
    usize start = 0;
    bool reached = false;
    for (const AgentChatEntry& entry : entries) {
        reached = reached || entry.number == from;
        if (reached) {
            break;
        }

        start += AssistantSaid::IsSaid(entry) ? 1 : 0;
    }

    for (usize index = start; index < said_.Size(); ++index) {
        if (said_[index].count > 0) {
            return Pick{.said = index, .ordinal = 0};
        }
    }

    for (usize index = said_.Size(); index > 0; --index) {
        if (said_[index - 1].count > 0) {
            return Pick{.said = index - 1, .ordinal = said_[index - 1].count - 1};
        }
    }

    return {};
}

Result<bool> AssistantFinder::Update(Span<const AgentChatEntry> entries, uint64 from) noexcept {
    using Updated = rocks::Result<bool>;
    if (!IsFinding()) {
        return Updated::Success(false);
    }

    const uint64 picked = CurrentEntry();
    const uint32 ordinal = pick_ ? pick_->ordinal : 0;
    if (auto read = Read(entries); !read) {
        pick_.Reset();
        return Updated::Failure(read.Error());
    }

    for (usize index = 0; picked != 0 && index < said_.Size(); ++index) {
        if (said_[index].entry == picked && ordinal < said_[index].count) {
            pick_ = Pick{.said = index, .ordinal = ordinal};
            return Updated::Success(false);
        }
    }

    Unselect();
    pick_ = PickFrom(entries, from);
    return Updated::Success(pick_.HasValue());
}

bool AssistantFinder::Step(bool forward) noexcept {
    if (!pick_) {
        return false;
    }

    Unselect();
    Pick& pick = *pick_;
    if (forward && pick.ordinal + 1 < said_[pick.said].count) {
        ++pick.ordinal;
        return true;
    }

    if (!forward && pick.ordinal > 0) {
        --pick.ordinal;
        return true;
    }

    const usize count = said_.Size();
    usize next = pick.said;
    do {
        next = (next + (forward ? 1 : count - 1)) % count;
    } while (said_[next].count == 0);

    pick = {.said = next, .ordinal = forward ? 0 : said_[next].count - 1};
    return true;
}

Optional<ui::SearchResultInfo> AssistantFinder::Result() const noexcept {
    if (!IsFinding()) {
        return {};
    }

    ui::SearchResultInfo result{.current = pick_ ? pick_->ordinal + 1 : 0, .total = 0};
    for (usize index = 0; index < said_.Size(); ++index) {
        result.current += pick_ && index < pick_->said ? said_[index].count : 0;
        result.total += said_[index].count;
    }

    return result;
}

uint64 AssistantFinder::CurrentEntry() const noexcept {
    return pick_ ? said_[pick_->said].entry : 0;
}

AssistantFinder::Place
AssistantFinder::Locate(uint32 ordinal, Span<const AssistantSaid::Part> parts) const noexcept {
    uint32 seen = 0;
    for (const AssistantSaid::Part& part : parts) {
        for (usize at = FindNext(part.text, text_.View(), 0); at != IndexNone;
             at = FindNext(part.text, text_.View(), at + text_.ByteCount())) {
            if (seen++ != ordinal) {
                continue;
            }

            ShownPlace place(part);
            const usize begin = place.Of(at, false);
            return {.part = &part, .begin = begin, .end = place.Of(at + text_.ByteCount(), true)};
        }
    }

    return {};
}

void AssistantFinder::Paint(uint64 entry, Span<const AssistantSaid::Part> parts) noexcept {
    Array<ui::TextByteRange> found(allocator_);
    for (const AssistantSaid::Part& part : parts) {
        found.Clear();
        ShownPlace place(part);
        usize at = IsFinding() ? FindNext(part.text, text_.View(), 0) : IndexNone;
        while (at != IndexNone) {
            const usize begin = place.Of(at, false);
            at += text_.ByteCount();
            const usize end = place.Of(at, true);
            // 한 칩의 이름에서 여럿을 찾았으면 한 번만 칠한다.
            const bool isNew = found.IsEmpty() || found[found.Size() - 1].end <= begin;
            if (isNew && !found.TryPushBack({begin, end})) {
                break;
            }

            at = FindNext(part.text, text_.View(), at);
        }

        // 칠하기는 꾸밈이라 실패해도 찾은 수와 자리는 맞다.
        static_cast<void>(part.shown->SetHighlightRanges(found.View(), FoundColor()));
    }

    if (entry == 0 || entry != CurrentEntry()) {
        return;
    }

    const Place current = Locate(pick_->ordinal, parts);
    if (current.part == nullptr || selected_.Lock() == current.part->shown) {
        return;
    }

    // 고른 글이 되므로 Ctrl+C로 복사할 수 있다. 고를 수 없는 글이면 칠한 것만 보인다.
    if (current.part->shown->Select(current.begin, current.end)) {
        selected_ = WeakPtr<ui::RichText>(current.part->shown);
    }
}

Optional<Box2<float>>
AssistantFinder::CurrentBounds(uint64 entry, Span<const AssistantSaid::Part> parts) const noexcept {
    if (entry == 0 || entry != CurrentEntry()) {
        return {};
    }

    const Place current = Locate(pick_->ordinal, parts);
    if (current.part == nullptr) {
        return {};
    }

    return BoundsOf(*current.part->shown, current.begin, current.end);
}

void AssistantFinder::SkipAbove(uint64 entry, Span<const AssistantSaid::Part> parts,
                                float top) noexcept {
    if (entry == 0 || entry != CurrentEntry()) {
        return;
    }

    // 처음부터 한 번만 훑는다.
    const Pick first = *pick_;
    uint32 ordinal = 0;
    for (const AssistantSaid::Part& part : parts) {
        ShownPlace place(part);
        usize at = FindNext(part.text, text_.View(), 0);
        for (; at != IndexNone; ++ordinal) {
            const usize begin = place.Of(at, false);
            at += text_.ByteCount();
            const Optional<Box2<float>> bounds = BoundsOf(*part.shown, begin, place.Of(at, true));
            if (ordinal >= first.ordinal && (!bounds || bounds->max.y > top)) {
                pick_->ordinal = ordinal;
                return;
            }

            at = FindNext(part.text, text_.View(), at);
        }
    }

    // 이 항목에서는 모두 위에 있다. 뒤에 없으면 이 항목의 마지막 것이다.
    pick_->ordinal = said_[first.said].count - 1;
    for (usize index = first.said + 1; index < said_.Size(); ++index) {
        if (said_[index].count > 0) {
            pick_ = Pick{.said = index, .ordinal = 0};
            return;
        }
    }
}

} // namespace rocks::editor
