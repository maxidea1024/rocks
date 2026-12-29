#include "AnimationBlendSampleCells.h"

#include "AnimationBlendAnalyzer.h"
#include "../Details/AnimationCells.h"
#include "AnimationBlendEdits.h"
#include "AnimationBlendGridFields.h"
#include "AnimationBlendGridIcons.h"
#include "AnimationBlendGridTexts.h"
#include "AnimationBlendIssueTexts.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace animation_blend_sample_cells {

using Row = AnimationBlendSampleRow;

constexpr StringView SetRateScaleTitle = "Set Sample Rate Scale";
constexpr StringView SetSingleFrameTitle = "Set Sample Single Frame";
constexpr StringView SetIncludeTitle = "Set Include in Analyze All";

// 배율 칸을 끌 때의 범위다. UE와 같다.
constexpr InspectorSliderRange RateScaleSlider{0.01, 2.0};
constexpr float CellGap = 4.0f;
// 메뉴 안의 판이다(UI 단위). 이름 줄과 칸 줄의 폭, 행 사이의 간격이다.
constexpr float PanelNameWidth = 120.0f;
constexpr float PanelValueWidth = 220.0f;
constexpr float PanelRowGap = 4.0f;

constexpr TextLiteral AnimationText = Loc("AnimationBlendEditor.Sample.Animation", "Animation");
constexpr TextLiteral RateScaleText = Loc("AnimationBlendEditor.Sample.RateScale", "Rate Scale");
constexpr TextLiteral RateScaleToolTip =
    Loc("AnimationBlendEditor.Sample.RateScaleToolTip",
        "Multiplies the play rate of the animation. A negative value plays it backward.");
constexpr TextLiteral SingleFrameText =
    Loc("AnimationBlendEditor.Sample.SingleFrame", "Single Frame");
constexpr TextLiteral SingleFrameToolTip =
    Loc("AnimationBlendEditor.Sample.SingleFrameToolTip",
        "Uses only the pose at this frame of the animation instead of playing it.");
constexpr TextLiteral FrameTimeText =
    Loc("AnimationBlendEditor.Sample.FrameTime", "{Time} of {Length} seconds",
        {.note = "Tool tip of the frame number: its time in the animation clip."});
constexpr TextLiteral IncludeText =
    Loc("AnimationBlendEditor.Sample.IncludeInAnalyzeAll", "Include in Analyze All");
constexpr TextLiteral IncludeToolTip =
    Loc("AnimationBlendEditor.Sample.IncludeInAnalyzeAllToolTip",
        "Whether the button that analyzes all samples moves this sample.");

constexpr TextLiteral MoveText =
    Loc("AnimationBlendEditor.Sample.Move", "Move",
        {.note = "Button that moves a blend sample to the values measured from its animation."});
constexpr TextLiteral MoveToolTip =
    Loc("AnimationBlendEditor.Sample.MoveToolTip", "Move this sample to the analyzed position");
constexpr TextLiteral DuplicateText =
    Loc("AnimationBlendEditor.Sample.Duplicate", "Duplicate",
        {.note = "Button that copies a blend sample to the values measured from its animation."});
constexpr TextLiteral DuplicateToolTip =
    Loc("AnimationBlendEditor.Sample.DuplicateToolTip",
        "Duplicate this sample and place it at the analyzed position");
constexpr TextLiteral SetAxisText =
    Loc("AnimationBlendEditor.Sample.SetAxis", "Set {Axis}",
        {.note = "Button that sets one axis of a blend sample to its measured value."});
constexpr TextLiteral SetAxisToolTip =
    Loc("AnimationBlendEditor.Sample.SetAxisToolTip", "Set {Axis} to the analyzed value {Value}");
constexpr TextLiteral MeasuredValueText =
    Loc("AnimationBlendEditor.Sample.MeasuredValue", "{Value}",
        {.note = "The number measured from the animation of a blend sample."});
constexpr TextLiteral NotAnalyzedText =
    Loc("AnimationBlendEditor.Sample.NotAnalyzed", "Not analyzed");
constexpr TextLiteral NotAnalyzedToolTip =
    Loc("AnimationBlendEditor.Sample.NotAnalyzedToolTip", "Analysis has not been set for {Axis}");

