#pragma once

#include <Ai/Perception/AiPerceptionListener.h>
#include <Ai/Perception/AiSenseId.h>
#include <Ai/Perception/AiSenseNotifyType.h>
#include <Base/NumericLimits.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AiPerceptionComponent;
class AiPerceptionSystem;
class GameplayDebuggerReport;
class World;

// perception 감각 하나의 실행 상태다(UE UAISense — Docs/Design/AiRuntime 9.9절). World 객체가
// 아니고 perception 시스템이 감각 종류마다 처음 필요할 때 만들어 쥔다. 파생이 Update에서 자극을
// 만들어 listener에 넘긴다(AiPerceptionListener::RegisterStimulus 또는 시스템의 지연 자극).
//
// 사용 예(파생):
//   float Update() noexcept override {
//       ...                       // 사건 목록을 처리한다
//       return SuspendNextUpdate; // 다음 사건까지 쉰다
//   }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API AiSense {
public:
    // 다음 갱신이 없다(UE SuspendNextUpdate).
    static constexpr float SuspendNextUpdate = NumericLimits<float>::Max();

    AiSense(AiPerceptionSystem& system, AiSenseId id) noexcept : system_(&system), senseId_(id) {
    }

    AiSense(const AiSense&) = delete;
    AiSense& operator=(const AiSense&) = delete;
    virtual ~AiSense() noexcept = default;

    AiSenseId SenseId() const noexcept {
        return senseId_;
    }

    AiPerceptionSystem& System() const noexcept {
        return *system_;
    }

    // 감지할 때마다 알리는지·바뀔 때만 알리는지다(UE NotifyType).
    AiSenseNotifyType NotifyType() const noexcept {
        return notifyType_;
    }

    bool WantsUpdateOnlyOnPerceptionValueChange() const noexcept {
        return notifyType_ == AiSenseNotifyType::OnPerceptionChange;
    }

    bool WantsNewPawnNotification() const noexcept {
        return wantsNewPawnNotification_;
    }

    bool ShouldAutoRegisterAllPawnsAsSources() const noexcept {
        return autoRegisterAllPawnsAsSources_;
    }

    bool NeedsNotificationOnForgetting() const noexcept {
        return needsForgettingNotification_;
    }

    // 남은 시간을 줄이고 갱신할 때인지 돌려준다(UE ProgressTime).
    bool ProgressTime(float deltaSeconds) noexcept {
        timeUntilNextUpdate_ -= deltaSeconds;
        return timeUntilNextUpdate_ <= 0.0f;
    }

    // 갱신할 때면 Update를 부르고 그 반환을 다음 시간으로 둔다(UE Tick).
    void Tick() noexcept {
        if (timeUntilNextUpdate_ <= 0.0f) {
            timeUntilNextUpdate_ = Update();
        }
    }

    // --- 원천·listener hook(UE 같은 이름 — 기본은 아무것도 하지 않는다) ---

    virtual void RegisterSource(ObjectHandle actor) noexcept {
        (void)actor;
    }

    virtual void UnregisterSource(ObjectHandle actor) noexcept {
        (void)actor;
    }

    // 새 listener다(filter에 이 감각이 있을 때만). component는 그 listener다.
    virtual void OnNewListener(const AiPerceptionListener& listener,
                               const AiPerceptionComponent& component) noexcept {
        (void)listener;
        (void)component;
    }

    // listener 속성이 바뀌었다(감각이 없어졌을 수도 있다 — 모든 감각이 받는다).
    virtual void OnListenerUpdate(const AiPerceptionListener& listener,
                                  const AiPerceptionComponent& component) noexcept {
        (void)listener;
        (void)component;
    }

    // listener가 빠진다(component가 이미 죽었을 수 있다 — filter에 이 감각이 있을 때만).
    virtual void OnListenerRemoved(const AiPerceptionListener& listener) noexcept {
        (void)listener;
    }

    // listener의 이 감각 설정이 바뀌었다(기본은 OnListenerUpdate — UE).
    virtual void OnListenerConfigUpdated(const AiPerceptionListener& listener,
                                         const AiPerceptionComponent& component) noexcept {
        OnListenerUpdate(listener, component);
    }

    // listener가 actor를 잊었다·모두 잊었다(needsForgettingNotification일 때만).
    virtual void OnListenerForgetsActor(const AiPerceptionListener& listener,
                                        ObjectHandle actor) noexcept {
        (void)listener;
        (void)actor;
    }

    virtual void OnListenerForgetsAll(const AiPerceptionListener& listener) noexcept {
        (void)listener;
    }

    // 새 Pawn이 시작했다(wantsNewPawnNotification일 때). 기본은 재정의하지 않았다는 Warning이다.
    virtual void OnNewPawn(ObjectHandle pawn) noexcept;

    // 감각의 상태를 게임플레이 디버거의 보고서에 쓴다(UE DescribeSelfToGameplayDebugger —
    // Docs/Design/AiRuntime 15.6절). 기본은 감각의 이름 한 줄이다. 재정의하는 쪽은
    // GameplayDebugger/GameplayDebuggerReport.h를 포함한다.
    virtual void DescribeTo(GameplayDebuggerReport& out) const noexcept;

protected:
    // 갱신이다(UE Update): 다음 갱신까지 남은 시간(초)을 돌려준다. 기본은 SuspendNextUpdate.
    virtual float Update() noexcept {
        return SuspendNextUpdate;
    }

    // 다음 시스템 Tick에 갱신한다(UE RequestImmediateUpdate).
    void RequestImmediateUpdate() noexcept {
        timeUntilNextUpdate_ = 0.0f;
    }

    // seconds 뒤에 갱신한다(UE RequestUpdateInSeconds).
    void RequestUpdateInSeconds(float seconds) noexcept {
        timeUntilNextUpdate_ = seconds;
    }

    // 감각 이름(로그)이다.
    StringView SenseName() const noexcept;

    World& GetWorld() const noexcept;

    AiSenseNotifyType notifyType_ = AiSenseNotifyType::OnEveryPerception;
    bool wantsNewPawnNotification_ = false;
    bool autoRegisterAllPawnsAsSources_ = false;
    bool needsForgettingNotification_ = false;

private:
    AiPerceptionSystem* system_;
    AiSenseId senseId_;
    float timeUntilNextUpdate_ = SuspendNextUpdate;
};

} // namespace rocks
