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
#include <UiFramework/Layout/Overlay.h>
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
// 차트에서 곡선의 시리즈다(0은 기본값의 점선이다).
constexpr usize ChartCurveSeries = 1;

} // namespace

ControlPatchCurveList::ControlPatchCurveList(Allocator& allocator) noexcept
    : allocator_(allocator), curves_(allocator), state_(allocator) {
}

ControlPatchCurveList::~ControlPatchCurveList() noexcept = default;

Result<void> ControlPatchCurveList::Initialize(const SharedPtr<ui::TextShaper>& shaper,
                                               const ControlPatchEditTarget& target) noexcept {
    if (scroll_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (target.packages == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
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
    target_ = target;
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

bool ControlPatchCurveList::IsDrawn(usize at) const noexcept {
    const Curve& curve = *curves_[at];
    return curve.editor ? curve.editor->IsDrawn()
                        : !curve.chart.Points().IsEmpty() &&
                              curve.chart.Chart()->ReducedPointCount(ChartCurveSeries) > 0;
}

void ControlPatchCurveList::Show(const ControlPatch& patch) noexcept {
    if (!scroll_) {
        return;
    }

    auto shown = Fit(patch.inputs.Size());
    // 편집기를 없애며 끌기를 취소하면 입력이 끌기 앞의 배열로 줄 수 있다. 다음 프레임에 맞춘다.
    for (usize at = 0; shown && at < curves_.Size() && at < patch.inputs.Size(); ++at) {
        shown = ShowInput(at, patch);
    }

    if (shown) {
        failureNoted_ = false;
    } else {
        NoteFailure(shown.Error());
    }
}

Result<void> ControlPatchCurveList::ShowInput(usize at, const ControlPatch& patch) noexcept {
    if (auto read = state_.Read(*target_.packages, patch, at); !read) {
        return read;
    }

    Curve& curve = *curves_[at];
    if (state_.kind != audio::ControlCurveKind::Custom ||
        FindControlPatchProblem(state_) != ControlPatchProblem::None) {
        RemoveEditor(curve);
        curve.chart.Show(state_);
        return Result<void>::Success();
    }

    if (!curve.editor) {
        if (auto added = AddEditor(at); !added) {
            return added;
        }
    }

    curve.editor->Show(state_);
    return Result<void>::Success();
}

Result<void> ControlPatchCurveList::AddEditor(usize at) noexcept {
    auto editor = UniquePtr<ControlPatchCurveEditor>::TryMake(allocator_, allocator_, target_, at);
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    Curve& curve = *curves_[at];
    auto built = editor.Value()->Initialize(shaper_);
    if (built) {
        built = curve.stack->TryAddChild(editor.Value()->Content());
    }

    if (!built) {
        return built;
    }

    curve.chart.Chart()->SetVisibility(ui::Visibility::Collapsed);
    curve.editor = Move(editor.Value());
    return Result<void>::Success();
}

void ControlPatchCurveList::RemoveEditor(Curve& curve) noexcept {
    if (!curve.editor) {
        return;
    }

    // 요소를 떼는 동안 화면이 초점과 capture를 잃는다. 편집기가 살아 있어야 그 취소를 받는다.
    if (const SharedPtr<ui::Element> content = curve.editor->Content()) {
        (void)curve.stack->RemoveChild(*content);
    }

    curve.editor.Reset();
    curve.chart.Chart()->SetVisibility(ui::Visibility::Visible);
}

void ControlPatchCurveList::Clear() noexcept {
    if (scroll_) {
        // 줄이기는 실패하지 않는다.
        (void)Fit(0);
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
        Curve& last = *curves_[curves_.Size() - 1];
        RemoveEditor(last);
        (void)column_->RemoveSlot(*last.box);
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
    auto stack = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    if (!curve || !box || !stack) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto built = curve.Value()->chart.Initialize(shaper_);
    if (built) {
        built = box.Value()->SetHeightOverride(CurveHeight);
    }

    if (built) {
        built = stack.Value()->TryAddChild(curve.Value()->chart.Chart());
    }

    if (built) {
        built = box.Value()->TryAddChild(stack.Value());
    }

    if (built) {
        curve.Value()->box = box.Value();
        curve.Value()->stack = Move(stack.Value());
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
