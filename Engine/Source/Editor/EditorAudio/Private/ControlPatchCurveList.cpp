#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ControlPatchCurveList.h"

#include "EditorAudioLog.h"

#include <AudioAssets/Modulation/ControlPatch.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Charts/XYChart.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral EmptyText = Loc("ControlPatchEditor.NoInputs", "No inputs");
constexpr float CurveHeight = 220.0f;
// 차트 사이와 창 가장자리다.
constexpr float CurveGap = 8.0f;

} // namespace

ControlPatchCurveList::ControlPatchCurveList(Allocator& allocator) noexcept
    : allocator_(allocator), curves_(allocator), state_(allocator) {
}

ControlPatchCurveList::~ControlPatchCurveList() noexcept = default;

Result<void> ControlPatchCurveList::Initialize(const SharedPtr<ui::TextShaper>& shaper) noexcept {
    if (scroll_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto scroll = SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_);
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto empty = ui::MakePlainLabel(allocator_, shaper, Text(EmptyText), ui::NormalFontSize);
    if (!scroll || !column || !empty) {
        return Result<void>::Failure(empty ? ErrorCode::OutOfMemory : empty.Error());
    }

    auto built =
        column.Value()->TryAddSlot(empty.Value(), {.before = CurveGap,
                                                   .after = CurveGap,
                                                   .crossBefore = CurveGap,
                                                   .crossAfter = CurveGap,
                                                   .alignment = ui::StackAlignment::Center});
    if (built) {
        built = scroll.Value()->TryAddChild(column.Value());
    }

    if (!built) {
        return built;
    }

    shaper_ = shaper;
    scroll_ = Move(scroll.Value());
    column_ = Move(column.Value());
    empty_ = Move(empty.Value());
    return Result<void>::Success();
}

SharedPtr<ui::Element> ControlPatchCurveList::Content() const noexcept {
    return scroll_;
}

bool ControlPatchCurveList::ShowsEmptyText() const noexcept {
    return empty_ && empty_->GetVisibility() != ui::Visibility::Collapsed;
}

void ControlPatchCurveList::Show(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 const ControlPatch& patch) noexcept {
    if (!scroll_) {
        return;
    }

    auto shown = Fit(patch.inputs.Size());
    for (usize at = 0; shown && at < curves_.Size(); ++at) {
        shown = state_.Read(registry, access, patch, at);
        if (shown) {
            curves_[at]->chart.Show(state_);
        }
    }

    if (shown) {
        failureNoted_ = false;
    } else {
        NoteFailure(shown.Error());
    }
}

void ControlPatchCurveList::NoteFailure(ErrorCode error) noexcept {
    if (failureNoted_) {
        return;
    }

    failureNoted_ = true;
    Log::Error(LogEditorAudio, "The input curves of a control patch could not be shown ({Error})",
               ErrorCodeName(error));
}

Result<void> ControlPatchCurveList::Fit(usize count) noexcept {
    while (curves_.Size() > count) {
        (void)column_->RemoveSlot(*curves_[curves_.Size() - 1]->box);
        (void)curves_.TryRemoveAt(curves_.Size() - 1);
    }

    while (curves_.Size() < count) {
        if (auto added = AddCurve(); !added) {
            return added;
        }
    }

    empty_->SetVisibility(count == 0 ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    return Result<void>::Success();
}

Result<void> ControlPatchCurveList::AddCurve() noexcept {
    auto curve = UniquePtr<Curve>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!curve || !box) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto built = curve.Value()->chart.Initialize(shaper_);
    if (built) {
        built = box.Value()->SetHeightOverride(CurveHeight);
    }

    if (built) {
        built = box.Value()->TryAddChild(curve.Value()->chart.Chart());
    }

    if (built) {
        curve.Value()->box = box.Value();
        built = column_->TryAddSlot(box.Value(), {.before = CurveGap,
                                                  .after = CurveGap,
                                                  .crossBefore = CurveGap,
                                                  .crossAfter = CurveGap});
    }

    if (!built) {
        return built;
    }

    if (auto kept = curves_.TryPushBack(Move(curve.Value())); !kept) {
        (void)column_->RemoveSlot(*box.Value());
        return kept;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
