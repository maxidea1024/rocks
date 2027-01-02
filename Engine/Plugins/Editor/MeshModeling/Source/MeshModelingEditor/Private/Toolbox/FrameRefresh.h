#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>

namespace rocks::ui {

class Application;
class Element;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

// 여러 알림을 다음 프레임의 갱신 한 번으로 모은다. 알림은 기록부가 되돌리는 동안이나 배치 안에서도
// 오므로 거기서 요소를 바꾸지 않는다. UI 스레드 전용이다.
//
// 사용 예:
//   refresh_.Schedule();      // 알림이 올 때
//   refresh_.OnArranged();    // 요소의 Arrange에서(화면에 붙기 전에 온 알림을 이어받는다)
//
// 수명: element가 이것을 갖는다.
class FrameRefresh {
public:
    FrameRefresh(ui::Element& element, Delegate<void()>&& refresh) noexcept
        : element_(element), refresh_(Move(refresh)) {
    }
    ~FrameRefresh() noexcept;

    FrameRefresh(const FrameRefresh&) = delete;
    FrameRefresh& operator=(const FrameRefresh&) = delete;

    void Schedule() noexcept;
    void OnArranged() noexcept {
        if (isPending_) {
            Schedule();
        }
    }
    // 미룬 갱신을 지금 한다(시험과 창 없는 갱신).
    void Flush() noexcept;
    // 미룬 갱신을 버리고 더 받지 않는다.
    void Stop() noexcept;

private:
    ui::Element& element_;
    Delegate<void()> refresh_;
    SharedPtr<ui::UiTimer> timer_;
    // timer_를 건 창이다. 탭이 다른 창으로 옮겨지거나 창이 먼저 사라질 수 있다.
    WeakPtr<ui::Application*> timerApp_;
    bool isPending_ = false;
    bool isStopped_ = false;
};

} // namespace rocks::editor