Optional<uint32> AxisOf(Row row) noexcept {
    return row == Row::Horizontal ? Optional<uint32>(0)
           : row == Row::Vertical ? Optional<uint32>(1)
                                  : Optional<uint32>();
}

// content를 폭 width인 칸에 담는다.
Result<SharedPtr<ui::Element>>
MakeColumn(Allocator& allocator, const SharedPtr<ui::Element>& content, float width) noexcept {
    using Column = Result<SharedPtr<ui::Element>>;
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    if (!box) {
        return Column::Failure(box.Error());
    }

    auto made = box.Value()->SetWidthOverride(width);
    made = made ? box.Value()->TryAddChild(content) : Move(made);
    return made ? Column::Success(Move(box.Value())) : Column::Failure(made.Error());
}

} // namespace animation_blend_sample_cells

AnimationBlendSampleCells::AnimationBlendSampleCells(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

AnimationBlendSampleCells::~AnimationBlendSampleCells() noexcept = default;

void AnimationBlendSampleCells::Start(StartArgs&& args) noexcept {
    args_ = Move(args);
}

void AnimationBlendSampleCells::Release() noexcept {
    AnimationCells* const cells = args_.cells;
    // 이 처리기들 안에서 창을 닫을 수 있다. 실행 중인 것은 비울 수만 있다.
    args_.onRefused.Unbind();
    args_.onAdded.Unbind();
    args_.edits = nullptr;
    args_.analyzer = nullptr;
    args_.cells = nullptr;
    if (cells != nullptr) {
        // 축 값 칸이 소스를 놓고, 끌던 묶음을 닫는다.
        cells->Refresh();
    }
}

const AnimationBlendSample* AnimationBlendSampleCells::Find(uint32 sample) const noexcept {
    const Span<const AnimationBlendSample> samples =
        args_.edits != nullptr ? args_.edits->Samples() : Span<const AnimationBlendSample>();
    return sample < samples.Size() ? &samples[sample] : nullptr;
}

bool AnimationBlendSampleCells::HasRow(AnimationBlendSampleRow row) const noexcept {
    if (args_.edits == nullptr) {
        return false;
    }

    if (const auto axis = animation_blend_sample_cells::AxisOf(row)) {
        const usize axes = args_.edits->Axes().Size();
        return *axis < axes && axes <= AnimationBlendMaxAxes;
    }

    return !HasNameButton(row) || args_.analyzer->UsesAnalysis();
}

bool AnimationBlendSampleCells::HasNameButton(AnimationBlendSampleRow row) noexcept {
    return row == AnimationBlendSampleRow::Move || row == AnimationBlendSampleRow::Duplicate;
}

Text AnimationBlendSampleCells::RowName(AnimationBlendSampleRow row) const noexcept {
    using namespace animation_blend_sample_cells;
    switch (row) {
    case Row::Horizontal:
    case Row::Vertical:
        return args_.edits != nullptr ? AnimationBlendAxisTitle(*args_.edits, *AxisOf(row))
                                      : Text();
    case Row::Animation:
        return Text(AnimationText);
    case Row::RateScale:
        return Text(RateScaleText);
    case Row::SingleFrame:
        return Text(SingleFrameText);
    case Row::IncludeInAnalyzeAll:
        return Text(IncludeText);
    case Row::Move:
        return Text(MoveText);
    case Row::Duplicate:
        return Text(DuplicateText);
    }

    return Text();
}

Text AnimationBlendSampleCells::RowToolTip(AnimationBlendSampleRow row) const noexcept {
    using namespace animation_blend_sample_cells;
    switch (row) {
    case Row::RateScale:
        return Text(RateScaleToolTip);
    case Row::SingleFrame:
        return Text(SingleFrameToolTip);
    case Row::IncludeInAnalyzeAll:
        return Text(IncludeToolTip);
    case Row::Move:
        return Text(MoveToolTip);
    case Row::Duplicate:
        return Text(DuplicateToolTip);
    default:
        return Text();
    }
}

AnimationBlendSampleCells::ElementResult
AnimationBlendSampleCells::MakeName(AnimationBlendSampleRow row, uint32 sample,
                                    Allocator& allocator, const InspectorRowUi& ui,
                                    Delegate<void()>&& onRun) noexcept {
    using namespace animation_blend_sample_cells;
    if (args_.edits == nullptr || !HasNameButton(row)) {
        return ElementResult::Failure(args_.edits == nullptr ? ErrorCode::NotReady
                                                             : ErrorCode::InvalidArgument);
    }

    auto after = SharedPtr<Delegate<void()>>::TryMake(allocator_, Move(onRun));
    if (!after) {
        return ElementResult::Failure(after.Error());
    }

    const bool moves = row == Row::Move;
    return args_.cells->MakeButton(
        allocator, ui,
        {.text = Delegate<Text()>::CreateLambda(
             [moves]() noexcept { return Text(moves ? MoveText : DuplicateText); }),
         .icon = moves ? icons::BlendMove : ui::icons::Copy,
         .toolTip = Delegate<Text()>::CreateLambda(
             [moves]() noexcept { return Text(moves ? MoveToolTip : DuplicateToolTip); }),
         .enabled = Delegate<bool()>::CreateLambda([weak = WeakFromThis(), sample]() noexcept {
             const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
             return self && self->args_.edits != nullptr &&
                    self->args_.analyzer->WouldMove(sample, {});
         }),
         .run = Delegate<void()>::CreateLambda(
             [weak = WeakFromThis(), after = after.Value(), sample, moves]() noexcept {
                 const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
                 if (!self || self->args_.edits == nullptr) {
                     return;
                 }

                 if (moves) {
                     (void)self->args_.analyzer->MoveSample(sample, {});
                 } else if (const auto added = self->args_.analyzer->Duplicate(sample)) {
                     self->args_.onAdded.ExecuteIfBound(added.Value());
                 }

                 after->ExecuteIfBound();
             })});
}

AnimationBlendSampleCells::ElementResult
AnimationBlendSampleCells::MakeValue(AnimationBlendSampleRow row, uint32 sample,
                                     Allocator& allocator, const InspectorRowUi& ui,
                                     Delegate<void()>&& onRun) noexcept {
    using namespace animation_blend_sample_cells;
    if (args_.edits == nullptr) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    switch (row) {
    case Row::Horizontal:
    case Row::Vertical:
        return MakeAxisValue(*AxisOf(row), sample, allocator, ui);
    case Row::Animation:
        return MakeAnimation(sample, allocator, ui);
    case Row::RateScale:
        return MakeRateScale(sample, allocator, ui);
    case Row::SingleFrame:
        return MakeSingleFrame(sample, allocator, ui);
    case Row::IncludeInAnalyzeAll:
        return MakeIncludeInAnalyzeAll(sample, allocator, ui);
    case Row::Move:
    case Row::Duplicate:
        return MakeMeasured(row, sample, allocator, ui, Move(onRun));
    }

    return ElementResult::Failure(ErrorCode::InvalidArgument);
}

AnimationBlendSampleCells::ElementResult
AnimationBlendSampleCells::MakePanel(uint32 sample, Allocator& allocator, const InspectorRowUi& ui,
                                     Delegate<void()>&& close) noexcept {
    using namespace animation_blend_sample_cells;
    auto panel =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Vertical);
    auto shared = SharedPtr<Delegate<void()>>::TryMake(allocator_, Move(close));
    if (args_.edits == nullptr || !panel || !shared) {
        return ElementResult::Failure(args_.edits == nullptr ? ErrorCode::NotReady
                                                             : ErrorCode::OutOfMemory);
    }

    const auto onRun = [&shared]() noexcept {
        return Delegate<void()>::CreateLambda(
            [close = shared.Value()]() noexcept { close->ExecuteIfBound(); });
    };
    for (uint32 index = 0; index < AnimationBlendSampleRowCount; ++index) {
        const auto row = static_cast<Row>(index);
        if (!HasRow(row)) {
            continue;
        }

        ElementResult name = ElementResult::Failure(ErrorCode::NotReady);
        if (HasNameButton(row)) {
            name = MakeName(row, sample, allocator, ui, onRun());
        } else {
            auto label = ui::MakePlainLabel(allocator, ui.shaper, RowName(row), ui.fontSize);
            auto ready = label
                             ? ui::EnableEllipsis(*label.Value(), allocator, ui.shaper, ui.fontSize)
                             : Result<void>::Failure(label.Error());
            ready = ready
                        ? ui::SetTextToolTip(*label.Value(), allocator, ui.shaper, RowToolTip(row))
                        : Move(ready);
            name = ready ? ElementResult::Success(Move(label.Value()))
                         : ElementResult::Failure(ready.Error());
        }

        auto value = name ? MakeValue(row, sample, allocator, ui, onRun())
                          : ElementResult::Failure(name.Error());
        auto line = SharedPtr<ui::StackPanel>::TryMake(allocator, allocator,
                                                       ui::StackDirection::Horizontal);
        if (!value || !line) {
            return ElementResult::Failure(!value ? value.Error() : line.Error());
        }

        auto left = MakeColumn(allocator, name.Value(), PanelNameWidth);
        auto right = MakeColumn(allocator, value.Value(), PanelValueWidth);
        if (!left || !right) {
            return ElementResult::Failure(!left ? left.Error() : right.Error());
        }

        auto placed =
            line.Value()->TryAddSlot(left.Value(), {.alignment = ui::StackAlignment::Center});
        if (placed) {
            placed = line.Value()->TryAddSlot(
                right.Value(), {.before = CellGap, .alignment = ui::StackAlignment::Center});
        }

        if (placed) {
            placed = panel.Value()->TryAddSlot(line.Value(),
                                               {.before = index == 0 ? 0.0f : PanelRowGap});
        }

        if (!placed) {
            return ElementResult::Failure(placed.Error());
        }
    }

    return ElementResult::Success(Move(panel.Value()));
}

