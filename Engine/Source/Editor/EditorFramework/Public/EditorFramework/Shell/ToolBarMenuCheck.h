#pragma once

#include <Core/Delegate.h>

namespace rocks::ui {
class Element;
class MenuAnchor;
class ToolBar;
class ToolBarComboButton;
} // namespace rocks::ui

namespace rocks::editor {

struct PanelSelfCheckContext;

// self-test가 툴바 콤보의 메뉴를 사람이 여는 길로 연다: 콤보가 보이면 그 단추로, 폭이 모자라 넘침
// 메뉴로 들어갔으면 넘침 메뉴를 열고 그 안의 하위 메뉴로 연다. 작은 화면에서는 창이 좁아 콤보가
// 넘치므로(Docs/Design/RocksStrata 16.15절), 콤보를 바로 여는 검사는 화면 크기에 따라 실패한다.
//
// 그리는 동안 툴바가 다시 지어질 수 있어 콤보는 쓸 때마다 findCombo로 다시 찾는다.
//
// 사용 예:
//   ToolBarMenuCheck menu(context, ToolBarMenuCheck::FindCombo::CreateLambda(
//                                      [root]() noexcept { return FindShowCombo(*root); }));
//   if (expect(menu.Open(), "the Show menu opens")) {
//       expect(context.capture.Execute(ShowMenuCaptureName), "the capture is written");
//   }
//   // 소멸할 때 메뉴를 닫는다.
//
// 수명: context는 이 객체보다 오래 산다. UI 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API ToolBarMenuCheck final {
public:
    // 볼 콤보를 찾는다(없으면 null).
    using FindCombo = Delegate<ui::ToolBarComboButton*()>;

    // context.drawFrames가 묶여 있어야 한다.
    ToolBarMenuCheck(const PanelSelfCheckContext& context, FindCombo&& findCombo) noexcept;
    ~ToolBarMenuCheck() noexcept;

    ToolBarMenuCheck(const ToolBarMenuCheck&) = delete;
    ToolBarMenuCheck& operator=(const ToolBarMenuCheck&) = delete;

    // 메뉴를 열고 프레임을 그린다. 콤보가 없거나, 메뉴가 열리지 않거나, 넘침 메뉴의 줄에 이름이
    // 없으면 거짓이다.
    bool Open() noexcept;

    // 열린 메뉴의 내용이다(닫혀 있으면 null).
    ui::Element* Content() const noexcept;

    // 메뉴와 넘침 메뉴를 닫는다. 닫혀 있으면 무동작이다.
    void Close() noexcept;

private:
    // 메뉴를 여는 요소다: 콤보, 또는 열린 넘침 메뉴에 있는 그 콤보의 줄(없으면 null).
    ui::MenuAnchor* Anchor() const noexcept;

    const PanelSelfCheckContext& context_;
    FindCombo findCombo_;
};

} // namespace rocks::editor
