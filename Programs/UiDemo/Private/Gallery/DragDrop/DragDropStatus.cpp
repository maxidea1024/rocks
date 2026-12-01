#include "DragDropStatus.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogDragDropSample{"UiDemo.DragDrop"};
constexpr StringView InitialStatus = "Drag a chip, a row or a theme swatch";

} // namespace

DragDropStatus::DragDropStatus(GalleryContext& context) noexcept
    : context_(context), text_(context.allocator) {
}

Result<void> DragDropStatus::Initialize() noexcept {
    auto label = MakeText(context_, InitialStatus);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label_ = label.Value();
    return text_.TryAssign(InitialStatus);
}

void DragDropStatus::Report(StringView text) noexcept {
    if (!label_) {
        return;
    }

    auto shaped = context_.text.SetText(*label_, text, NormalFont);
    if (shaped) {
        shaped = text_.TryAssign(text);
    }

    if (!shaped) {
        Log::Warning(LogDragDropSample, "The drag and drop status could not be shown: {Error}",
                     ErrorCodeName(shaped.Error()));
    }
}

StringView DragDropStatus::Text() const noexcept {
    return text_.View();
}

const SharedPtr<TextLabel>& DragDropStatus::Label() const noexcept {
    return label_;
}

Allocator& DragDropStatus::Memory() const noexcept {
    return context_.allocator;
}

} // namespace rocks::ui::gallery
