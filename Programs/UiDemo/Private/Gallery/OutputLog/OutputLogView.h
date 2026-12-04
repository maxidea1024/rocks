#pragma once

#include "../GalleryParts.h"
#include "LogBuffer.h"

#include <Base/NumericLimits.h>
#include <Config/ConfigContext.h>

namespace rocks::ui {

class EditableTextBox;
class TextShaper;
class UiTimer;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::ui::gallery {

class OutputLogView final : public Element {
    ROCKS_UI_ELEMENT(OutputLogView, Element)

public:
    OutputLogView(Allocator& allocator, SharedPtr<LogBuffer> buffer,
                  config::ConfigContext* config) noexcept;
    Result<void> Initialize(const SharedPtr<TextShaper>& shaper) noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    void Refresh() noexcept;
    void Execute(StringView command) noexcept;
    EditableTextBox* Input() const noexcept;
    EditableTextBox* Output() const noexcept;

protected:
    void OnUiHostServicesChanged() noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<LogBuffer> buffer_;
    config::ConsoleInputPort console_;
    bool consoleAvailable_ = false;
    SharedPtr<VerticalStack> stack_;
    SharedPtr<EditableTextBox> output_;
    SharedPtr<EditableTextBox> input_;
    SharedPtr<UiTimer> timer_;
    uint64 revision_ = NumericLimits<uint64>::Max();
    bool followTail_ = true;
};

} // namespace rocks::ui::gallery
