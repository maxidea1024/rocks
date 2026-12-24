#include <UiFramework/Controls/CheckBox.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCheckBox{"UiFramework.CheckBox"};

bool IsValidCheckState(CheckState state) noexcept {
    return state == CheckState::Unchecked || state == CheckState::Checked ||
           state == CheckState::Indeterminate;
}

} // namespace

CheckBox::CheckBox(Allocator& allocator) noexcept
    : Button(allocator), checkThemeAllocator_(allocator), checkThemeName_(allocator),
      state_(*this, CheckState::Unchecked) {
    // 상자는 CheckBoxStyle로 그리므로 버튼 brush·여백은 쓰지 않는다.
    (void)SetStyle(ButtonStyle{});
    UpdateBoxPadding();
    // 상자 오른쪽 내용은 세로 가운데다(UE SCheckBox 내용 슬롯 VAlign_Center, 558행).
    SetContentAlignment(StackAlignment::Fill, StackAlignment::Center);
}

Result<void> CheckBox::SetCheckBoxStyle(const CheckBoxStyle& style) noexcept {
    auto applied = ApplyCheckBoxStyle(style);
    if (applied) {
        checkStyleExplicit_ = true;
        checkThemeName_.Clear();
        checkThemeFallback_ = nullptr;
    }

    return applied;
}

Result<void> CheckBox::SetThemeCheckBoxStyle(StringView name,
                                             CheckBoxStyleSource fallback) noexcept {
    if (name.IsEmpty() || !fallback) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 이름을 먼저 복사해 둔다(넣기가 값 검사를 겸하므로 실패하면 아무것도 바꾸지 않는다). 같은
    // 이름이면 복사하지 않는다.
    const bool sameName = checkThemeFallback_ && checkThemeName_.View() == name;
    String copied(checkThemeAllocator_);
    if (!sameName) {
        if (auto assigned = copied.TryAssign(name); !assigned) {
            return assigned;
        }
    }

    auto applied = ApplyCheckBoxStyle(FindStyle<CheckBoxStyle>(name, fallback()));
    if (applied) {
        checkStyleExplicit_ = false;
        if (!sameName) {
            checkThemeName_ = Move(copied);
        }

        checkThemeFallback_ = fallback;
    }

    return applied;
}

void CheckBox::ApplyStyles(const UiHostServices& host) noexcept {
    if (checkThemeFallback_) {
        const CheckBoxStyle* style = host.FindStyle<CheckBoxStyle>(checkThemeName_.View());
        if (auto applied = ApplyCheckBoxStyle(style ? *style : checkThemeFallback_()); !applied) {
            Log::Warning(LogCheckBox, "The '{Name}' check box style could not be applied: {Error}",
                         checkThemeName_.View(), ErrorCodeName(applied.Error()));
        }

        return;
    }

    // 활성 집합에 키가 없으면 내장 기본값이다(20.11절).
    if (!checkStyleExplicit_) {
        const CheckBoxStyle* style = host.FindStyle<CheckBoxStyle>(CheckBoxStyleName);
        (void)ApplyCheckBoxStyle(style ? *style : DefaultCheckBoxStyle());
    }
}

