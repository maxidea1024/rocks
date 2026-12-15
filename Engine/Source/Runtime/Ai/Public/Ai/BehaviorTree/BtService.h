#pragma once

#include <Ai/BehaviorTree/BtAuxiliaryNode.h>

namespace rocks {

// service 에셋 기반이다(UE UBTService — Docs/Design/AiRuntime 3.4절). composite와 task의
// services가 가리킨다. 실행 노드는 BtRuntimeService 파생이다.
ROCKS_CLASS(Abstract)
class ROCKS_AI_API BtService : public BtAuxiliaryNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtService(Allocator& allocator) noexcept : BtAuxiliaryNode(allocator) {
    }

    const BtService* AsService() const noexcept override {
        return this;
    }

    // 탐색 시작 tick(callTickOnSearchStart)을 쓸 수 있는지다(UE bCanTickOnSearchStartBeExposed —
    // 비동기 요청을 relevant 동안만 받는 service는 거짓). 거짓인데 필드가 참이면 template 만들기가
    // Warning 뒤 끈다(Docs/Design/AiRuntime 13.7절).
    virtual bool CanTickOnSearchStart() const noexcept {
        return true;
    }

    // tick 간격(초)이다(UE Interval).
    ROCKS_PROPERTY(Edit, Category = "Service") float interval = 0.5f;
    // 간격에 더하는 무작위 편차(초, ±)다(UE RandomDeviation).
    ROCKS_PROPERTY(Edit, Category = "Service") float randomDeviation = 0.1f;
    // 탐색이 이 가지에 들어올 때 tick을 부른다(UE bCallTickOnSearchStart).
    ROCKS_PROPERTY(Edit, Category = "Service") bool callTickOnSearchStart = false;
    // 활성될 때마다 tick 타이머를 다시 잰다(UE bRestartTimerOnEachActivation).
    ROCKS_PROPERTY(Edit, Category = "Service") bool restartTimerOnEachActivation = false;
};

} // namespace rocks
