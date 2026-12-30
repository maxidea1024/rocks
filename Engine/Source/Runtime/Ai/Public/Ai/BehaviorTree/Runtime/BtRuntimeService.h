#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeAuxiliary.h>

namespace rocks {

struct BtSearchData;

// service 실행 기반이다(UE UBTService의 동작 몫 — Docs/Design/AiRuntime 3.5절). 간격·편차·표지는
// template 만들기가 에셋 필드에서 채운다. 부르는 쪽은 AI2b 실행기다.
class ROCKS_AI_API BtRuntimeService : public BtRuntimeAuxiliary {
public:
    // tick 간격·무작위 편차(초)다(UE Interval·RandomDeviation).
    float Interval() const noexcept {
        return interval_;
    }

    float RandomDeviation() const noexcept {
        return randomDeviation_;
    }

    // 탐색이 가지에 들어올 때 tick을 부르는지다(UE bCallTickOnSearchStart).
    bool CallTickOnSearchStart() const noexcept {
        return callTickOnSearchStart_;
    }

    // 활성될 때마다 타이머를 다시 재는지다(UE bRestartTimerOnEachActivation).
    bool RestartTimerOnEachActivation() const noexcept {
        return restartTimerOnEachActivation_;
    }

    // 실행기 알림 표지다(UE bNotifyOnSearch — 파생이 생성자에서 정한다).
    bool NotifyOnSearch() const noexcept {
        return notifyOnSearch_;
    }

    // 탐색이 가지에 들어올 때다(UE OnSearchStart).
    virtual void OnSearchStart(BtSearchData& search) const noexcept {
        (void)search;
    }

    // 기본 Tick은 다음 간격을 정한다(UE UBTService::TickNode). 파생이 override하면 기반을 불러야
    // 간격이 이어진다.
    void TickNode(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;

    // 다음 간격을 [max(0, interval - deviation), interval + deviation)의 난수로 정한다(UE
    // ScheduleNextTick — 난수는 owner의 RandomStream, 4.8절).
    void ScheduleNextTick(BehaviorTreeComponent& owner, uint8* memory) const noexcept;

    // 부모가 활성될 때 실행기가 부른다(UE NotifyParentActivation): 남은 시간이 0 이하면(활성마다
    // 다시 재면 늘) 다음 간격, notifyOnSearch면 OnSearchStart, callTickOnSearchStart면 TickNode(0).
    // 표지가 공유 노드마다 하나라 실행 때 거르는 노드(스크립트 service)만 override한다.
    virtual void NotifyParentActivation(BtSearchData& search) const noexcept;

protected:
    // UE UBTService 생성자처럼 tick·tick 간격·탐색 알림 표지를 켠다.
    BtRuntimeService() noexcept : BtRuntimeAuxiliary(BtRuntimeNodeKind::Service) {
        notifyTick_ = true;
        tickIntervals_ = true;
    }

    // NotifyParentActivation의 본문이다. ticks·searches는 이 service가 tick하는지·탐색 알림을
    // 받는지다(둘 다 거짓이면 할 일 없음).
    void NotifyParentActivation(BtSearchData& search, bool ticks, bool searches) const noexcept;

    bool notifyOnSearch_ = true;

private:
    friend class BehaviorTreeTemplateBuilder;

    float interval_ = 0.5f;
    float randomDeviation_ = 0.1f;
    bool callTickOnSearchStart_ = false;
    bool restartTimerOnEachActivation_ = false;
};

} // namespace rocks
