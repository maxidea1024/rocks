#include <UiFramework/Text/PlainLabel.h>
#include "SegmentButton.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/UniformGrid.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogSegmentedControl{"UiFramework.SegmentedControl"};

bool Contains(Span<const uint64> values, uint64 value) noexcept {
    for (uint64 candidate : values) {
        if (candidate == value) {
            return true;
        }
    }

    return false;
}

} // namespace

SegmentedControl::SegmentedControl(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)),
      style_(DefaultSegmentedControlStyle()), entries_(allocator), values_(allocator) {
}

SegmentedControl::~SegmentedControl() noexcept = default;

void SegmentedControl::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    if (!frame_) {
        return;
    }

    Result<void> applied = Result<void>::Success();
    const float spacing = host.Metric(SegmentedControlIconTextSpacingMetric);
    if (spacing != iconTextSpacing_) {
        applied = ApplyIconTextSpacing(spacing);
    }

    if (applied && !styleExplicit_) {
        const SegmentedControlStyle* found =
            host.FindStyle<SegmentedControlStyle>(SegmentedControlStyleName);
        SegmentedControlStyle next = found ? *found : DefaultSegmentedControlStyle();
        if (fontSize_ > 0) {
            next.text.font.size = fontSize_;
        }

        if (!(next == style_)) {
            applied = ApplyStyleValue(next);
        }
    }

    if (!applied) {
        Log::Warning(LogSegmentedControl,
                     "The segmented control theme values could not be applied: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

Result<void> SegmentedControl::ApplyStyleValue(const SegmentedControlStyle& style) noexcept {
    // UE RebuildChildren과 같은 자리: 칸 여백은 UniformPadding(오른쪽 0), 바탕 오른쪽 여백.
    Vec4 cellPadding = style.uniformPadding;
    cellPadding.z = 0;
    auto applied = grid_->SetCellPadding(cellPadding);
    if (applied) {
        applied = frame_->SetPadding({0, 0, style.uniformPadding.z, 0});
    }

    if (applied) {
        applied = frame_->SetStyleBrush(style.background);
    }

    const usize count = entries_.Size();
    for (usize i = 0; applied && i < count; ++i) {
        const CheckBoxStyle& check = i == 0           ? style.first
                                     : i + 1 == count ? style.last
                                                      : style.control;
        applied = entries_[i].button->SetCheckBoxStyle(check);
    }

    if (!applied) {
        return applied;
    }

    style_ = style;
    InvalidateLayout();
    InvalidatePaint();
    return Result<void>::Success();
}

Result<void> SegmentedControl::ApplyIconTextSpacing(float spacing) noexcept {
    for (const Entry& entry : entries_) {
        if (!entry.row || !entry.label) {
            continue;
        }

        const StackSlot* slot = entry.row->FindSlotLayout(*entry.label);
        if (!slot) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        StackSlot next = *slot;
        next.before = spacing;
        if (auto set = entry.row->SetSlotLayout(*entry.label, next); !set) {
            return set;
        }
    }

    iconTextSpacing_ = spacing;
    return Result<void>::Success();
}

Result<void> SegmentedControl::Initialize(Args&& args) noexcept {
    if (frame_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || args.options.IsEmpty() || !math::IsFinite(args.fontSize) || args.fontSize < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize i = 0; i < args.options.Size(); ++i) {
        for (usize j = i + 1; j < args.options.Size(); ++j) {
            if (args.options[i].value == args.options[j].value) {
                Log::Warning(LogSegmentedControl, "Segment value {Value} is used twice",
                             args.options[i].value);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    multi_ = args.multiSelect;
    allowEmpty_ = args.allowEmpty;
    styleExplicit_ = args.style.HasValue();
    style_ = args.style ? *args.style
                        : FindStyle<SegmentedControlStyle>(SegmentedControlStyleName,
                                                           DefaultSegmentedControlStyle());
    fontSize_ = args.fontSize;
    if (fontSize_ > 0) {
        style_.text.font.size = fontSize_;
    }

    iconTextSpacing_ = FindMetric(SegmentedControlIconTextSpacingMetric);

    auto frame = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto grid = SharedPtr<UniformGrid>::TryMake(allocator_, allocator_);
    if (!frame || !grid) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // UE RebuildChildren: 칸 여백은 UniformPadding(오른쪽 0), 바탕 오른쪽 여백이 마지막 칸 오른쪽을
    // 채운다.
    Vec4 cellPadding = style_.uniformPadding;
    cellPadding.z = 0;
    auto built = grid.Value()->SetCellPadding(cellPadding);
    if (built) {
        built = frame.Value()->Construct(
            {.content = grid.Value(), .padding = {0, 0, style_.uniformPadding.z, 0}});
    }

    if (built) {
        built = frame.Value()->SetStyleBrush(style_.background);
    }

    if (built) {
        built = TryAddChild(frame.Value());
    }

    if (!built) {
        return built;
    }

    frame_ = frame.Value();
    grid_ = grid.Value();
    const uint32 perLine = args.maxSegmentsPerLine;
    for (usize i = 0; built && i < args.options.Size(); ++i) {
        built = MakeSegment(args.options[i], i, args.options.Size());
        if (built) {
            const auto column = static_cast<uint32>(perLine > 0 ? i % perLine : i);
            const auto row = static_cast<uint32>(perLine > 0 ? i / perLine : 0);
            built = grid_->TryAddSlot(entries_[i].button, row, column);
        }
    }

    if (!built) {
        return built;
    }

    Span<const uint64> initial = args.initial;
    if (!multi_ && initial.Size() > 1) {
        initial = initial.Slice(0, 1);
    }

    if (initial.IsEmpty() && !allowEmpty_) {
        const uint64 first = entries_[0].value;
        return SetValues(Span<const uint64>(&first, 1));
    }

    return SetValues(initial);
}

Result<void> SegmentedControl::MakeSegment(const SegmentOption& option, usize index,
                                           usize count) noexcept {
    Entry entry(allocator_);
    entry.value = option.value;
    entry.visible = option.visible;
    auto tip = entry.toolTip.TryAssign(option.toolTip);
    auto button = SharedPtr<SegmentButton>::TryMake(allocator_, allocator_, !multi_);
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto label =
        MakePlainLabel(allocator_, shaper_, Text::FromValue(option.text), style_.text.font.size);
    if (!tip || !button || !row || !label) {
        return Result<void>::Failure(!tip     ? tip.Error()
                                     : !label ? label.Error()
                                              : ErrorCode::OutOfMemory);
    }

    label.Value()->SetVisibility(option.text.IsEmpty() ? Visibility::Collapsed
                                                       : Visibility::HitTestInvisible);
    SharedPtr<Frame> icon;
    if (option.icon) {
        auto made = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        if (!made ||
            !made.Value()->SetStyleBrush(StyleBrush::SvgForeground(*option.icon, icons::Icon16))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        made.Value()->SetDesiredSize(icons::Icon16);
        made.Value()->SetVisibility(Visibility::HitTestInvisible);
        icon = made.Value();
    }

    const bool spaced = icon && !option.text.IsEmpty();
    StackSlot textSlot = Auto;
    textSlot.before = spaced ? iconTextSpacing_ : 0.0f;
    StackPanel::SlotArgs slots[2] = {
        {.align = StackAlignment::Center, .content = icon},
        {.size = textSlot, .align = StackAlignment::Center, .content = label.Value()}};
    auto built =
        row.Value()->Construct({.slots = icon ? Span<const StackPanel::SlotArgs>(slots, 2)
                                              : Span<const StackPanel::SlotArgs>(slots + 1, 1)});
    const CheckBoxStyle& check = index == 0           ? style_.first
                                 : index + 1 == count ? style_.last
                                                      : style_.control;
    if (built) {
        built = button.Value()->SetCheckBoxStyle(check);
    }

    if (built) {
        built = button.Value()->Construct({.content = row.Value(),
                                           .horizontalAlignment = option.horizontalAlignment,
                                           .verticalAlignment = StackAlignment::Center});
    }

    if (built && !entry.toolTip.IsEmpty()) {
        built = button.Value()->SetToolTipFactory(ToolTipFactory::CreateLambda(
            [this, index]() noexcept { return MakeSegmentToolTip(index); }));
    }

    if (!built) {
        return built;
    }

    if (spaced) {
        entry.row = row.Value().Get();
        entry.label = label.Value().Get();
    }

    button.Value()->SetVisibility(option.visible ? Visibility::Visible : Visibility::Collapsed);
    CheckBox* raw = button.Value().Get();
    button.Value()->SetOnChanged(
        Delegate<void(CheckState)>::CreateLambda([this, index, raw](CheckState state) noexcept {
            // 수정키는 누른 사용자의 것이다(키보드 활성도 같은 규칙).
            const Application* app = Application::Find(*this);
            const uint32 user = raw->ActivatingUser();
            const bool modifier =
                multi_ && app && (app->IsShiftDown(user) || app->IsControlDown(user));
            // 누른 칸이 키보드 자리가 된다(이어서 ←·→가 그 칸에서 옮긴다).
            focus_ = index;
            Commit(index, state, modifier);
        }));
    entry.button = button.Value();
    return entries_.TryPushBack(Move(entry));
}

usize SegmentedControl::IndexOf(uint64 value) const noexcept {
    for (usize i = 0; i < entries_.Size(); ++i) {
        if (entries_[i].value == value) {
            return i;
        }
    }

    return IndexNone;
}

void SegmentedControl::Commit(usize index, CheckState state, bool modifier) noexcept {
    if (index >= entries_.Size()) {
        return;
    }

    const uint64 value = entries_[index].value;
    const bool checked = state == CheckState::Checked;
    Array<uint64> previous(allocator_);
    Array<uint64> next(allocator_);
    if (!previous.TryAppend(values_.View()) || !next.TryAppend(values_.View())) {
        Log::Warning(LogSegmentedControl, "The segment selection could not be copied");
        SyncChecks();
        return;
    }

    // 마지막 하나는 끄지 못한다(allowEmpty면 여럿 고름에서 수정키로만 — UE CommitValue 499–506행).
    if (!checked && next.Size() == 1 && next[0] == value && !(allowEmpty_ && modifier)) {
        SyncChecks();
        return;
    }

    if (modifier) {
        if (checked && !Contains(next.View(), value)) {
            if (!next.TryPushBack(value)) {
                Log::Warning(LogSegmentedControl, "Segment value {Value} could not be added",
                             value);
                SyncChecks();
                return;
            }
        } else if (!checked) {
            for (usize i = 0; i < next.Size(); ++i) {
                if (next[i] == value) {
                    // 범위 안 자리다 — 실패하지 않는다.
                    (void)next.TryRemoveAt(i);
                    break;
                }
            }
        }
    } else {
        next.Clear();
        if (!next.TryPushBack(value)) {
            Log::Warning(LogSegmentedControl, "Segment value {Value} could not be selected", value);
            SyncChecks();
            return;
        }
    }

    // 알림용 사본(빠진 값·들어온 값·최종 집합)을 먼저 만든다 — 콜백이 SetValues로 멤버 배열을
    // 바꿔도 반복자·Span이 낡지 않는다.
    Array<uint64> removed(allocator_);
    Array<uint64> added(allocator_);
    Array<uint64> latest(allocator_);
    bool copied = static_cast<bool>(latest.TryAppend(next.View()));
    for (usize i = 0; copied && i < previous.Size(); ++i) {
        if (!Contains(next.View(), previous[i])) {
            copied = static_cast<bool>(removed.TryPushBack(previous[i]));
        }
    }

    for (usize i = 0; copied && i < next.Size(); ++i) {
        if (!Contains(previous.View(), next[i])) {
            copied = static_cast<bool>(added.TryPushBack(next[i]));
        }
    }

    values_ = Move(next);
    SyncChecks();
    if (!copied) {
        Log::Warning(LogSegmentedControl, "The segment change could not be reported");
        return;
    }

    if (removed.IsEmpty() && added.IsEmpty()) {
        return;
    }

    // 실제로 바뀐 값만 정확한 상태로 알린다(빠진 값 Unchecked, 들어온 값 Checked).
    for (uint64 old : removed) {
        onValueChecked_.ExecuteIfBound(old, CheckState::Unchecked);
    }

    for (uint64 now : added) {
        onValueChecked_.ExecuteIfBound(now, CheckState::Checked);
    }

    if (!modifier) {
        onValueChanged_.ExecuteIfBound(value);
    }

    onValuesChanged_.ExecuteIfBound(latest.View());
}

void SegmentedControl::SyncChecks() noexcept {
    for (Entry& entry : entries_) {
        const CheckState state =
            Contains(values_.View(), entry.value) ? CheckState::Checked : CheckState::Unchecked;
        if (entry.button->GetState() == state) {
            continue;
        }

        if (auto set = entry.button->SetState(state); !set) {
            Log::Warning(LogSegmentedControl, "Segment {Value} could not show its state: {Error}",
                         entry.value, ErrorCodeName(set.Error()));
        }
    }

    InvalidatePaint();
}

void SegmentedControl::SyncFocus() noexcept {
    // 키보드 자리는 첫 고른 칸이고, 없으면 첫 보이는 칸이다.
    const usize chosen = values_.IsEmpty() ? IndexNone : IndexOf(values_[0]);
    if (chosen != IndexNone) {
        focus_ = chosen;
        return;
    }

    for (usize i = 0; i < entries_.Size(); ++i) {
        if (entries_[i].visible) {
            focus_ = i;
            return;
        }
    }

    focus_ = 0;
}

Optional<uint64> SegmentedControl::Value() const noexcept {
    return values_.IsEmpty() ? Optional<uint64>{} : Optional<uint64>(values_[0]);
}

Span<const uint64> SegmentedControl::Values() const noexcept {
    return values_.View();
}

bool SegmentedControl::HasValue(uint64 value) const noexcept {
    return Contains(values_.View(), value);
}

Result<void> SegmentedControl::SetValues(Span<const uint64> values) noexcept {
    if ((values.IsEmpty() && !allowEmpty_) || (!multi_ && values.Size() > 1)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint64> next(allocator_);
    for (uint64 value : values) {
        if (IndexOf(value) == IndexNone) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!Contains(next.View(), value)) {
            auto added = next.TryPushBack(value);
            if (!added) {
                return added;
            }
        }
    }

    values_ = Move(next);
    SyncChecks();
    SyncFocus();
    return Result<void>::Success();
}

void SegmentedControl::SetOnValueChanged(ValueHandler&& handler) noexcept {
    onValueChanged_ = Move(handler);
}

void SegmentedControl::SetOnValuesChanged(ValuesHandler&& handler) noexcept {
    onValuesChanged_ = Move(handler);
}

void SegmentedControl::SetOnValueChecked(CheckedHandler&& handler) noexcept {
    onValueChecked_ = Move(handler);
}

usize SegmentedControl::SegmentCount() const noexcept {
    return entries_.Size();
}

CheckBox* SegmentedControl::Segment(usize index) const noexcept {
    return index < entries_.Size() ? entries_[index].button.Get() : nullptr;
}

usize SegmentedControl::FocusedSegment() const noexcept {
    return focus_;
}

Result<SharedPtr<Element>> SegmentedControl::MakeSegmentToolTip(usize index) noexcept {
    if (index >= entries_.Size() || entries_[index].toolTip.IsEmpty()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    auto label =
        MakePlainLabel(allocator_, shaper_, Text::FromValue(entries_[index].toolTip.View()),
                       ToolTipTextSize(*this));
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!label || !tip) {
        return Result<SharedPtr<Element>>::Failure(!label ? label.Error() : tip.Error());
    }

    auto built = tip.Value()->Construct({.text = label.Value()});
    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<Element>>::Success(tip.Value());
}

Vec2 SegmentedControl::ComputeDesiredSize(float) const noexcept {
    return frame_ ? frame_->SlotDesiredSize() : Vec2{};
}

Result<void> SegmentedControl::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!frame_) {
        return Result<void>::Success();
    }

    return frame_->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}));
}

bool SegmentedControl::SupportsKeyboardFocus() const noexcept {
    return true;
}

KeyReply SegmentedControl::OnKeyEvent(const KeyEvent& key) noexcept {
    if (key.input.type != input::InputEventType::KeyDown || entries_.IsEmpty()) {
        return Element::OnKeyEvent(key);
    }

    const input::Key pressed = key.input.key;
    if (pressed == input::Key::Left || pressed == input::Key::Right) {
        // 보이는 이웃 칸으로 옮긴다(끝에서 멈춘다).
        const bool forward = pressed == input::Key::Right;
        usize index = focus_ < entries_.Size() ? focus_ : 0;
        for (usize step = 0; step < entries_.Size(); ++step) {
            if ((forward && index + 1 >= entries_.Size()) || (!forward && index == 0)) {
                return KeyReply::Handled();
            }

            index = forward ? index + 1 : index - 1;
            if (entries_[index].visible) {
                break;
            }
        }

        if (!entries_[index].visible) {
            return KeyReply::Handled();
        }

        focus_ = index;
        InvalidatePaint();
        if (!multi_) {
            Commit(index, CheckState::Checked, false);
        }

        return KeyReply::Handled();
    }

    if (multi_ && (pressed == input::Key::Space || pressed == input::Key::Enter) &&
        focus_ < entries_.Size()) {
        const bool modifier = key.chord.shift || key.chord.control;
        const CheckState next =
            HasValue(entries_[focus_].value) ? CheckState::Unchecked : CheckState::Checked;
        Commit(focus_, next, modifier);
        return KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

Result<void> SegmentedControl::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 여럿 고름의 키보드 자리 칸에 초점 외곽선을 그린다(Space가 토글할 칸 — 칸은 초점을 받지
    // 않으므로 컨트롤이 대신 그린다). 하나 고름은 고른 칸이 자리라 컨트롤 외곽선으로 충분하다.
    if (!multi_ || !IsFocusOutlineVisible() || focus_ >= entries_.Size()) {
        return Result<void>::Success();
    }

    const Element& segment = *entries_[focus_].button;
    const StyleBrush* outline = FocusOutlineBrush();
    if (!outline || segment.GetVisibility() == Visibility::Collapsed) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(segment.GetGeometry(),
                            outline->Resolve(list.Theme(), list.ColorContext()),
                            LinearColor(1, 1, 1, 1), layer + 1);
}

Text SegmentedControl::DefaultAccessibleText() const noexcept {
    // 키보드 자리 칸의 툴팁(없으면 비움)을 이름으로 알린다(칸은 초점을 받지 않는다).
    return Text::FromValue(focus_ < entries_.Size() ? entries_[focus_].toolTip.View()
                                                    : StringView{});
}

AccessibleRole SegmentedControl::GetAccessibleRole() const noexcept {
    return multi_ ? AccessibleRole::Group : AccessibleRole::RadioGroup;
}

} // namespace rocks::ui
