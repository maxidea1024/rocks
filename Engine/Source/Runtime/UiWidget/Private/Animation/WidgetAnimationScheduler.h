#pragma once

#include <UiWidget/Animation/UserWidgetAnimation.h>
#include <UiWidget/Animation/WidgetAnimationStats.h>

namespace rocks::ui {

// Application마다 하나인 애니메이션 일괄 평가기다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.06-Uh2Design.ko.md 53.6.1절 1항 — UE UUMGSequenceTickManager). 재생은 시작 순서로 등록하고,
// 프레임 타이머 하나가 프레임마다 진행 → 평가·적용 → 시작 알림 → 끝 단계를 재생 순서대로 돈다.
// 재생이 없으면 타이머를 놓는다. Application 부착 자료라 Shutdown·소멸 때 남은 재생을 콜백 없이
// 끊는다. 위젯이 다른 창으로 옮겨 간 재생은 그 창의 평가기에 넘긴다(재생 중인 탭을 떼었을 때).
class WidgetAnimationScheduler final : public ApplicationAttachment {
public:
    WidgetAnimationScheduler(Allocator& allocator, Application& app) noexcept;

    // app의 평가기(없으면 만들어 부착한다)에 player를 더한다. 타이머가 없으면 건다. 오류: 앱 루트
    // 없음·종료된 앱 NotReady, 할당 실패 OutOfMemory.
    static Result<void> Register(Application& app,
                                 const SharedPtr<UserWidgetAnimation>& player) noexcept;
    // app의 평가기다(없으면 nullptr).
    static const WidgetAnimationScheduler* Find(const Application& app) noexcept;

    WidgetAnimationStats Stats() const noexcept;
    void OnShutdown() noexcept override;
    // 타이머 owner가 루트라 새 루트에 다시 건다(옛 루트 밖이면 타이머가 불리지 않는다). 루트가 비면
    // 놓고 다음 SetRoot에 남은 재생이 있으면 다시 건다.
    void OnRootChanged() noexcept override;

private:
    Result<void> Add(const SharedPtr<UserWidgetAnimation>& player) noexcept;
    // 앱 루트에 프레임 타이머를 건다. 오류: 루트 없음 NotReady.
    Result<void> StartTimer() noexcept;
    void OnFrame(double elapsed) noexcept;
    // player의 위젯이 옮겨 간 다른 Application이다. 이 앱에 있거나 트리 밖이면 nullptr이다.
    Application* MovedTo(const UserWidgetAnimation& player) const noexcept;

    Application* app_;
    WeakPtr<WidgetAnimationScheduler> self_;
    Array<WeakPtr<UserWidgetAnimation>> players_;
    SharedPtr<UiTimer> timer_;
    uint64 batches_ = 0;
    uint64 evaluations_ = 0;
};

} // namespace rocks::ui
