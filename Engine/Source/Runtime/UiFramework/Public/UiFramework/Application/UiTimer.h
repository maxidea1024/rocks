#pragma once
#include <Core/Delegate.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Application;

// 기다릴 타이머가 없다는 표지다(Application::SecondsUntilNextTimer).
inline constexpr double NoTimerDeadline = 1.0e300;

// 반복 타이머의 수명 토큰이다. Application::StartTimer·StartFrameTimer로 만든다. 마지막 참조를
// 놓으면 예약이 끝난다.
//
// 타이머는 owner를 따라간다(Docs/Design/UiToolkit 20.3절 — UE active timer는 위젯에 붙는다). 탭을
// 떼어 새 창을 만들 때처럼 owner가 다른 Application의 트리에 붙으면 그 Application이 이어서
// 돌린다. 간격 타이머는 남은 시간을 지키고 프레임 타이머는 옮긴 프레임의 경과가 0이다. 건
// Application이 먼저 사라져도 owner가 다시 붙으면 이어진다.
//
// 스레드: 게임 lane에서만 쓴다.
class ROCKS_UIFRAMEWORK_API UiTimer final {
public:
    UiTimer(const SharedPtr<Element>& owner, double interval, Delegate<void()>&& callback,
            Application& app) noexcept;
    UiTimer(const SharedPtr<Element>& owner, Delegate<void(double)>&& frame,
            Application& app) noexcept;
    ~UiTimer() noexcept;

    UiTimer(const UiTimer&) = delete;
    UiTimer& operator=(const UiTimer&) = delete;

private:
    friend class Application;
    void Link() noexcept;
    void Advance(double now, double delta, const Element& root) noexcept;
    // app이 이어서 돌리게 한다. 마감을 그 시계로 옮긴다.
    void MoveTo(Application& app) noexcept;
    // 돌리던 Application이 사라진다. due_에 남은 시간을 둔다.
    void Release() noexcept;

    WeakPtr<UiTimer> self_;
    WeakPtr<Element> owner_;
    double interval_;
    // app_이 있으면 그 프레임 시각의 마감이고, 없으면 남은 시간이다.
    double due_;
    Delegate<void()> callback_;
    Delegate<void(double)> frame_;
    Application* app_;
    // 건 순서다. 도는 중 건 타이머는 다음 프레임부터 돈다.
    uint64 serial_ = 0;
    UiTimer* previous_ = nullptr;
    UiTimer* next_ = nullptr;
};

} // namespace rocks::ui
