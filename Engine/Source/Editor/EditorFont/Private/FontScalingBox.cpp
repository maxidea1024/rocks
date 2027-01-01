#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontScalingBox.h"

#include "FontIssueMarker.h"

#include <Core/Delegate.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// Docs/Design/Font 17.5절.
namespace rocks::editor {

namespace {

namespace font_scaling_box_file {

constexpr TextLiteral ScalingText = Loc("FontEditor.Family.Scaling", "Scaling Factor:");
constexpr TextLiteral ScalingToolTipText =
    Loc("FontEditor.Family.ScalingToolTip",
        "Scales the characters of this font family so that their size matches the default font "
        "family.\nOnly scalable fonts are scaled, not bitmap fonts.");

// 끌어서 바꾸는 범위다. 적어 넣는 값은 이 밖도 받는다.
constexpr double MinSliderScaling = 0.01;
constexpr double MaxSliderScaling = 10.0;
constexpr float NumberMinWidth = 64.0f;

} // namespace font_scaling_box_file

} // namespace

using namespace font_scaling_box_file;

FontScalingBox::FontScalingBox(Allocator& allocator,
                               SharedPtr<CompositeFontPanelContext> context) noexcept
    : StackPanel(allocator, ui::StackDirection::Horizontal), allocator_(allocator),
      context_(Move(context)) {
}

Result<void> FontScalingBox::Initialize() noexcept {
    if (number_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const SharedPtr<ui::TextShaper>& shaper = context_->ui.shaper;
    auto marker = SharedPtr<FontIssueMarker>::TryMake(allocator_, allocator_, shaper);
    auto label = ui::MakePlainLabel(allocator_, shaper, Text(ScalingText), context_->ui.fontSize);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto number = SharedPtr<ui::NumericEntryBox>::TryMake(allocator_, allocator_, shaper,
                                                          context_->ui.platform);
    if (!marker || !label || !frame || !number) {
        return Result<void>::Failure(!label ? label.Error() : ErrorCode::OutOfMemory);
    }

    FontScalingBox* self = this;
    Result<void> built = number.Value()->Initialize(context_->ui.fontSize, true);
    if (built) {
        built = number.Value()->SetNumericKind(ui::NumericKind::Float);
    }

    if (built) {
        built = number.Value()->SetSliderRange(MinSliderScaling, MaxSliderScaling);
    }

    if (built) {
        number.Value()->SetOnDragBegin(Delegate<void()>::CreateLambda([self]() noexcept {
            CompositeFontPanelContext& context = *self->context_;
            if (context.CanEdit()) {
                (void)context.Accept(context.edits->BeginScaling(self->family_));
            }
        }));
        number.Value()->SetOnValueChanged(
            Delegate<void(double)>::CreateLambda([self](double value) noexcept {
                if (self->context_->edits != nullptr) {
                    self->context_->edits->UpdateScaling(static_cast<float>(value));
                }
            }));
        number.Value()->SetOnValueCommitted(
            Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
                [self](double value, ui::SpinCommitReason) noexcept { self->Commit(value); }));
        number.Value()->SetOnDragEnd(
            Delegate<void(double)>::CreateLambda([self](double value) noexcept {
                CompositeFontPanelContext& context = *self->context_;
                if (context.edits != nullptr) {
                    self->bound_ = false;
                    (void)context.Accept(context.edits->EndScaling(static_cast<float>(value)));
                }
            }));
        number.Value()->Spin()->SetOnDragCanceled(Delegate<void()>::CreateLambda([self]() noexcept {
            if (self->context_->edits != nullptr) {
                self->context_->edits->CancelScaling();
            }
        }));
        built = ui::SetTextToolTip(*label.Value(), allocator_, shaper, Text(ScalingToolTipText));
    }

    if (built) {
        built = number.Value()->SetToolTipPrefix(Text(ScalingToolTipText));
    }

    if (built) {
        built = frame.Value()->TryAddChild(SharedPtr<ui::Element>(number.Value()));
    }

    if (built) {
        built = SetSpacing(ui::DefaultStyleMetrics().spacing.small);
    }

    if (built) {
        built = TryAddSlot(SharedPtr<ui::Element>(marker.Value()),
                           {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = TryAddSlot(SharedPtr<ui::Element>(label.Value()),
                           {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = TryAddSlot(SharedPtr<ui::Element>(frame.Value()),
                           {.minSize = NumberMinWidth, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        marker_ = Move(marker.Value());
        frame_ = Move(frame.Value());
        number_ = Move(number.Value());
    }

    return built;
}

Result<void> FontScalingBox::Sync(const FontFamilyView& family,
                                  const FontIssueNotes& notes) noexcept {
    if (!number_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const bool isSame = bound_ && family_.IsSame(family.ref) && scaling_ == family.scalingFactor;
    const bool isDragging = context_->edits != nullptr && context_->edits->IsScaling();
    number_->SetEnabled(context_->CanEdit());
    Result<void> shown = Result<void>::Success();
    if (!isDragging) {
        family_ = family.ref;
        scaling_ = family.scalingFactor;
        bound_ = true;
        if (!isSame) {
            // 저장된 값이 유한하지 않으면 빈 칸이다.
            const double value = static_cast<double>(scaling_);
            shown = number_->SetValue(math::IsFinite(value) ? Optional<double>(value)
                                                            : Optional<double>{});
        }
    }

    if (shown) {
        shown = marker_->Show(notes);
    }

    if (!shown) {
        return shown;
    }

    // 잘못이 없으면 칸 자신의 모양만 보인다.
    return frame_->SetStyleBrush(notes.IsEmpty() ? ui::StyleBrush::None()
                                                 : FontIssueBrush(ui::ThemeSlot::Recessed, notes));
}

void FontScalingBox::Commit(double value) noexcept {
    CompositeFontPanelContext& context = *context_;
    // 끌기를 놓을 때의 확정은 끌기의 끝이 맡는다.
    if (!context.CanEdit() || context.edits->IsScaling()) {
        return;
    }

    bound_ = false;
    if (!(value > 0.0)) {
        // 다음에 맞출 때 앞 값이 돌아온다.
        context.requestSync.ExecuteIfBound();
        return;
    }

    (void)context.Accept(context.edits->SetScaling(family_, static_cast<float>(value)));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
