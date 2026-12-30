#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 패널 등록부가 떠 있는 창 일을 맡기는 자리다(Docs/Design/RocksStrata 20.12절 STD167 — UE
// FTabManager::InvokeTab의 "살아 있는 탭 앞으로"와 "새 창"). 셸이 독 창 제어와 주 창으로 구현해
// PanelRegistry::SetWindowHost로 단다. 등록부보다 오래 산다. UI 스레드 전용이다.
//
// 사용 예(셸):
//   ShellPanelWindows windows(docks, *primary);
//   panels.SetWindowHost(&windows);
//   (void)panels.Open("EditorPreferences");   // 배치에 자리가 없어 새 창
class PanelWindowHost {
public:
    // 떠 있는 창에 열렸거나 닫힌 채 남은 패널 id가 있으면 그 창에서 보이고 창을 앞으로 낸 뒤
    // 참이다. 없으면 거짓이다. 오류: 탭 열기 오류.
    virtual Result<bool> RevealInWindow(StringView id) noexcept = 0;
    // 주 독 영역에 등록된 닫힌 패널 id를 새 떠 있는 창에 연다. size는 내용의 논리 크기다
    // (PanelDesc::windowSize — PanelEditorWindowSize면 구현이 작업 영역으로 정한다). 오류: 모르는
    // id NotFound, 창 만들기 오류.
    virtual Result<void> OpenInNewWindow(StringView id, Vec2 size) noexcept = 0;
    // 떠 있는 창에 패널 id가 열려 있는지다.
    virtual bool IsOpenInWindow(StringView id) const noexcept = 0;
    // 떠 있는 창에 열린 패널 id를 닫는다(창이 비면 닫힌다). 닫을 것이 없으면 거짓이다.
    virtual Result<bool> CloseInWindow(StringView id) noexcept = 0;
    // 주 독 영역이나 떠 있는 창에 열린 패널 id의 탭과 창을 앞으로 내고 탭을 깜빡인다(UE
    // FTabManager::DrawAttention — 다른 창에서 데려올 때). 열려 있지 않으면 거짓이다. 오류: 탭
    // 앞으로 하기 오류.
    virtual Result<bool> DrawAttention(StringView id) noexcept = 0;

protected:
    ~PanelWindowHost() = default;
};

} // namespace rocks::editor
