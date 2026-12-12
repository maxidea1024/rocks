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

    // 탐색이 가지에 들어올 때다(UE OnSearchStart — search 형식은 AI2b가 정한다).
    virtual void OnSearchStart(BtSearchData& search) const noexcept {
        (void)search;
    }

protected:
    // UE UBTService 생성자처럼 tick·tick 간격·탐색 알림 표지를 켠다.
    BtRuntimeService() noexcept : BtRuntimeAuxiliary(BtRuntimeNodeKind::Service) {
        notifyTick_ = true;
        tickIntervals_ = true;
    }

    bool notifyOnSearch_ = true;

private:
    friend class BehaviorTreeTemplateBuilder;

    float interval_ = 0.5f;
    float randomDeviation_ = 0.1f;
    bool callTickOnSearchStart_ = false;
    bool restartTimerOnEachActivation_ = false;
};

} // namespace rocks
