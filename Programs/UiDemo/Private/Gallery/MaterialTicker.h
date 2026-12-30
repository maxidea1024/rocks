#pragma once

#include <UiCore/Element.h>
#include <UiFramework/Application/UiTimer.h>

namespace rocks::ui {

class Application;

} // namespace rocks::ui

// 시간 머티리얼 다시 그리기 장치다(Docs/Design/UiToolkit 41.15절 b7b1 4항). 크기 없는 요소로,
// 보이는 경로에서 배치되면 frame timer를 걸고 프레임마다 대상 요소를 InvalidatePaint한다. 창은 바뀐
// 프레임에 batch 전체를 다시 제출하므로 같은 창의 다른 머티리얼(effect·트랙)도 함께 흐른다.
//
// 보이는 경로는 부모마다 ActiveChildren에 들어 있는 것이다(도킹 숨은 탭은 자식으로 남지만 빠진다 —
// UE active timer가 Paint 안에서 돌아 숨은 탭에서 멈추는 것과 같게 한다). 경로를 벗어나면 frame
// timer를 놓고 onDetached를 부른 뒤 MaterialTickerHiddenPollSeconds 간격 타이머로 바꾼다 — 간격
// 타이머는 키 경로가 활성일 때만 실행되므로(Application::StartTimer) 탭이 다시 보이면 frame timer를
// 다시 걸고 onAttached를 부른다(도킹 탭은 다시 보여도 배치 캐시 때문에 Arrange가 오지 않을 수
// 있다). 다른 Application에서 배치되면 옛 타이머를 놓고 새 Application으로 다시 건다. 렌더러 수준
// HasTimeMaterials(41.15절 개정 22 2항)가 생기면 지운다.
//
// 사용 예:
//   auto ticker = SharedPtr<MaterialTicker>::TryMake(allocator, allocator);
//   ticker.Value()->SetTarget(gradientImage);   // 시간 머티리얼을 그리는 요소
//   ticker.Value()->SetOnAttached(startTrack);  // 보일 때마다 — 위젯 애니메이션 재생
//   ticker.Value()->SetOnDetached(stopTrack);   // 숨을 때마다
namespace rocks::ui::gallery {

// 숨은 동안 다시 보이는지 보는 간격(초)이다. 숨은 탭에서는 이 간격으로만 앱이 깨어난다.
inline constexpr double MaterialTickerHiddenPollSeconds = 0.25;

class MaterialTicker final : public Element {
    ROCKS_UI_ELEMENT(MaterialTicker, Element)

public:
    explicit MaterialTicker(Allocator& allocator) noexcept;

    // 프레임마다 다시 그릴 요소다(약하게 쥔다 — 사라지면 아무것도 하지 않는다).
    void SetTarget(const SharedPtr<Element>& target) noexcept;

    // 타이머를 걸 때마다(보이는 경로에 붙을 때) 부른다. 창 트리에 붙은 뒤에만 시작할 수 있는 일 —
    // 위젯 애니메이션 재생(UserWidget::PlayAnimation 26.3절).
    void SetOnAttached(Delegate<void()>&& attached) noexcept;
    // 타이머를 놓을 때마다(숨은 탭·다른 Application) 부른다.
    void SetOnDetached(Delegate<void()>&& detached) noexcept;

    // frame timer가 걸려 있는지다(self-test 판정용).
    bool IsTicking() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    // app에 frame timer를 건다(숨은 동안의 간격 타이머는 놓는다).
    void StartTicking(Application& app) noexcept;
    // app에 숨은 동안의 간격 타이머를 건다.
    void StartPolling(Application& app) noexcept;
    void Tick() noexcept;
    void Poll() noexcept;
    // frame timer를 놓고 onDetached를 부른다(걸려 있었을 때만).
    void StopTicking() noexcept;
    // 지금 묶인 Application이다(사라졌으면 null).
    Application* BoundApplication() const noexcept;
    // 트리에서 이 요소의 공유 참조다(타이머 owner).
    SharedPtr<Element> Self(Application& app) const noexcept;
    // 루트까지 부모마다 ActiveChildren에 들어 있는지다.
    bool IsOnActivePath() const noexcept;
    // 지금 타이머를 건 Application이 app인지다(사라졌으면 거짓).
    bool IsBoundTo(const Application* app) const noexcept;

    WeakPtr<Element> target_;
    SharedPtr<UiTimer> timer_;
    SharedPtr<UiTimer> poll_;
    WeakPtr<Application*> context_;
    Delegate<void()> onAttached_;
    Delegate<void()> onDetached_;
};

} // namespace rocks::ui::gallery
