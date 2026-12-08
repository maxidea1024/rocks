#pragma once

#include <UiCore/Styles/ActionButtonKind.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class Frame;
class TextLabel;
class TextShaper;

// 동작 버튼이다(Docs/Design/UiToolkit 31.4절 — UE SPrimaryButton·SPositiveActionButton·
// SNegativeActionButton·SSimpleButton·SActionButton): 종류별 버튼 스타일 + 아이콘(16 — 없으면 0×16
// 빈칸으로 높이를 지킨다) · 간격 3 · 글자(빈 글자는 Collapsed). onClicked가 있으면 누름 버튼이고,
// 없으면 메뉴 팩토리로 여는 콤보 버튼이다(UE SActionButton 100행). 아래 화살표는 기본 없음(UE
// SetHasDownArrow(false)).
//
// 사용 예:
//   auto add = SharedPtr<ActionButton>::TryMake(allocator, allocator, shaper);
//   (void)add.Value()->Initialize({.kind = ActionButtonKind::Positive, .text = "Add",
//                                  .makeMenu = MenuFactory::CreateLambda(...)});
class ROCKS_TOOLELEMENTS_API ActionButton final : public MenuAnchor {
    ROCKS_UI_ELEMENT(ActionButton, MenuAnchor)

public:
    struct Args {
        ActionButtonKind kind = ActionButtonKind::Default;
        StringView text{};
        // 종류 기본 아이콘 대신이다(비우면 종류 기본 — Default·Primary·Simple은 없음).
        Optional<VectorImageKey> icon{};
        Delegate<void()> onClicked{};
        MenuFactory makeMenu{};
        bool hasDownArrow = false;
        // 0이면 글자 스타일 크기(NormalFontSize)다.
        float fontSize = 0;
    };

    ActionButton(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~ActionButton() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나 글꼴 크기가 음수·비유한이거나, onClicked와
    // makeMenu가 둘 다 없으면 InvalidArgument(원인 경고 로그)다.
    Result<void> Initialize(Args&& args) noexcept;
    Result<void> SetText(StringView text) noexcept;
    StringView GetText() const noexcept;
    ActionButtonKind Kind() const noexcept;
    // 누름 콜백이 없어 메뉴를 여는 콤보 버튼인지다.
    bool IsCombo() const noexcept;
    // 아이콘 요소다(아이콘이 없으면 nullptr — 시험).
    Frame* Icon() const noexcept;
    // 지금 고른 버튼 스타일 종류에 맞는 여백이다(시험).
    Vec4 ContentPadding() const noexcept;
    TextLabel* Label() const noexcept;

    Text DefaultAccessibleText() const noexcept override;

protected:
    void OnActivated() noexcept override;
    // Simple 콤보·글자 없는 Simple의 테마 단추 스타일과 내림 화살표를 다시 고른다(Docs/Design/
    // UiToolkit 42.7절 UWS3c2).
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    // 글자 유무·아이콘·콤보에 맞춰 버튼 스타일·여백·간격을 고른다(UE MakeButtonContent는 여백을
    // 람다로 매번 다시 평가한다).
    Result<void> ApplyLook() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<Frame> icon_;
    SharedPtr<TextLabel> label_;
    SharedPtr<Element> gap_;
    // 콤보 내림 화살표다(없을 수 있다 — 활성 "ComboButton" 화살표 brush).
    SharedPtr<Frame> arrow_;
    Vec4 padding_{};
    Delegate<void()> onClicked_;
    ActionButtonKind kind_ = ActionButtonKind::Default;
    float fontSize_ = 0;
};

} // namespace rocks::ui
