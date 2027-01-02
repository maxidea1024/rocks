#pragma once

#include <UiCore/Styles/ActionButtonKind.h>
#include <UiCore/Styles/ActionButtonStyle.h>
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
// SetHasDownArrow(false)). 모양은 활성 앱 스타일의 종류 항목(ActionButtonStyleKey — EditorStyle)을
// 따른다(Docs/Design/UiToolkit 42.7절 UWS3c3a).
//
// 사용 예:
//   auto add = SharedPtr<ActionButton>::TryMake(allocator, allocator, shaper);
//   (void)add.Value()->Initialize({.kind = ActionButtonKind::Positive,
//                                  .text = Loc("MyTool.Add", "Add"),
//                                  .makeMenu = MenuFactory::CreateLambda(...)});
class ROCKS_TOOLELEMENTS_API ActionButton final : public MenuAnchor {
    ROCKS_UI_ELEMENT(ActionButton, MenuAnchor)

public:
    struct Args {
        ActionButtonKind kind = ActionButtonKind::Default;
        // 보일 글자다(Text::IsEmpty면 글자 칸을 접는다 — 언어가 바뀌면 다시 푼다).
        Text text{};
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
    Result<void> SetText(const Text& text) noexcept;
    // 아이콘을 바꾼다(잠금 단추처럼 상태를 그림으로 보일 때). 크기와 색은 그대로다. 아이콘 없이
    // 만든 버튼이면 InvalidArgument, Initialize 전이면 NotReady다.
    //
    // 사용 예:
    //   (void)lock->SetIcon(locked ? ui::icons::Lock : ui::icons::Unlock);
    Result<void> SetIcon(VectorImageKey icon) noexcept;
    // 누름 콜백을 바꾼다. 비우면 메뉴를 여는 콤보 버튼이 된다(Args::onClicked와 같다).
    void SetOnClicked(Delegate<void()>&& callback) noexcept;
    StringView GetText() const noexcept;
    ActionButtonKind Kind() const noexcept;
    // 누름 콜백이 없어 메뉴를 여는 콤보 버튼인지다.
    bool IsCombo() const noexcept;
    // 아이콘 요소다(아이콘이 없으면 nullptr — 시험).
    Frame* Icon() const noexcept;
    // 지금 고른 버튼 스타일 종류에 맞는 여백이다(시험).
    Vec4 ContentPadding() const noexcept;
    TextLabel* Label() const noexcept;
    // 콤보 내림 화살표 요소다(없으면 nullptr — 시험).
    Frame* DownArrow() const noexcept;

    Text DefaultAccessibleText() const noexcept override;
    // 콤보(누름 콜백이 없음)면 펼침, 아니면 누르기다.
    AccessibleActions GetAccessibleActions() const noexcept override;

protected:
    void OnActivated() noexcept override;
    // 활성 종류 항목에서 단추·여백·맞춤·화살표·아이콘·글자 크기를 다시 고른다(42.7절 UWS3c3a).
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    // 글자 유무·아이콘·콤보에 맞춰 버튼 스타일·여백·간격·맞춤·화살표·아이콘을 활성 종류 항목에서
    // 고른다(UE MakeButtonContent는 여백을 람다로 매번 다시 평가한다).
    Result<void> ApplyLook() noexcept;
    // 활성 종류 항목이다(붙지 않았거나 없으면 내장 기본값).
    const ActionButtonStyle& LookStyle() const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<Frame> icon_;
    SharedPtr<TextLabel> label_;
    SharedPtr<Element> gap_;
    // 콤보 내림 화살표다(없을 수 있다 — 종류 항목의 콤보 화살표 brush).
    SharedPtr<Frame> arrow_;
    // 인자로 준 아이콘이다(비우면 종류 항목 아이콘).
    Optional<VectorImageKey> argIcon_{};
    // 글자 크기를 인자로 주었는지다(아니면 종류 항목 글자 크기를 따른다).
    bool fontSizeFromArgs_ = false;
    // 라벨에 묶은 원본 글자다(글자 크기가 바뀌면 이것으로 다시 묶는다 — 표시 결과를 다시 묶으면
    // 원본 묶음을 잃는다).
    Text text_;
    Vec4 padding_{};
    Delegate<void()> onClicked_;
    ActionButtonKind kind_ = ActionButtonKind::Default;
    float fontSize_ = 0;
};

} // namespace rocks::ui
