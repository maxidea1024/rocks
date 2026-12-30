#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphCurveSourceCombo.h"

#include "../../EditorAnimationLog.h"
#include "../Watch/AnimationGraphPoseWatch.h"
#include "../Watch/AnimationGraphPoseWatches.h"
#include "../Watch/AnimationGraphPoseWatching.h"
#include "../Watch/AnimationGraphPoseWatchName.h"
#include "../Watch/AnimationGraphPoseWatchNames.h"
#include "AnimationGraphCurveState.h"

#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Colors/ColorBlock.h>
#include <UiFramework/Colors/ColorBlockAlphaMode.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace animation_graph_curve_source_combo {

constexpr TextLiteral OutputText =
    Loc("AnimationGraphEditor.Curves.Source.Output", "Output Curves",
        {.note = "Shows the curves of the character instead of the curves of one watched node."});
constexpr TextLiteral ToolTipText =
    Loc("AnimationGraphEditor.Curves.Source.ToolTip", "Previewing ''{Name}''",
        {.note = "Name is Output Curves or the name of a node."});

// 고른 이름이 길어도 찾기 칸을 밀어내지 않는다(UE와 같은 폭이다).
constexpr float MaximumWidth = 200.0f;
constexpr float PartGap = 4.0f;
constexpr float SwatchRadius = 4.0f;

} // namespace animation_graph_curve_source_combo

AnimationGraphCurveSourceCombo::AnimationGraphCurveSourceCombo(
    Allocator& allocator, AnimationGraphCurveState& state,
    const SharedPtr<AnimationGraphPoseWatching>& watching,
    const SharedPtr<ui::TextShaper>& shaper) noexcept
    : ui::Element(allocator), allocator_(allocator), state_(state), watching_(watching),
      shaper_(shaper), options_(allocator) {
}

AnimationGraphCurveSourceCombo::~AnimationGraphCurveSourceCombo() noexcept {
    if (combo_) {
        combo_->DisconnectModel();
    }
}

