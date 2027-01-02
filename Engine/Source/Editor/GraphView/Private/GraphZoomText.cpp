#include "GraphZoomText.h"

#include "GraphFadeTimer.h"
#include "GraphViewLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <GraphView/GraphZoomLevels.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral GraphZoomLabelText =
    Loc("GraphView.Zoom", "Zoom {Level}",
        {.note = "Shown over a graph: Level is a step such as -2, 1:1 or +3"});

} // namespace

float ComputeGraphZoomTextOpacity(double elapsed) noexcept {
    const float passed =
        math::Clamp(static_cast<float>(elapsed / GraphZoomTextFadePeriod), 0.0f, 1.0f);
    return math::Min(GraphZoomTextStartOpacity - passed, 1.0f);
}

GraphZoomText::GraphZoomText(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
    SetVisibility(ui::Visibility::HitTestInvisible);
}

GraphZoomText::~GraphZoomText() noexcept = default;

void GraphZoomText::Show(int32 level) noexcept {
    const int32 shown = math::Clamp(level, 0, GraphZoomLevelCount - 1);
    if (shown == level_) {
        return;
    }

    level_ = shown;
    if (label_) {
        (void)RemoveChild(*label_);
        label_.Reset();
    }

    InvalidateLayout();
    InvalidatePaint();
    auto made = ui::MakeStyledLabel(
        allocator_, shaper_,
        Text::Format(Text(GraphZoomLabelText),
                     {{"Level", Text::FromValue(GraphZoomLevels[shown].label)}}),
        GraphZoomTextFont);
    auto added = made ? TryAddChild(made.Value()) : Result<void>::Failure(made.Error());
    if (!added) {
        Log::Warning(LogGraphView, "A graph canvas could not show its zoom level ({Error})",
                     ErrorCodeName(added.Error()));
        return;
    }

    label_ = made.Value();
    label_->SetColor(LinearColor{1.0f, 1.0f, 1.0f, 1.0f});
    Restart();
}

void GraphZoomText::Restart() noexcept {
    start_ = FindFrameTime().current;
    timer_ = StartGraphFadeTimer(
        *this, Delegate<void(double)>::CreateLambda([this](double delta) noexcept {
            (void)delta;
            Step();
        }));
    // 타이머가 없으면 바뀌지 않으므로 다 바랜 모양으로 둔다.
    (void)label_->SetRenderOpacity(
        ComputeGraphZoomTextOpacity(timer_ ? 0.0 : GraphZoomTextFadePeriod));
}

void GraphZoomText::Step() noexcept {
    const double elapsed = FindFrameTime().current - start_;
    if (label_) {
        (void)label_->SetRenderOpacity(ComputeGraphZoomTextOpacity(elapsed));
    }

    if (elapsed >= GraphZoomTextFadePeriod) {
        // 콜백 안에서 자기 타이머를 놓는다. Application은 약한 참조로 든다.
        timer_.Reset();
    }
}

Vec2 GraphZoomText::ComputeDesiredSize(float) const noexcept {
    return label_ ? label_->GetDesiredSize() : Vec2{};
}

Result<void> GraphZoomText::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return label_ ? label_->Arrange(geometry.MakeChild(geometry.size, {}, {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks::editor