AnimationBlendSampleCells::ElementResult
AnimationBlendSampleCells::MakeAxisValue(uint32 axis, uint32 sample, Allocator& allocator,
                                         const InspectorRowUi& ui) noexcept {
    auto fields = SharedPtr<AnimationBlendGridFields>::TryMake(allocator, allocator, ui.shaper);
    if (!fields) {
        return ElementResult::Failure(fields.Error());
    }

    const WeakPtr<AnimationBlendSampleCells> weak = WeakFromThis();
    auto made = fields.Value()->Initialize(ui.fontSize, ui.platform, axis);
    if (made) {
        fields.Value()->SetOnMoveRefused(AnimationBlendGridFields::RefusedHandler::CreateLambda(
            [weak](ErrorCode error) noexcept {
                if (const SharedPtr<AnimationBlendSampleCells> self = weak.Lock()) {
                    self->args_.onRefused.ExecuteIfBound(error);
                }
            }));
        made = args_.cells->Follow(
            fields.Value(), Delegate<void()>::CreateLambda(
                                [weak, target = fields.Value().Get(), sample]() noexcept {
                                    const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
                                    target->Show(self ? self->args_.edits : nullptr, sample);
                                    target->SetEnabled(self && self->args_.edits != nullptr &&
                                                       self->args_.edits->CanEdit());
                                }));
    }

    return made ? ElementResult::Success(Move(fields.Value()))
                : ElementResult::Failure(made.Error());
}

