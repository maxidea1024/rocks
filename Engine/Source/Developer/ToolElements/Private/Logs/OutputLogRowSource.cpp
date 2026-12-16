#include "OutputLogRowSource.h"

#include <ToolElements/Logs/OutputLog.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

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
    TextLabel& label = StaticElementCast<OutputLogRow>(row);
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

    return Result<void>::Success();
}

Result<void> OutputLogRowSource::UpdateRow(Element& row, TableItem previous,
                                           TableItem item) noexcept {
    if (previous.key == item.key) {
        return Result<void>::Success();
    }

    return BindRow(row, item);
}

} // namespace rocks::ui
