#pragma once

#include <EditorFramework/Panels/PanelSidePlace.h>

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Element;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

// 패널 등록부가 창 오른쪽의 옆 칸 일을 맡기는 자리다(Docs/Design/RocksStrata 20.13절). 패널을
// 만드는 것은 등록부이고, 이 자리는 만든 내용을 보이고 옮긴다. 셸이 구현해
// PanelRegistry::SetSideHost로 단다. 등록부보다 오래 살거나 먼저 뗀다. id 문자열은 등록부 수명 동안
// 산다. UI 스레드 전용이다.
//
// 사용 예(셸):
//   ShellSideDrawer side(...);
//   panels.SetSideHost(&side);
//   (void)panels.Open("AgentChat");   // 지금 창의 옆 칸
class PanelSideHost {
public:
    // id를 옆 칸에 열지다. 거짓이면 사용자가 탭으로 바꿨거나 옆 칸이 있는 창이 없다.
    virtual bool PrefersSide(StringView id) const noexcept = 0;
    // 사용자가 고른 자리를 기억한다(참이면 옆 칸, 거짓이면 탭).
    virtual void SetPrefersSide(StringView id, bool prefers) noexcept = 0;
    virtual bool IsOpenInSide(StringView id) const noexcept = 0;
    // 사용자가 지금 주 창을 쓰고 있는지다(패널을 열면 주 창에 열리는지).
    virtual bool IsMainWindowInUse() const noexcept = 0;
    // id가 사용자가 지금 쓰는 창의 옆 칸에 열려 있는지다.
    virtual bool IsShownInUsedWindow(StringView id) const noexcept = 0;
    // content를 지금 창의 옆 칸에 보이고 초점을 준다. icon과 name은 머리 줄에 놓는다. 다른 패널이
    // 열려 있었으면 그 내용은 놓는다. 오류: 옆 칸이 있는 창이 없으면 NotReady, 요소를 넣지 못한
    // 오류(칸은 닫힌 채다).
    virtual Result<void> OpenInSide(StringView id, const PanelSidePlace& place,
                                    ui::VectorImageKey icon, const SharedPtr<ui::TextLabel>& name,
                                    const SharedPtr<ui::Element>& content) noexcept = 0;
    // 열려 있는 id를 지금 창으로 옮기고 초점을 준다. 오류: 열려 있지 않으면 NotFound, 요소를 옮기지
    // 못한 오류(칸은 닫힌다).
    virtual Result<void> RevealInSide(StringView id) noexcept = 0;
    // id를 닫고 그 내용을 돌려준다(다른 자리로 옮길 때 — 받지 않으면 내용이 사라진다). 열려 있지
    // 않으면 null이다.
    virtual SharedPtr<ui::Element> TakeFromSide(StringView id) noexcept = 0;
    // 탭이 된 패널을 옆 칸으로 돌리는 단추를 만든다. 옆 칸에 있는 동안에는 보이지 않는다. 옆 칸의
    // 단추는 머리 줄에 있다.
    virtual Result<SharedPtr<ui::Element>> MakeMoveToSideButton(StringView id) noexcept = 0;

protected:
    ~PanelSideHost() = default;
};

} // namespace rocks::editor
