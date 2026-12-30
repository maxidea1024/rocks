#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>

namespace rocks {

class BlackboardComponent;

// BtDecoratorConeCheck 실행 노드다(UE UBTDecorator_ConeCheck — Docs/Design/AiRuntime 8.13절).
class BtRuntimeConeCheck final : public BtRuntimeDecorator {
public:
    // directionFromOriginRotation(방향 선택자 이름이 None)이면 origin 회전 방향을 cone 방향으로
    // 쓴다(UE ConeDirection.IsNone()). 이름이 있는데 풀리지 않은 direction(무효 번호)은 조건
    // 거짓이다.
    BtRuntimeConeCheck(const ValueOrBlackboardKeyFloat& halfAngle, BlackboardKey origin,
                       BlackboardKey direction, bool directionFromOriginRotation,
                       BlackboardKey observed, String description) noexcept;

    struct Memory {
        bool lastRawResult = false;
    };

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<Memory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<Memory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;
    bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                    uint8* memory) const noexcept override;
    void OnBecomeRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    void TickNode(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;
    // `Angle: {각} ({inside|outside} cone)`다(UE DescribeRuntimeValues).
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

private:
    // 두 방향을 구한다(UE CalculateDirection 두 번). 어느 하나라도 없으면 거짓.
    bool Directions(const BehaviorTreeComponent& owner, Vec3d& cone,
                    Vec3d& toObserved) const noexcept;
    bool Condition(const BehaviorTreeComponent& owner) const noexcept;

    ValueOrBlackboardKeyFloat halfAngle_;
    BlackboardKey origin_;
    BlackboardKey direction_;
    BlackboardKey observed_;
    String description_;
    bool directionFromOriginRotation_;
};

} // namespace rocks
