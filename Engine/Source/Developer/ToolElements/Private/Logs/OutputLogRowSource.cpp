#include "OutputLogRowSource.h"

#include <ToolElements/Logs/OutputLog.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

OutputLogRowSource::OutputLogRowSource(OutputLog& owner) noexcept : owner_(owner) {
}

uint32 OutputLogRowSource::RootCount() const noexcept {
    return static_cast<uint32>(owner_.visible_.Size());
}

uint64 OutputLogRowSource::RootKey(uint32 index) const noexcept {
    return index < owner_.visible_.Size() ? owner_.lines_[owner_.visible_[index]].key : 0;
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
    if (item.listIndex >= owner_.visibleText_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 행은 CreateRow가 만든 OutputLogRow다.
    TextLabel& label = StaticElementCast<OutputLogRow>(row);
    const StringView text = owner_.visibleText_[item.listIndex].View();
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

} // namespace rocks::ui