Result<void> CheckBox::ApplyCheckBoxStyle(const CheckBoxStyle& style) noexcept {
    const auto validSize = [](Vec2 size) noexcept {
        return size.IsFinite() && size.x > 0 && size.y > 0;
    };
    const auto validPadding = [](Vec4 padding) noexcept {
        return padding.IsFinite() && padding.x >= 0 && padding.y >= 0 && padding.z >= 0 &&
               padding.w >= 0;
    };
    const ColorRef colors[] = {style.foreground,
                               style.hoveredForeground,
                               style.pressedForeground,
                               style.checkedForeground,
                               style.checkedHoveredForeground,
                               style.checkedPressedForeground,
                               style.undeterminedForeground,
                               style.borderBackgroundColor};
    for (const ColorRef& color : colors) {
        if (!color.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const StyleBrush* brushes[] = {
        &style.background,        &style.backgroundHovered,        &style.backgroundPressed,
        &style.uncheckedImage,    &style.uncheckedHoveredImage,    &style.uncheckedPressedImage,
        &style.checkedImage,      &style.checkedHoveredImage,      &style.checkedPressedImage,
        &style.undeterminedImage, &style.undeterminedHoveredImage, &style.undeterminedPressedImage};
    for (const StyleBrush* brush : brushes) {
        if (!brush->Resolve(DefaultThemeColors(), {}).IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!validSize(style.boxSize) || !validPadding(style.padding) ||
        (style.type != CheckBoxType::CheckBox && style.type != CheckBoxType::ToggleButton)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (checkStyle_ != style) {
        checkStyle_ = style;
        InvalidatePaint();
        UpdateBoxPadding();
    }

    return Result<void>::Success();
}

const CheckBoxStyle& CheckBox::GetCheckBoxStyle() const noexcept {
    return checkStyle_;
}

Result<void> CheckBox::AddLabel(const SharedPtr<Element>& label) noexcept {
    if (!label) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto placed = label->SetSlotPlacement({.padding = {CheckBoxLabelGap, 0.0f, 0.0f, 0.0f}});
        !placed) {
        return placed;
    }

    label->SetVisibility(Visibility::HitTestInvisible);
    return TryAddChild(label);
}

void CheckBox::UpdateBoxPadding() noexcept {
    // 여백·상자 크기는 ApplyCheckBoxStyle이 검사했으므로(기본 스타일도 유효) 설정은 실패하지
    // 않는다.
    const Vec4 padding = checkStyle_.padding;
    if (checkStyle_.type == CheckBoxType::ToggleButton) {
        // 토글: 상태 이미지가 바탕이고 내용은 사방 여백 안이다(UE SBorder Padding).
        (void)SetDerivedPadding(padding);
        SetDesiredSize({});
        return;
    }

    (void)SetDerivedPadding({checkStyle_.boxSize.x + padding.x, padding.y, padding.z, padding.w});
    SetDesiredSize(checkStyle_.boxSize);
}

const StyleBrush& CheckBox::CurrentStateImage() const noexcept {
    // UE SCheckBox::OnGetCheckImage(335–356행): 상태 × 눌림 > 올림 > 보통.
    const bool pressed = IsPressed();
    const bool hovered = IsHovered();
    switch (state_.Get()) {
    case CheckState::Checked:
        return pressed   ? checkStyle_.checkedPressedImage
               : hovered ? checkStyle_.checkedHoveredImage
                         : checkStyle_.checkedImage;
    case CheckState::Unchecked:
        return pressed   ? checkStyle_.uncheckedPressedImage
               : hovered ? checkStyle_.uncheckedHoveredImage
                         : checkStyle_.uncheckedImage;
    default:
        return pressed   ? checkStyle_.undeterminedPressedImage
               : hovered ? checkStyle_.undeterminedHoveredImage
                         : checkStyle_.undeterminedImage;
    }
}

ColorRef CheckBox::GetForegroundColor() const noexcept {
    // 사용자가 정한 전경색이 있으면 그것이다(UE ForegroundColorOverride가 UseStyle이 아닐 때,
    // SCheckBox.cpp 310–326행). Button 생성자가 기본값을 ColorSource::Style(UseStyle)로 둔다.
    const ColorRef assigned = Element::GetForegroundColor();
    if (assigned.source != ColorSource::Style) {
        return assigned;
    }

    // UE SCheckBox::GetForegroundColor: 상태(체크·미정·보통)와 눌림·올림에 따른 스타일 색이다.
    if (state_.Get() == CheckState::Indeterminate) {
        return checkStyle_.undeterminedForeground;
    }

    const bool checked = state_.Get() == CheckState::Checked;
    if (IsPressed()) {
        return checked ? checkStyle_.checkedPressedForeground : checkStyle_.pressedForeground;
    }

    if (IsHovered()) {
        return checked ? checkStyle_.checkedHoveredForeground : checkStyle_.hoveredForeground;
    }

    return checked ? checkStyle_.checkedForeground : checkStyle_.foreground;
}

CheckState CheckBox::GetState() const noexcept {
    return state_.Get();
}

Result<void> CheckBox::SetState(CheckState state) noexcept {
    if (!IsValidCheckState(state)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    stateGetter_.Unbind();
    state_.Set(state);
    return Result<void>::Success();
}

void CheckBox::BindState(Delegate<CheckState()>&& getter) noexcept {
    if (!getter.IsBound()) {
        stateGetter_.Unbind();
        state_.Set(state_.Get());
        return;
    }

    // 사용자 getter는 멤버에 두고 속성에는 이 요소를 가리키는 getter를 건다(값을 거른다).
    stateGetter_ = Move(getter);
    invalidStateLogged_ = false;
    state_.Assign(
        Delegate<CheckState()>::CreateLambda([this]() noexcept { return EvaluateBoundState(); }));
}

CheckState CheckBox::EvaluateBoundState() noexcept {
    const CheckState state = stateGetter_.Execute();
    if (IsValidCheckState(state)) {
        return state;
    }

    if (!invalidStateLogged_) {
        invalidStateLogged_ = true;
        Log::Error(LogCheckBox, "Bound check state getter returned invalid value {Value}",
                   static_cast<uint32>(state));
    }

    return CheckState::Indeterminate;
}

void CheckBox::SetOnChanged(Delegate<void(CheckState)>&& callback) noexcept {
    onChanged_ = Move(callback);
}

Result<void> CheckBox::OnPaint(PaintList& list, int32 layer) const noexcept {
    const auto& geometry = GetGeometry();
    const StyleColorContext context = list.ColorContext();
    if (checkStyle_.type == CheckBoxType::ToggleButton) {
        // 토글: 상태 이미지를 요소 전체(버튼 바탕)에 바탕 tint로 그린다(UE SBorder BorderImage·
        // BorderBackgroundColor — SCheckBox.cpp 578–585행).
        const StyleBrush& image = CurrentStateImage();
        if (image.mode == BrushMode::None) {
            return Result<void>::Success();
        }

        const LinearColor tint =
            checkStyle_.borderBackgroundColor.Resolve(list.Theme(), context) * CurrentColor();
        return list.TryAddBrush(geometry, image.Resolve(list.Theme(), context), tint, layer);
    }

    const Vec2 boxSize = checkStyle_.boxSize;
    const float top = (geometry.size.y - boxSize.y) * 0.5f;
    const auto box = geometry.MakeChild(boxSize, {1, 0, 0, 1, 0, top}, {}, {});
    const StyleBrush& background = IsPressed()   ? checkStyle_.backgroundPressed
                                   : IsHovered() ? checkStyle_.backgroundHovered
                                                 : checkStyle_.background;
    if (background.mode != BrushMode::None) {
        auto painted =
            list.TryAddBrush(box, background.Resolve(list.Theme(), context), CurrentColor(), layer);
        if (!painted) {
            return painted;
        }
    }

    // 표시는 상태별 이미지(UE CheckedImage 등 — 해제 이미지도, 라디오 RadioOff)를 상자 전체에
    // 그리고, 색은 이미지 tint x 전경색이다(UE 표시 SImage ColorAndOpacity(UseForeground()) —
    // SCheckBox.cpp 556행).
    const StyleBrush& mark = CurrentStateImage();
    if (mark.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(box, mark.Resolve(list.Theme(), context),
                            context.foreground * CurrentColor(), layer);
}

void CheckBox::OnActivated() noexcept {
    const CheckState next =
        state_.Get() == CheckState::Checked ? CheckState::Unchecked : CheckState::Checked;
    if (state_.IsBound()) {
        // 묶인 상태는 모델이 정한다 — 바뀔 값만 알린다(UE SCheckBox ToggleCheckedState).
        onChanged_.ExecuteIfBound(next);
        return;
    }

    (void)SetState(next);
    onChanged_.ExecuteIfBound(next);
}

AccessibleRole CheckBox::GetAccessibleRole() const noexcept {
    return AccessibleRole::CheckBox;
}

AccessibleActions CheckBox::GetAccessibleActions() const noexcept {
    return AccessibleActions(AccessibleAction::Toggle);
}

AccessibleState CheckBox::GetAccessibleState() const noexcept {
    AccessibleState state;
    state.checked = state_.Get() == CheckState::Checked     ? AccessibleCheck::Checked
                    : state_.Get() == CheckState::Unchecked ? AccessibleCheck::Unchecked
                                                            : AccessibleCheck::Mixed;
    return state;
}

} // namespace rocks::ui