AnimationBlendSampleCells::ElementResult
AnimationBlendSampleCells::MakeAnimation(uint32 sample, Allocator& allocator,
                                         const InspectorRowUi& ui) noexcept {
    const WeakPtr<AnimationBlendSampleCells> weak = WeakFromThis();
    auto box = InspectorAssetEntryBox::Make(
        allocator, ui,
        {.allowedType = ObjectTypeIdOf<AnimationClip>(),
         .current = Delegate<AssetId()>::CreateLambda([weak, sample]() noexcept {
             const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
             return self && self->args_.edits != nullptr ? self->args_.edits->SampleClip(sample)
                                                         : AssetId{};
         }),
         .onChanged = Delegate<void(AssetId)>::CreateLambda([weak, sample](AssetId clip) noexcept {
             if (const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
                 self && self->args_.edits != nullptr) {
                 (void)self->args_.edits->ReplaceClip(sample, clip);
                 if (self->args_.cells != nullptr) {
                     self->args_.cells->Refresh();
                 }
             }
         }),
         .allowClear = false,
         .enabled = Delegate<bool()>::CreateLambda([weak, sample]() noexcept {
             const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
             return self && self->Find(sample) != nullptr && self->args_.edits->CanEdit();
         }),
         .accepts = Delegate<bool(AssetId)>::CreateLambda([weak, sample](AssetId clip) noexcept {
             const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
             return self && self->args_.edits != nullptr &&
                    self->args_.edits->CouldUse(clip, sample);
         })});
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    auto followed = args_.cells->Follow(
        box.Value(), Delegate<void()>::CreateLambda(
                         [target = box.Value().Get()]() noexcept { (void)target->Refresh(); }));
    return followed ? ElementResult::Success(Move(box.Value()))
                    : ElementResult::Failure(followed.Error());
}

