#include "AnimationPreviewScrubBar.h"

#include "../EditorAnimationLog.h"
#include "AnimationPreviewControl.h"
#include "AnimationPreviewTimeline.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiCore/StackLayout.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Slider.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace animation_preview_scrub_bar {

// 막대의 앞과 막대와 글 사이다.
constexpr float Gap = 6.0f;
// "00.00 / 00.00 s"가 들어가는 폭이다. 자릿수가 바뀌어도 뒤의 단추가 움직이지 않는다.
constexpr float TextWidth = 92.0f;

// 조작이 살아 있으면 그 시간줄로 body를 부른다.
template <class Body>
void WithTimeline(const WeakPtr<AnimationPreviewControl>& weak, Body&& body) noexcept {
    const SharedPtr<AnimationPreviewControl> control = weak.Lock();
    if (AnimationPreviewTimeline* const timeline = control ? control->Timeline() : nullptr) {
        body(*timeline);
    }
}

} // namespace animation_preview_scrub_bar

AnimationPreviewScrubBar::AnimationPreviewScrubBar(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

AnimationPreviewScrubBar::~AnimationPreviewScrubBar() noexcept {
    Release();
}

Result<void>
AnimationPreviewScrubBar::Build(const SharedPtr<ui::TextShaper>& shaper,
                                const WeakPtr<AnimationPreviewControl>& control) noexcept {
    using namespace animation_preview_scrub_bar;
    const SharedPtr<AnimationPreviewControl> now = control.Lock();
    if (!shaper || !now || now->Timeline() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (row_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    shaper_ = shaper;
    control_ = control;
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    row_ = Move(row.Value());
    Result<void> built = BuildBar();
    if (built) {
        built = BuildText();
    }

    return built;
}

Result<void> AnimationPreviewScrubBar::BuildBar() noexcept {
    using namespace animation_preview_scrub_bar;
    auto bar = SharedPtr<ui::Slider>::TryMake(allocator_, allocator_);
    if (!bar) {
        return Result<void>::Failure(bar.Error());
    }

    bar_ = Move(bar.Value());
    if (auto ranged = bar_->SetRange(0.0f, 1.0f); !ranged) {
        return ranged;
    }

    bar_->SetFocusable(false);
    // 지금 자리를 그대로 누르면 값이 바뀌지 않아 SetOnChanged가 오지 않는다. 그래도 멈춘다.
    bar_->SetOnCaptureBegin(Delegate<void()>::CreateLambda([weak = control_]() noexcept {
        WithTimeline(weak, [](AnimationPreviewTimeline& timeline) noexcept {
            timeline.Seek(timeline.Position());
        });
    }));
    bar_->SetOnChanged(Delegate<void(float)>::CreateLambda([weak = control_](float to) noexcept {
        WithTimeline(weak, [to](AnimationPreviewTimeline& timeline) noexcept {
            timeline.Seek(static_cast<double>(to));
        });
    }));
    ui::StackSlot slot = ui::Fill(1.0f);
    slot.before = Gap;
    slot.after = Gap;
    slot.alignment = ui::StackAlignment::Center;
    return row_->TryAddSlot(SharedPtr<ui::Element>(bar_), slot);
}

Result<void> AnimationPreviewScrubBar::BuildText() noexcept {
    using namespace animation_preview_scrub_bar;
    auto label =
        ui::MakePlainLabel(allocator_, shaper_, ui::BlankIfEmpty(Text()), ui::NormalFontSize);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!label || !box) {
        return Result<void>::Failure(!label ? label.Error() : box.Error());
    }

    text_ = Move(label.Value());
    Result<void> built = box.Value()->TryAddChild(SharedPtr<ui::Element>(text_));
    if (built) {
        built = box.Value()->SetWidthOverride(TextWidth);
    }

    return built ? row_->TryAddSlot(SharedPtr<ui::Element>(box.Value()),
                                    {.after = Gap, .alignment = ui::StackAlignment::Center})
                 : Move(built);
}

void AnimationPreviewScrubBar::Update() noexcept {
    if (!text_) {
        return;
    }

    animation_preview_scrub_bar::WithTimeline(
        control_, [this](const AnimationPreviewTimeline& timeline) noexcept {
            bar_->SetEnabled(timeline.CanSeek());
            // 자리는 0부터 1까지의 유한한 값이라 거절되지 않는다.
            (void)bar_->SetValue(static_cast<float>(timeline.Position()));
            ShowText(timeline);
        });
}

void AnimationPreviewScrubBar::ShowText(const AnimationPreviewTimeline& timeline) noexcept {
    // 실패해도 다음 변경까지 되풀이하지 않는다.
    if (Text text = timeline.PositionText(); !text.IsIdentical(shownText_)) {
        shownText_ = Move(text);
        if (auto bound = ui::BindPlainLabel(*text_, shaper_, ui::BlankIfEmpty(shownText_),
                                            ui::NormalFontSize);
            !bound) {
            Log::Warning(LogEditorAnimation, "The preview position could not be shown ({Error})",
                         ErrorCodeName(bound.Error()));
        }
    }

    if (Text toolTip = timeline.PositionToolTip(); !toolTip.IsIdentical(shownToolTip_)) {
        shownToolTip_ = Move(toolTip);
        if (auto set = ui::SetTextToolTip(*text_, allocator_, shaper_, shownToolTip_); !set) {
            Log::Warning(LogEditorAnimation,
                         "The tooltip of the preview position could not be shown ({Error})",
                         ErrorCodeName(set.Error()));
        }
    }
}

void AnimationPreviewScrubBar::Release() noexcept {
    if (bar_) {
        bar_->SetOnCaptureBegin({});
        bar_->SetOnChanged({});
        bar_->SetEnabled(false);
    }

    control_ = {};
}

SharedPtr<ui::Element> AnimationPreviewScrubBar::Element() const noexcept {
    return SharedPtr<ui::Element>(row_);
}

} // namespace rocks::editor