Result<void> AnimationGraphCurveSourceCombo::Initialize() noexcept {
    if (combo_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto combo = SharedPtr<ui::ComboBox>::TryMake(allocator_, allocator_);
    if (!combo) {
        return Result<void>::Failure(combo.Error());
    }

    combo_ = Move(combo.Value());
    Result<void> ready = Collect(options_);
    ready =
        ready ? combo_->Construct(
                    {.count = options_.Size(),
                     .selected = 0,
                     .makeOption = ui::ComboBox::MakeOption::CreateLambda(
                         [this](usize index, bool) noexcept { return MakeOption(index); }),
                     .onSelectionChanged = Delegate<void(int32, ui::SelectionCause)>::CreateLambda(
                         [this](int32 index, ui::SelectionCause) noexcept { Choose(index); })})
              : Move(ready);
    ready = ready ? TryAddChild(combo_) : Move(ready);
    return ready ? Show() : Move(ready);
}

void AnimationGraphCurveSourceCombo::Release() noexcept {
    if (watching_) {
        watching_.Reset();
        Sync();
    }
}

// --- 목록 ---

Result<void> AnimationGraphCurveSourceCombo::Collect(Array<Option>& out) const noexcept {
    Result<void> added = out.TryPushBack(Option(allocator_));
    if (!watching_) {
        return added;
    }

    // 켠 차례다. 숨긴 것과 임시인 것도 고를 수 있다.
    for (const AnimationGraphPoseWatch& watch : watching_->Watches().Items()) {
        const AnimationGraphPoseWatchName* const name = watching_->Names().Find(watch.node);
        if (!added || !watch.isPresent || name == nullptr) {
            continue;
        }

        Option option(allocator_);
        option.node = watch.node;
        option.color = watch.color;
        added = option.name.TryAssign(name->name.View());
        added = added ? out.TryPushBack(Move(option)) : Move(added);
    }

    return added;
}

bool AnimationGraphCurveSourceCombo::NeedsSync() const noexcept {
    return watching_ &&
           (watches_ != watching_->Watches().Revision() ||
            names_ != watching_->Names().Revision() || !(shown_ == state_.ShownPose()));
}

void AnimationGraphCurveSourceCombo::Sync() noexcept {
    if (!combo_) {
        return;
    }

    Array<Option> next(allocator_);
    Result<void> shown = Collect(next);
    if (shown) {
        options_ = Move(next);
        shown = Show();
    }

    // 실패해도 다시 바뀔 때까지 되풀이하지 않는다.
    watches_ = watching_ ? watching_->Watches().Revision() : 0;
    names_ = watching_ ? watching_->Names().Revision() : 0;
    shown_ = state_.ShownPose();
    if (!shown) {
        Log::Warning(LogEditorAnimation, "The curve sources could not be listed ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

Result<void> AnimationGraphCurveSourceCombo::Show() noexcept {
    using namespace animation_graph_curve_source_combo;
    usize selected = 0;
    for (usize index = 0; index < options_.Size(); ++index) {
        if (options_[index].node == state_.ShownPose()) {
            selected = index;
        }
    }

    // 이름과 색이 바뀌었을 수 있어 고른 것이 그대로여도 다시 만든다. 사건은 보내지 않는다.
    Result<void> shown = combo_->Refresh(options_.Size(), static_cast<int32>(selected));
    shown = shown ? ui::SetTextToolTip(*combo_, allocator_, shaper_,
                                       ToolTipText.Format({{"Name", LabelAt(selected)}}))
                  : Move(shown);
    InvalidateLayout();
    return shown;
}

Text AnimationGraphCurveSourceCombo::LabelAt(usize index) const noexcept {
    const Option& option = options_[index];
    return option.node == Guid{} ? Text(animation_graph_curve_source_combo::OutputText)
                                 : Text::FromValue(option.name.View());
}

Result<SharedPtr<ui::Element>> AnimationGraphCurveSourceCombo::MakeOption(usize index) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (index >= options_.Size()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto label = ui::MakePlainLabel(allocator_, shaper_, ui::BlankIfEmpty(LabelAt(index)),
                                    ui::NormalFontSize);
    if (!row || !label) {
        return Made::Failure(!row ? row.Error() : label.Error());
    }

    Result<void> ready = options_[index].node == Guid{}
                             ? Result<void>::Success()
                             : AddSwatch(*row.Value(), options_[index].color);
    ready = ready ? ui::EnableEllipsis(*label.Value(), allocator_, shaper_, ui::NormalFontSize)
                  : Move(ready);
    ready = ready
                ? row.Value()->TryAddSlot(label.Value(), {.rule = ui::StackSizeRule::Fill,
                                                          .alignment = ui::StackAlignment::Center})
                : Move(ready);
    return ready ? Made::Success(Move(row.Value())) : Made::Failure(ready.Error());
}

Result<void> AnimationGraphCurveSourceCombo::AddSwatch(ui::StackPanel& row,
                                                       LinearColor color) noexcept {
    using namespace animation_graph_curve_source_combo;
    auto swatch = SharedPtr<ui::ColorBlock>::TryMake(allocator_, allocator_);
    if (!swatch) {
        return Result<void>::Failure(swatch.Error());
    }

    swatch.Value()->SetAlphaMode(ui::ColorBlockAlphaMode::Ignore);
    Result<void> ready = swatch.Value()->SetColor(color);
    ready = ready ? swatch.Value()->SetCornerRadius(
                        {SwatchRadius, SwatchRadius, SwatchRadius, SwatchRadius})
                  : Move(ready);
    return ready ? row.TryAddSlot(swatch.Value(),
                                  {.after = PartGap, .alignment = ui::StackAlignment::Center})
                 : Move(ready);
}

void AnimationGraphCurveSourceCombo::Choose(int32 index) noexcept {
    if (watching_ && index >= 0 && static_cast<usize>(index) < options_.Size()) {
        // 툴팁은 다음 Sync가 맞춘다.
        state_.ShowPose(options_[static_cast<usize>(index)].node);
    }
}

// --- 배치 ---

ui::ComboBox* AnimationGraphCurveSourceCombo::Combo() const noexcept {
    return combo_.Get();
}

Vec2 AnimationGraphCurveSourceCombo::ComputeDesiredSize(float) const noexcept {
    const Vec2 wanted = combo_ ? combo_->GetDesiredSize() : Vec2{};
    return {math::Min(wanted.x, animation_graph_curve_source_combo::MaximumWidth), wanted.y};
}

Result<void> AnimationGraphCurveSourceCombo::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return combo_ ? combo_->ArrangeIfNeeded(
                        geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
