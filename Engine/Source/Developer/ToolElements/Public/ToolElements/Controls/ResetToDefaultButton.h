#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/Button.h>

namespace rocks::ui {

class Frame;
class TextShaper;

// 기본값 되돌리기 화살표 크기다(UE PropertyWindow.DiffersFromDefault 16).
inline constexpr float ResetToDefaultIconSize = 16.0f;
// 툴팁이다(UE SResetToDefaultPropertyEditor "Reset to Default", 디테일 행 SDetailSingleItemRow
// "Reset this property to its default value.").
inline constexpr TextLiteral ResetToDefaultToolTip =
    Loc("ToolElements.ResetToDefault.ToolTip", "Reset to Default");
inline constexpr TextLiteral ResetToDefaultRowToolTip =
    Loc("ToolElements.ResetToDefault.RowToolTip", "Reset this property to its default value.");

// 기본값 되돌리기 버튼이다(Docs/Design/UiToolkit 34.4절 — UE SResetToDefaultPropertyEditor). 단순
// 버튼 스타일(UE SimpleButton)·여백 0·초점 받지 않음, 아이콘 ResetToDefault 16. 값이 기본과 다를
// 때만 보이고(SetDiffers) 누르면 OnReset을 부른다. 기본 모드는 다르지 않으면 Hidden(자리는
// 유지)이다. 자리 맞춤 모드(SetKeepSlot — 디테일 격자 오른쪽 열, 35.3절)는 다르지 않으면 빈
// 아이콘·비활성으로 둔다(UE SDetailSingleItemRow 739–757행 — 모든 행의 열을 맞춘다). 접근 이름은
// "Reset to Default"다.
//
// 사용 예:
//   auto reset = SharedPtr<ResetToDefaultButton>::TryMake(allocator, allocator, shaper);
//   (void)reset.Value()->Initialize();
//   reset.Value()->SetOnReset(Delegate<void()>::CreateLambda([&]() noexcept { model.Reset(); }));
//   reset.Value()->SetDiffers(model.DiffersFromDefault());
class ROCKS_TOOLELEMENTS_API ResetToDefaultButton final : public Button {
    ROCKS_UI_ELEMENT(ResetToDefaultButton, Button)

public:
    ResetToDefaultButton(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;

    // 아이콘·스타일·툴팁을 만든다. 한 번만 부른다(두 번째는 AlreadyExists).
    Result<void> Initialize() noexcept;
    // 값이 기본과 다른지다(다르면 화살표가 보이고 누를 수 있다). 바깥 값이 바뀔 때마다 부른다.
    void SetDiffers(bool differs) noexcept;
    bool Differs() const noexcept;
    // 자리 맞춤 모드다(true면 다르지 않을 때 Hidden 대신 빈 아이콘·비활성으로 자리를 지킨다 —
    // 디테일 격자 오른쪽 열, 툴팁은 ResetToDefaultRowToolTip).
    void SetKeepSlot(bool keep) noexcept;
    // 누를 때 부른다(다를 때만 — 보이지 않거나 비활성이면 부르지 않는다). 기본값 복원은 호출자가
    // 하고 SetDiffers(false)로 알린다. 콜백이 잡은 대상은 이 버튼보다 오래 살아야 한다.
    void SetOnReset(Delegate<void()>&& callback) noexcept;

    Text DefaultAccessibleText() const noexcept override;

protected:
    void OnActivated() noexcept override;

private:
    // 보이기·아이콘·활성을 지금 상태로 맞춘다.
    void Refresh() noexcept;
    Result<SharedPtr<Element>> MakeToolTipElement() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<Frame> icon_;
    Delegate<void()> onReset_;
    bool differs_ = false;
    bool keepSlot_ = false;
};

} // namespace rocks::ui
