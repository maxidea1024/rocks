#include "GraphOverlayLayer.h"
#include "GraphViewLog.h"
#include "GraphZoomText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <Localization/Loc.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 그래프 오른쪽 위에 겹쳐 쓰는 상태 글이다(Docs/Design/NodeGraph 11.4.26절 GD-V187·GD-V188).

namespace rocks::editor {

namespace {

constexpr TextLiteral GraphReadOnlyText = Loc("GraphView.ReadOnly", "READ-ONLY");

} // namespace

void GraphCanvas::SetShowsZoomText(bool shows) noexcept {
    if (showsZoomText_ == shows) {
        return;
    }

    showsZoomText_ = shows;
    InvalidateArrangement();
    InvalidatePaint();
}

void GraphCanvas::SetShowsReadOnlyText(bool shows) noexcept {
    if (showsReadOnlyText_ == shows) {
        return;
    }

    showsReadOnlyText_ = shows;
    InvalidateArrangement();
    InvalidatePaint();
}

const ui::TextLabel* GraphCanvas::ZoomLabel() const noexcept {
    return overlayLayer_ && overlayLayer_->ZoomText() ? overlayLayer_->ZoomText()->Label()
                                                      : nullptr;
}

const ui::TextLabel* GraphCanvas::ReadOnlyLabel() const noexcept {
    return overlayLayer_ ? overlayLayer_->ReadOnlyLabel().Get() : nullptr;
}

void GraphCanvas::SyncStateTexts() noexcept {
    // 글자를 만들 수 없는 캔버스에는 글이 없다.
    const bool hasGraph = model_.Get() != nullptr && shaper_;
    if (hasGraph && showsZoomText_) {
        if (!overlayLayer_->ZoomText()) {
            auto made = SharedPtr<GraphZoomText>::TryMake(allocator_, allocator_, shaper_);
            auto placed = made ? overlayLayer_->SetZoomText(made.Value())
                               : Result<void>::Failure(made.Error());
            if (!placed) {
                Log::Warning(LogGraphView,
                             "A graph canvas could not attach its zoom text ({Error})",
                             ErrorCodeName(placed.Error()));
                showsZoomText_ = false;
            }
        }

        if (overlayLayer_->ZoomText()) {
            overlayLayer_->ZoomText()->Show(view_.zoomLevel);
        }
    } else if (overlayLayer_->ZoomText()) {
        (void)overlayLayer_->SetZoomText({});
    }

    const bool wanted = hasGraph && showsReadOnlyText_ && IsReadOnly();
    if (wanted == readOnlyTextWanted_) {
        return;
    }

    readOnlyTextWanted_ = wanted;
    SharedPtr<ui::TextLabel> label;
    auto done = Result<void>::Success();
    if (wanted) {
        auto made =
            ui::MakeStyledLabel(allocator_, shaper_, Text(GraphReadOnlyText), GraphCornerTextFont);
        if (made) {
            label = Move(made.Value());
            label->SetColor(GraphCornerTextColor);
        } else {
            done = Result<void>::Failure(made.Error());
        }
    }

    const auto placed = overlayLayer_->SetReadOnlyLabel(label);
    done = done && !placed ? Result<void>::Failure(placed.Error()) : Move(done);
    if (!done) {
        Log::Warning(LogGraphView, "A graph canvas could not show its read-only text ({Error})",
                     ErrorCodeName(done.Error()));
    }
}

} // namespace rocks::editor
