#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks::ui {

class Element;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

// 다음 프레임에 한 번 갱신한다. 한 프레임에 여러 번 청해도 갱신은 한 번이고, 단추의 처리기에서 그
// 단추를 없애는 편집을 해도 안전하다. 화면에 없는 동안에는 기다리다가 배치될 때 시작한다. 요소가
// 값으로 갖는다.
//
// 사용 예:
//   update_(*this, Delegate<void()>::CreateRaw(this, &Panel::Refresh))
//   ...
//   update_.Request();                       // 문서가 바뀌었을 때
//   update_.OnArranged();                    // 요소의 Arrange에서
//   update_.Stop();                          // 문서를 놓을 때
//
// UI 스레드 전용이다.
class FrameUpdate final {
public:
    // owner는 이것을 가진 요소다.
    FrameUpdate(ui::Element& owner, Delegate<void()>&& update) noexcept;
    ~FrameUpdate() noexcept;

    FrameUpdate(const FrameUpdate&) = delete;
    FrameUpdate& operator=(const FrameUpdate&) = delete;

    void Request() noexcept;
    // 청한 것이 남아 있으면 시작한다.
    void OnArranged() noexcept;
    // 청한 것을 버리고 더 받지 않는다.
    void Stop() noexcept;

    // 청했고 아직 갱신하지 않았는가다.
    bool IsPending() const noexcept {
        return pending_;
    }

private:
    void Start() noexcept;

    ui::Element& owner_;
    Delegate<void()> update_;
    SharedPtr<ui::UiTimer> timer_{};
    bool pending_ = false;
    bool stopped_ = false;
};

} // namespace rocks::editor
