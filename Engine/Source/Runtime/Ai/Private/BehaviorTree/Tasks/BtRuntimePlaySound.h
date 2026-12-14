#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <AudioAssets/SoundSourceRef.h>
#include <Core/Text/String.h>

namespace rocks {

// BtTaskPlaySound 실행 노드다(UE UBTTask_PlaySound — Docs/Design/AiRuntime 8.21절). 만들 때 만든
// 재생 스냅숏을 갖는다(비었으면 실행은 Failed).
class BtRuntimePlaySound final : public BtRuntimeTask {
public:
    BtRuntimePlaySound(SoundSourceRef sound, String description) noexcept;

    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;

private:
    SoundSourceRef sound_;
    String description_;
};

} // namespace rocks
