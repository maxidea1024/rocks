#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <Animation/AnimationClip.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>
#include <WorldIntegration/Components/AnimationMode.h>

namespace rocks {

// BtTaskPlayAnimation 실행 노드다(UE UBTTask_PlayAnimation — Docs/Design/AiRuntime 8.21절).
class BtRuntimePlayAnimation final : public BtRuntimeTask {
public:
    BtRuntimePlayAnimation(SoftObjectRef<AnimationAsset> clip,
                           const ValueOrBlackboardKeyBool& looping,
                           const ValueOrBlackboardKeyBool& nonBlocking,
                           String description) noexcept;

    struct Memory {
        ObjectHandle mesh;
        double elapsed = 0.0;
        // 클립 재생 길이(초)다. NaN이면 아직 모른다(로드 대기).
        float playLength = 0.0f;
        rocks::AnimationMode previousMode = rocks::AnimationMode::AnimationBlueprint;
        bool looping = false;
    };

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<Memory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<Memory>::Alignment;
    }

    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    void TickTask(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;
    BtNodeResult AbortTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;

private:
    // 이전 모드가 애니메이션 그래프였으면 mesh를 그 모드로 되돌린다(UE CleanUp).
    void CleanUp(BehaviorTreeComponent& owner, const Memory& state) const noexcept;

    SoftObjectRef<AnimationAsset> clip_;
    ValueOrBlackboardKeyBool looping_;
    ValueOrBlackboardKeyBool nonBlocking_;
    String description_;
};

} // namespace rocks
