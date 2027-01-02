#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <ToolElements/ToolBars/IconAttribute.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarKind.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/LabelAttribute.h>

namespace rocks::ui {

class TextShaper;

// 툴바 콤보 버튼 블록이다(Docs/Design/UiToolkit 32.4절 — UE SToolBarComboButtonBlock). 누르면
// 블록의 메뉴 채우기(fill)로 지은 메뉴를 연다(MenuContext::ForElement — 열 때마다 새로). 내용은
// 툴바 버튼과 같은 아이콘·글자에 아래 화살표(콤보 스타일 downArrow)를 붙인다. 툴바 넘침 버튼도 이
// 형식이다 (펼침 아이콘, 글자 없음, 접근 이름 "More", 툴팁 "Click to expand toolbar"). 접근성
// 상태는 펼침 (열림)이다. Normal은 초점을 받고 Slim은 받지 않는다(넘침 버튼은 늘 받는다). 블록에
// liveLabel·liveIcon·isVisible이 있으면 프레임마다 묻는다. 분할 콤보 블록이면 그 오른쪽이다: 글과
// 화살표만 두고, 보이기는 둘을 감싼 ToolBarSplitButton이 맡는다.
class ROCKS_TOOLELEMENTS_API ToolBarComboButton : public MenuAnchor {
    ROCKS_UI_ELEMENT(ToolBarComboButton, MenuAnchor)

public:
    struct InitArgs {
        SharedPtr<ToolBarBlock> block{};
        ToolBarKind kind = ToolBarKind::Normal;
        const ToolBarStyle* style = nullptr;
        // 콤보 스타일이다(비우면 style->comboButton — 넘침 버튼은 wrapButton.comboButton).
        const ComboButtonStyle* comboStyle = nullptr;
        bool showLabel = true;
        bool hasDownArrow = true;
        bool focusable = true;
        // 아이콘 크기 덮어쓰기다(넘침 버튼 펼침 아이콘).
        Optional<float> iconSize{};
        // 접근 이름 덮어쓰기다(넘침 버튼 "More").
        Text accessibleName{};
    };

    ToolBarComboButton(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;

    // 한 번만 부른다. 블록이 없거나 ComboButton 블록이 아니거나 스타일이 없으면 InvalidArgument다.
    Result<void> Initialize(InitArgs&& args) noexcept;

    const ToolBarBlock* Block() const noexcept;
    AccessibleRole GetAccessibleRole() const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;
    // 메뉴가 열린 동안은 올림 색이다(UE SToolBarComboButtonBlock OpenForegroundColor).
    ColorRef GetForegroundColor() const noexcept override;

private:
    Result<SharedPtr<Element>> MakeMenu() noexcept;
    Result<SharedPtr<Element>> MakeToolTipElement() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<ToolBarBlock> block_;
    Text accessibleName_;
    LabelAttribute label_;
    IconAttribute icon_;
};

} // namespace rocks::ui
