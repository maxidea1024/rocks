#include "OutputLogRowSource.h"
#include "OutputLogFold.h"

#include <ConsoleUi/OutputLog.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

// 강조한 분류의 바탕이다(UE FCategoryLineHighlighter — 선택 색의 알파에 0.2를 곱한다).
constexpr float LineHighlightOpacity = 0.2f;

} // namespace

void OutputLogRow::SetLineHighlighted(bool highlighted) noexcept {
    if (highlighted_ != highlighted) {
        highlighted_ = highlighted;
        InvalidatePaint();
    }
}

Result<void> OutputLogRow::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 줄 전체가 아니라 글자가 있는 폭만 칠한다(UE와 같다).
    const Geometry& area = GetGeometry();
    const Vec2 size{math::Min(GetDesiredSize().x, area.size.x), area.size.y};
    if (highlighted_ && size.x > 0) {
        const StyleBrush brush = StyleBrush::Color(ThemeSlot::Highlight);
        if (auto painted = list.TryAddBrush(area.MakeChild(size, {}, {}, {}),
                                            brush.Resolve(list.Theme(), list.ColorContext()),
                                            LinearColor{1, 1, 1, LineHighlightOpacity}, layer);
            !painted) {
            return painted;
        }
    }

    return TextLabel::OnPaint(list, layer);
}

OutputLogRowSource::OutputLogRowSource(OutputLog& owner) noexcept : owner_(owner) {
}

uint32 OutputLogRowSource::RootCount() const noexcept {
    return static_cast<uint32>(owner_.VisibleLineCount());
}

uint64 OutputLogRowSource::RootKey(uint32 index) const noexcept {
    return index < owner_.VisibleLineCount() ? owner_.VisibleLineKey(index) : 0;
}

Optional<uint32> OutputLogRowSource::FindRootIndex(uint64 key) const noexcept {
    // 줄 키는 (순서 번호, 메시지 안 줄 번호)라 보이는 순서로 커진다 — 이분 탐색한다.
    usize low = 0;
    usize high = owner_.VisibleLineCount();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (owner_.VisibleLineKey(middle) < key) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < owner_.VisibleLineCount() && owner_.VisibleLineKey(low) == key) {
        return static_cast<uint32>(low);
    }

    return {};
}

Result<SharedPtr<Element>> OutputLogRowSource::CreateRow(Allocator& allocator) noexcept {
    auto label = SharedPtr<OutputLogRow>::TryMake(allocator, allocator);
    if (!label) {
        return Result<SharedPtr<Element>>::Failure(label.Error());
    }

    label.Value()->SetOverflow(TextOverflow::End);
    return Result<SharedPtr<Element>>::Success(label.Value());
}

Result<void> OutputLogRowSource::BindRow(Element& row, TableItem item) noexcept {
    if (item.listIndex >= owner_.VisibleLineCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 행은 CreateRow가 만든 OutputLogRow다.
    OutputLogRow& label = StaticElementCast<OutputLogRow>(row);
    const StringView text = owner_.VisibleLineText(item.listIndex);
    const OutputLogStyle& style = owner_.style_;
    const TextShapeRun runs[] = {{.byteEnd = text.ByteCount(), .font = style.text.font}};
    auto shaped = owner_.shaper_->ShapeRuns(owner_.allocator_, label, text, runs,
                                            {.defaultFont = style.text.font});
    if (!shaped) {
        return shaped;
    }

    // 경고·오류 줄은 그 색이다(UE "Log.Warning"·"Log.Error").
    const LogLevel level = owner_.VisibleLineLevel(item.listIndex);
    if (level == LogLevel::Warning) {
        label.SetColor(ColorRef::FromTheme(style.warning));
    } else if (level == LogLevel::Error || level == LogLevel::Fatal) {
        label.SetColor(ColorRef::FromTheme(style.error));
    } else {
        label.SetColor(style.text.color);
    }

    const StringView category = owner_.VisibleLineCategory(item.listIndex);
    label.SetLineHighlighted(!category.IsEmpty() && category == owner_.HighlightedCategory());
    return MarkSearch(label, text);
}

Result<void> OutputLogRowSource::MarkSearch(TextLabel& label, StringView text) const noexcept {
    const StringView word = owner_.searchText_.View();
    Array<TextByteRange> found(owner_.allocator_);
    for (usize at = 0; !word.IsEmpty() && at < text.ByteCount();) {
        const usize next = FindFolded(text.SliceBytes(at, text.ByteCount() - at), word);
        if (next == StringView::NotFound) {
            break;
        }

        const usize begin = at + next;
        at = begin + word.ByteCount();
        if (auto added = found.TryPushBack({begin, at}); !added) {
            return added;
        }
    }

    return label.SetHighlightRanges(static_cast<const Array<TextByteRange>&>(found).View(),
                                    ColorRef::FromTheme(ThemeSlot::Highlight));
}

Result<void> OutputLogRowSource::UpdateRow(Element& row, TableItem previous,
                                           TableItem item) noexcept {
    if (previous.key == item.key) {
        return Result<void>::Success();
    }

    return BindRow(row, item);
}

} // namespace rocks::ui