void AnimationBlendSampleCells::SetSample(
    StringView title, uint32 sample, const Delegate<void(AnimationBlendSample&)>& change) noexcept {
    if (args_.edits == nullptr) {
        return;
    }

    (void)args_.edits->Edit(
        title, AnimationBlendDraftEdit::CreateLambda([&](AnimationBlendDraft& draft) noexcept {
            if (sample >= draft.Samples().Size()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            AnimationBlendSample value = draft.Samples()[sample];
            change.Execute(value);
            return draft.SetSample(sample, value);
        }));
    if (args_.cells != nullptr) {
        args_.cells->Refresh();
    }
}

AnimationBlendSampleCells::ElementResult
AnimationBlendSampleCells::MakeRateScale(uint32 sample, Allocator& allocator,
                                         const InspectorRowUi& ui) noexcept {
    using namespace animation_blend_sample_cells;
    const WeakPtr<AnimationBlendSampleCells> weak = WeakFromThis();
    return args_.cells->MakeNumber(
        allocator, ui,
        {.read = Delegate<Optional<double>()>::CreateLambda(
             [weak, sample]() noexcept -> Optional<double> {
                 const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
                 const AnimationBlendSample* const value = self ? self->Find(sample) : nullptr;
                 return value != nullptr ? Optional<double>(static_cast<double>(value->rateScale))
                                         : Optional<double>();
             }),
         .write = Delegate<void(double)>::CreateLambda([weak, sample](double value) noexcept {
             if (const SharedPtr<AnimationBlendSampleCells> self = weak.Lock()) {
                 self->SetSample(SetRateScaleTitle, sample,
                                 Delegate<void(AnimationBlendSample&)>::CreateLambda(
                                     [value](AnimationBlendSample& target) noexcept {
                                         target.rateScale = static_cast<float>(value);
                                     }));
             }
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
             return self && self->args_.edits != nullptr && self->args_.edits->CanEdit();
         }),
         .slider = Delegate<Optional<InspectorSliderRange>()>::CreateLambda(
             []() noexcept { return Optional<InspectorSliderRange>(RateScaleSlider); })});
}

AnimationBlendSampleCells::ElementResult
AnimationBlendSampleCells::MakeSingleFrame(uint32 sample, Allocator& allocator,
                                           const InspectorRowUi& ui) noexcept {
    using namespace animation_blend_sample_cells;
    const WeakPtr<AnimationBlendSampleCells> weak = WeakFromThis();
    auto check = args_.cells->MakeCheck(
        allocator, ui,
        {.read =
             Delegate<Optional<bool>()>::CreateLambda([weak, sample]() noexcept -> Optional<bool> {
                 const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
                 const AnimationBlendSample* const value = self ? self->Find(sample) : nullptr;
                 return value != nullptr ? Optional<bool>(value->useSingleFrame) : Optional<bool>();
             }),
         .write = Delegate<void(bool)>::CreateLambda([weak, sample](bool value) noexcept {
             if (const SharedPtr<AnimationBlendSampleCells> self = weak.Lock()) {
                 self->SetSample(SetSingleFrameTitle, sample,
                                 Delegate<void(AnimationBlendSample&)>::CreateLambda(
                                     [value](AnimationBlendSample& target) noexcept {
                                         target.useSingleFrame = value;
                                     }));
             }
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
             return self && self->args_.edits != nullptr && self->args_.edits->CanEdit();
         })});
    auto frame = args_.cells->MakeNumber(
        allocator, ui,
        {.read = Delegate<Optional<double>()>::CreateLambda(
             [weak, sample]() noexcept -> Optional<double> {
                 const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
                 const AnimationBlendSample* const value = self ? self->Find(sample) : nullptr;
                 const auto frames = value != nullptr ? self->args_.edits->SampleFrames(sample)
                                                      : Optional<AnimationBlendClipFrames>();
                 return frames && math::IsFinite(value->singleFrameTime)
                            ? Optional<double>(math::Floor(
                                  static_cast<double>(value->singleFrameTime) * frames->rate + 0.5))
                            : Optional<double>();
             }),
         .write = Delegate<void(double)>::CreateLambda([weak, sample](double value) noexcept {
             const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
             const auto frames = self && self->args_.edits != nullptr
                                     ? self->args_.edits->SampleFrames(sample)
                                     : Optional<AnimationBlendClipFrames>();
             if (!frames) {
                 return;
             }

             // 마지막 프레임은 반올림 때문에 끝을 조금 넘을 수 있다.
             const double number = math::Clamp(value, 0.0, static_cast<double>(frames->last));
             const double time = math::Min(number / frames->rate, frames->length);
             self->SetSample(SetSingleFrameTitle, sample,
                             Delegate<void(AnimationBlendSample&)>::CreateLambda(
                                 [time](AnimationBlendSample& target) noexcept {
                                     target.singleFrameTime = static_cast<float>(time);
                                 }));
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak, sample]() noexcept {
             const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
             const AnimationBlendSample* const value = self ? self->Find(sample) : nullptr;
             return value != nullptr && value->useSingleFrame && self->args_.edits->CanEdit();
         }),
         .slider = Delegate<Optional<InspectorSliderRange>()>::CreateLambda(
             [weak, sample]() noexcept -> Optional<InspectorSliderRange> {
                 const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
                 const auto frames = self && self->args_.edits != nullptr
                                         ? self->args_.edits->SampleFrames(sample)
                                         : Optional<AnimationBlendClipFrames>();
                 return frames ? Optional<InspectorSliderRange>(InspectorSliderRange{
                                     0.0, static_cast<double>(math::Max(frames->last, 1))})
                               : Optional<InspectorSliderRange>();
             }),
         .toolTip = Delegate<Text()>::CreateLambda([weak, sample]() noexcept {
             const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
             const AnimationBlendSample* const value = self ? self->Find(sample) : nullptr;
             const auto frames = value != nullptr ? self->args_.edits->SampleFrames(sample)
                                                  : Optional<AnimationBlendClipFrames>();
             return frames ? FrameTimeText.Format(
                                 {{"Time", static_cast<double>(value->singleFrameTime)},
                                  {"Length", frames->length}})
                           : Text(SingleFrameToolTip);
         }),
         .isInteger = true});
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    if (!check || !frame || !line) {
        return ElementResult::Failure(!check   ? check.Error()
                                      : !frame ? frame.Error()
                                               : line.Error());
    }

    auto placed =
        line.Value()->TryAddSlot(check.Value(), {.alignment = ui::StackAlignment::Center});
    if (placed) {
        placed = line.Value()->TryAddSlot(frame.Value(), {.rule = ui::StackSizeRule::Fill,
                                                          .before = CellGap,
                                                          .alignment = ui::StackAlignment::Center});
    }

    return placed ? ElementResult::Success(Move(line.Value()))
                  : ElementResult::Failure(placed.Error());
}

AnimationBlendSampleCells::ElementResult
AnimationBlendSampleCells::MakeIncludeInAnalyzeAll(uint32 sample, Allocator& allocator,
                                                   const InspectorRowUi& ui) noexcept {
    using namespace animation_blend_sample_cells;
    const WeakPtr<AnimationBlendSampleCells> weak = WeakFromThis();
    return args_.cells->MakeCheck(
        allocator, ui,
        {.read =
             Delegate<Optional<bool>()>::CreateLambda([weak, sample]() noexcept -> Optional<bool> {
                 const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
                 const AnimationBlendSample* const value = self ? self->Find(sample) : nullptr;
                 return value != nullptr ? Optional<bool>(value->includeInAnalyzeAll)
                                         : Optional<bool>();
             }),
         .write = Delegate<void(bool)>::CreateLambda([weak, sample](bool value) noexcept {
             if (const SharedPtr<AnimationBlendSampleCells> self = weak.Lock()) {
                 self->SetSample(SetIncludeTitle, sample,
                                 Delegate<void(AnimationBlendSample&)>::CreateLambda(
                                     [value](AnimationBlendSample& target) noexcept {
                                         target.includeInAnalyzeAll = value;
                                     }));
             }
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
             return self && self->args_.edits != nullptr && self->args_.edits->CanEdit();
         })});
}

Text AnimationBlendSampleCells::MeasuredText(uint32 sample, uint32 axis) const noexcept {
    using namespace animation_blend_sample_cells;
    if (args_.edits == nullptr || !args_.analyzer->UsesAnalysis(axis)) {
        return Text(NotAnalyzedText);
    }

    const auto value = args_.analyzer->Measure(sample, axis);
    return value ? MeasuredValueText.Format({{"Value", static_cast<double>(value.Value())}})
                 : AnimationBlendMeasureErrorText(value.Error());
}

AnimationBlendSampleCells::ElementResult
AnimationBlendSampleCells::MakeMeasured(AnimationBlendSampleRow row, uint32 sample,
                                        Allocator& allocator, const InspectorRowUi& ui,
                                        Delegate<void()>&& onRun) noexcept {
    using namespace animation_blend_sample_cells;
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto after = SharedPtr<Delegate<void()>>::TryMake(allocator_, Move(onRun));
    if (!line || !after) {
        return ElementResult::Failure(!line ? line.Error() : after.Error());
    }

    const WeakPtr<AnimationBlendSampleCells> weak = WeakFromThis();
    for (uint32 axis = 0; axis < AnimationBlendMaxAxes; ++axis) {
        if (!HasRow(axis == 0 ? Row::Horizontal : Row::Vertical)) {
            continue;
        }

        ElementResult cell = ElementResult::Failure(ErrorCode::NotReady);
        if (row == Row::Duplicate) {
            cell = args_.cells->MakeText(
                allocator, ui, Delegate<Text()>::CreateLambda([weak, sample, axis]() noexcept {
                    const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
                    return self ? self->MeasuredText(sample, axis) : Text();
                }));
        } else {
            cell = args_.cells->MakeButton(
                allocator, ui,
                {.text = Delegate<Text()>::CreateLambda([weak, axis]() noexcept {
                     const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
                     if (!self || self->args_.edits == nullptr ||
                         !self->args_.analyzer->UsesAnalysis(axis)) {
                         return Text(NotAnalyzedText);
                     }

                     return SetAxisText.Format(
                         {{"Axis", AnimationBlendAxisTitle(*self->args_.edits, axis)}});
                 }),
                 .toolTip = Delegate<Text()>::CreateLambda([weak, sample, axis]() noexcept {
                     const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
                     if (!self || self->args_.edits == nullptr) {
                         return Text();
                     }

                     Text title = AnimationBlendAxisTitle(*self->args_.edits, axis);
                     if (!self->args_.analyzer->UsesAnalysis(axis)) {
                         return NotAnalyzedToolTip.Format({{"Axis", Move(title)}});
                     }

                     const auto value = self->args_.analyzer->Measure(sample, axis);
                     return value ? SetAxisToolTip.Format(
                                        {{"Axis", Move(title)},
                                         {"Value", static_cast<double>(value.Value())}})
                                  : AnimationBlendMeasureErrorText(value.Error());
                 }),
                 .enabled = Delegate<bool()>::CreateLambda([weak, sample, axis]() noexcept {
                     const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
                     return self && self->args_.edits != nullptr &&
                            self->args_.analyzer->WouldMove(sample, axis);
                 }),
                 .run = Delegate<void()>::CreateLambda(
                     [weak, after = after.Value(), sample, axis]() noexcept {
                         const SharedPtr<AnimationBlendSampleCells> self = weak.Lock();
                         if (self && self->args_.edits != nullptr) {
                             (void)self->args_.analyzer->MoveSample(sample, axis);
                             after->ExecuteIfBound();
                         }
                     })});
        }

        auto placed =
            cell ? line.Value()->TryAddSlot(cell.Value(), {.rule = ui::StackSizeRule::Fill,
                                                           .before = axis == 0 ? 0.0f : CellGap,
                                                           .alignment = ui::StackAlignment::Center})
                 : Result<void>::Failure(cell.Error());
        if (!placed) {
            return ElementResult::Failure(placed.Error());
        }
    }

    return ElementResult::Success(Move(line.Value()));
}

} // namespace rocks::editor
