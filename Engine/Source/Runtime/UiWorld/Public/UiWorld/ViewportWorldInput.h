#pragma once

#include <Input/InputEvent.h>
#include <UiCore/Element.h>

namespace rocks {

// 게임 화면(GameViewportUi)이 화면 UI가 받지 않은 입력을 월드 위젯에 넘기는 창구다(Docs/Design/
// UiToolkit 53.11.6절). ui::WorldWidgetSubsystem이 구현한다. player는 화면의 플레이어 layer
// 번호이고 user는 그 플레이어의 UI 사용자 번호다. 어느 함수든 위젯 처리기를 부를 수 있고, 처리기는
// 플레이어를 지우거나 이 창구를 뗄 수 있다. 부르는 쪽은 돌아온 뒤 둘을 다시 확인한다.
class ViewportWorldInput {
public:
    // 포인터 사건 하나다(position은 viewport 지역 픽셀). 월드 위젯이 처리했으면 참이다.
    virtual Result<bool> RoutePointer(uint32 player, uint32 user,
                                      const ui::PointerEvent& event) noexcept = 0;
    // 월드 위젯이 그 포인터의 누름을 잡고 있는지다(그동안 화면 UI보다 먼저 받는다).
    virtual bool HasPointerCapture(uint32 player, uint32 user, ui::PointerSource source,
                                   uint32 pointer) noexcept = 0;
    // 화면 UI가 그 포인터를 받았다. 누름을 취소하고 hover를 지운다.
    virtual void LeavePointer(uint32 player, ui::PointerSource source, uint32 pointer) noexcept = 0;
    // 화면이 포인터를 잡았거나 창이 포인터를 잃었다. 그 플레이어의 모든 포인터를 놓는다.
    virtual void LeavePointers(uint32 player) noexcept = 0;
    // 키·글자·패드 사건이다. focus를 가진 월드 위젯이 처리했으면 참이다.
    virtual Result<bool> RouteKey(uint32 player, uint32 user,
                                  const input::InputEvent& event) noexcept = 0;
    // 화면이 받은 패드 상태를 알린다(누가 받든 먼저 부른다). focus가 월드 위젯으로 옮겨 갈 때 이미
    // 눌려 있던 단추를 새 누름으로 보지 않게 하는 기억이다. 오류: 할당 실패.
    virtual Result<void> NoteGamepad(uint32 player, uint32 user,
                                     const input::InputEvent& event) noexcept = 0;
    virtual bool HasFocus(uint32 player) const noexcept = 0;
    virtual void ClearFocus(uint32 player, uint32 user) noexcept = 0;
    // 플레이어 layer 번호가 바뀐다(제거). 모든 플레이어의 누름·hover·focus를 놓는다.
    virtual void ReleasePlayers() noexcept = 0;
    // 화면이 사라진다. 이 뒤로 그 화면을 부르지 않는다.
    virtual void OnViewportDestroyed() noexcept = 0;

protected:
    ~ViewportWorldInput() = default;
};

} // namespace rocks
