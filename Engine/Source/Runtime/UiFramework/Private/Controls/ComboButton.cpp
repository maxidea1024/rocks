#include <Core/Diagnostics/Log.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Controls/ComboButton.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogComboButton{"UiFramework.ComboButton"};

bool IsValidComboPadding(Vec4 padding) noexcept {
    return padding.IsFinite() && padding.x >= 0 && padding.y >= 0 && padding.z >= 0 &&
           padding.w >= 0;
}

} // namespace

ComboButton::ComboButton(Allocator& allocator) noexcept
    : MenuAnchor(allocator), allocator_(allocator), comboStyle_(DefaultComboBoxStyle()),
      comboThemeName_(allocator) {
    // 내용은 세로 가운데다(UE SComboButton 기본 VAlign_Center — SComboButton.h 45행).
    SetContentAlignment(StackAlignment::Fill, StackAlignment::Center);
    SetPlacement(MenuPlacement::ComboBox);
    OpenOnMousePress();
    (void)ApplyComboStyle(comboStyle_);
}

ComboButton::~ComboButton() noexcept = default;

Result<void> ComboButton::Construct(Args&& args) noexcept {
    SetFocusMenuOnOpen(args.focusMenuOnOpen);
    return MenuAnchor::Construct({.content = Move(args.content),
                                  .makeMenu = Move(args.makeMenu),
                                  .onOpening = Move(args.onOpening),
                                  .placement = MenuPlacement::ComboBox,
                                  .common = Move(args.common)});
}

Result<void> ComboButton::SetComboStyle(const ComboBoxStyle& style) noexcept {
    auto applied = ApplyComboStyle(style);
    if (applied) {
        comboStyleExplicit_ = true;
        comboThemeName_.Clear();
        comboThemeFallback_ = nullptr;
    }

    return applied;
}

Result<void> ComboButton::SetThemeComboStyle(StringView name,
                                             ComboBoxStyleSource fallback) noexcept {
    if (name.IsEmpty() || !fallback) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 이름을 먼저 복사해 둔다(넣기가 값 검사를 겸하므로 실패하면 아무것도 바꾸지 않는다). 같은
    // 이름이면 복사하지 않는다.
    const bool sameName = comboThemeFallback_ && comboThemeName_.View() == name;
    String copied(allocator_);
    if (!sameName) {
        if (auto assigned = copied.TryAssign(name); !assigned) {
            return assigned;
        }
    }

    auto applied = ApplyComboStyle(FindStyle<ComboBoxStyle>(name, fallback()));
    if (applied) {
        comboStyleExplicit_ = false;
        if (!sameName) {
            comboThemeName_ = Move(copied);
        }

        comboThemeFallback_ = fallback;
    }

    return applied;
}

const ComboBoxStyle& ComboButton::GetComboStyle() const noexcept {
    return comboStyle_;
}

void ComboButton::ApplyStyles(const UiHostServices& host) noexcept {
    if (comboThemeFallback_) {
        const ComboBoxStyle* style = host.FindStyle<ComboBoxStyle>(comboThemeName_.View());
        if (auto applied = ApplyComboStyle(style ? *style : comboThemeFallback_()); !applied) {
            Log::Warning(LogComboButton,
                         "The '{Name}' combo box style could not be applied: {Error}",
                         comboThemeName_.View(), ErrorCodeName(applied.Error()));
        }
    } else if (!comboStyleExplicit_) {
        // 활성 집합에 키가 없으면 내장 기본값이다(20.11절).
        const ComboBoxStyle* style = host.FindStyle<ComboBoxStyle>(ComboBoxStyleName);
        (void)ApplyComboStyle(style ? *style : DefaultComboBoxStyle());
    }
}

Result<void> ComboButton::ApplyComboStyle(const ComboBoxStyle& style) noexcept {
    const ComboButtonStyle& combo = style.comboButton;
    if (!Button::IsValidStyle(combo.button) || !IsValidComboPadding(style.contentPadding) ||
        !IsValidComboPadding(combo.downArrowPadding) ||
        !IsValidComboPadding(combo.menuBorderPadding) ||
        !IsValidComboPadding(style.menuRowPadding) || !combo.downArrow.imageSize.IsFinite() ||
        combo.downArrow.imageSize.x < 0 || combo.downArrow.imageSize.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 버튼 모양은 콤보 버튼 스타일이다(이 버튼의 명시 스타일이 된다 — "Button" 키를 받지 않는다).
    auto applied = SetStyle(combo.button);
    if (!applied) {
        return applied;
    }

    comboStyle_ = style;
    // 화살표 칸을 내용 오른쪽 여백으로 비워 둔다(UE SComboButton 화살표 슬롯 AutoWidth).
    return SetContentPadding({style.contentPadding.x, style.contentPadding.y,
                              style.contentPadding.z + ArrowZone(), style.contentPadding.w});
}

Vec2 ComboButton::ComputeDesiredSize(float scale) const noexcept {
    const Vec2 base = MenuAnchor::ComputeDesiredSize(scale);
    const ComboButtonStyle& combo = comboStyle_.comboButton;
    const Vec4 padding = GetStyle().normalPadding;
    const float arrow = combo.downArrowPadding.y + combo.downArrow.imageSize.y +
                        combo.downArrowPadding.w + padding.y + padding.w;
    return {base.x, math::Max(base.y, arrow)};
}

float ComboButton::ArrowZone() const noexcept {
    const ComboButtonStyle& combo = comboStyle_.comboButton;
    return combo.downArrowPadding.x + combo.downArrow.imageSize.x + combo.downArrowPadding.z;
}

Result<void> ComboButton::OnPaint(PaintList& list, int32 layer) const noexcept {
    auto painted = MenuAnchor::OnPaint(list, layer);
    if (!painted) {
        return painted;
    }

    // 화살표는 오른쪽 칸에 세로 가운데다(UE SComboButton 화살표 슬롯 — 버튼 여백 안, 화살표 여백
    // 안). 흰 이미지에 버튼 전경색을 곱한다(UE UseForeground).
    const ComboButtonStyle& combo = comboStyle_.comboButton;
    const Vec2 arrowSize = combo.downArrow.imageSize;
    const auto& geometry = GetGeometry();
    const float right = GetStyle().normalPadding.z;
    const float x = geometry.size.x - right - combo.downArrowPadding.z - arrowSize.x;
    const float y = (geometry.size.y - arrowSize.y) * 0.5f;
    if (x < 0 || geometry.size.y <= 0) {
        return Result<void>::Success();
    }

    const bool disabled = !IsEnabled() || list.IsDisabled();
    const StyleColorContext context = list.ColorContext();
    const LinearColor ink = PaintForegroundColor(disabled).Resolve(list.Theme(), context);
    const auto arrow = geometry.MakeChild(arrowSize, {1, 0, 0, 1, x, y}, {}, {});
    return list.TryAddBrush(arrow, combo.downArrow.Resolve(list.Theme(), context), ink, layer);
}

AccessibleRole ComboButton::GetAccessibleRole() const noexcept {
    return AccessibleRole::ComboBox;
}

AccessibleState ComboButton::GetAccessibleState() const noexcept {
    AccessibleState state;
    state.expanded = IsOpen();
    return state;
}

} // namespace rocks::ui
