#pragma once

#include <Core/Memory/SharedPtr.h>
#include <ToolElements/ToolBars/IconAttribute.h>
#include <ToolElements/ToolBars/OverlayAttribute.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarKind.h>
#include <UiCore/ElementAttribute.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Text/LabelAttribute.h>

namespace rocks::ui {

class TextShaper;

// 툴바 버튼 블록이다(Docs/Design/UiToolkit 32.4절 — UE SToolBarButtonBlock). 명령·동작 버튼과
// 토글(Toggle 블록·체크 명령)을 맡는다. 활성은 블록의 canExecute, 보이기는 isVisible(거짓이면
// Collapsed), 토글 체크는 isChecked에 묶여 프레임마다 묻는다(명령 목록에 바뀜 알림이 없다 —
// 단축키로 토글해도 모양이 따라온다). 블록에 liveLabel·liveIcon이 있으면 글자와 아이콘도 같다.
// 버튼은 툴바 스타일 button, 토글은 toggleButton의 해제 이미지(보통·올림· 눌림)로 그리고 체크면
// 체크 이미지로 그린다. 툴팁은 보일 때 만든다 — 명령 블록이면 첫 유효 chord를 붙인다("Save
// (Ctrl+S)" — UE
// "{ToolTipDescription} ({Keybinding})", 바인딩은 실행 중에 바뀐다). Normal은 초점을 받고 Slim은
// 받지 않는다. 블록은 툴바가 소유하고 버튼보다 오래 산다.
//
// 사용 예(ToolBarBuilder가 만든다 — 직접 만들 일은 시험뿐):
//   auto button = SharedPtr<ToolBarButton>::TryMake(allocator, allocator, shaper);
//   (void)button.Value()->Initialize({.block = block, .kind = ToolBarKind::Normal, ...});
class ROCKS_TOOLELEMENTS_API ToolBarButton : public Button {
    ROCKS_UI_ELEMENT(ToolBarButton, Button)

public:
    struct InitArgs {
        SharedPtr<ToolBarBlock> block{};
        ToolBarKind kind = ToolBarKind::Normal;
        const ToolBarStyle* style = nullptr;
        bool showLabel = true;
        // 명령 블록 툴팁의 단축키를 찾는다(없으면 단축키 없이).
        SharedPtr<const CommandList> commands{};
    };

    ToolBarButton(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;

    // 한 번만 부른다(두 번째는 AlreadyExists). 블록이 없거나 Button·Toggle·분할 콤보 블록이
    // 아니거나 스타일이 없으면 InvalidArgument다. 분할 콤보면 왼쪽 단추다: 아이콘만 두고 늘
    // splitToggleButton 모양이며, 보이기는 둘을 감싼 ToolBarSplitButton이 맡는다.
    Result<void> Initialize(InitArgs&& args) noexcept;

    const ToolBarBlock* Block() const noexcept;
    bool IsToggle() const noexcept;
    // 토글 체크 상태다(마지막 속성 갱신 값 — 토글이 아니면 false).
    bool IsChecked() const noexcept;
    // 툴팁 문구를 만든다(동작의 describe 글이나 블록 툴팁, 명령에 단축키가 있으면 "설명 (단축키)"
    // 서식 — 그 창의 언어로 묶거나 푼다). 오류: 블록이 없으면 NotReady, 할당 실패는 OutOfMemory.
    Result<Text> BuildToolTipText() const noexcept;

    AccessibleState GetAccessibleState() const noexcept override;
    AccessibleActions GetAccessibleActions() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;
    ColorRef GetForegroundColor() const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

protected:
    void OnActivated() noexcept override;

private:
    Result<SharedPtr<Element>> MakeToolTipElement() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<ToolBarBlock> block_;
    SharedPtr<const CommandList> commands_;
    CheckBoxStyle toggleStyle_{};
    // 토글 모양으로 그리는가다(체크가 없는 분할 콤보의 왼쪽도 참).
    bool toggleLook_ = false;
    ElementAttribute<bool, InvalidateReason::Paint> checked_;
    LabelAttribute label_;
    IconAttribute icon_;
    OverlayAttribute overlay_;
};

} // namespace rocks::ui
