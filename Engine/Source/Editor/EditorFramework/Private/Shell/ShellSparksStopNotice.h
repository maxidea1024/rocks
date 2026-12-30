#pragma once

#include "ShellSparksPlayControls.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <ScriptDebug/ScriptDebugPump.h>

namespace rocks::ui {

class Element;
class NotificationItem;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;

// Tryout의 스크립트가 멈춰 있음을 알리는 셸 알림 하나다(Docs/Design/SparksDebugger.ko.md 7절
// DB-D18): 멈춘 파일과 줄(fault면 그 종류)과 Resume·Stop 단추를 보인다. 이미 떠 있으면 글자만
// 바꾼다(step마다 새 알림을 쌓지 않는다).
//
// 사용 예:
//   ShellSparksStopNotice notice(allocator, notifications);
//   notice.Show(stop);
//   ... notice.ControlAt(hit)이 Resume·Stop이면 그 일을 한다
//   notice.Hide();
//
// 단추는 스스로 아무 일도 하지 않는다. 멈춘 동안 누름은 UI에 가지 않고(UiWindowSet::HoldFrames),
// 이어 간 뒤 잠깐 남은 알림을 눌러도 이미 할 일이 없다.
//
// 수명: notifications는 이 객체보다 오래 산다. UI 스레드 전용이다.
class ShellSparksStopNotice final {
public:
    ShellSparksStopNotice(Allocator& allocator, EditorNotifications& notifications) noexcept;
    ShellSparksStopNotice(const ShellSparksStopNotice&) = delete;
    ShellSparksStopNotice& operator=(const ShellSparksStopNotice&) = delete;

    // 알림을 띄우거나 떠 있는 알림의 글자를 바꾼다. 실패는 로그만 남긴다(툴바로 이어 갈 수 있다).
    void Show(const ScriptDebugStop& stop) noexcept;
    // 알림을 사라지게 한다. 없으면 아무 일도 하지 않는다.
    void Hide() noexcept;
    // 떠 있는 알림이다(없거나 사라지는 중이면 null).
    SharedPtr<ui::NotificationItem> Shown() const noexcept;
    // element가 떠 있는 알림의 단추이거나 그 안이면 그 단추다.
    StoppedControl ControlAt(const ui::Element& element) const noexcept;

private:
    Allocator& allocator_;
    EditorNotifications& notifications_;
    WeakPtr<ui::NotificationItem> item_;
};

} // namespace rocks::editor
