#pragma once

#include <Ai/BehaviorTree/BtTaskNode.h>
#include <AudioAssets/SoundSource.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// controller Pawn의 root component에 붙은 소리를 재생하고 곧바로 끝나는 task다(UE UBTTask_PlaySound
// — Docs/Design/AiRuntime 8.21절). AudioWorldSubsystem::SpawnSoundAttached가 만든 component는
// 재생이 끝나면 사라진다. 사운드는 BT 에셋의 hard 참조이고 template을 만들 때 재생 스냅숏을 만든다.
// World 오디오가 없거나(서버·시험) 사운드가 없으면 Failed다.
ROCKS_CLASS()
class ROCKS_AI_API BtTaskPlaySound final : public BtTaskNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskPlaySound(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 재생할 사운드다(UE SoundToPlay — sound graph·clip 어느 것이든).
    ROCKS_PROPERTY(Edit, Category = "Node") ObjectRef<SoundSource> soundToPlay;
};

} // namespace rocks
