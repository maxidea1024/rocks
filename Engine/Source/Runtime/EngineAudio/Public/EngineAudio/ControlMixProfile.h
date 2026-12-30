#pragma once

#include <Core/Containers/Array.h>
#include <EngineAudio/ControlMixProfileStage.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// 플레이어가 저장한 컨트롤 믹스 값 한 벌이다(Docs/Design/AudioSystem 3.65.3절 — UE
// SaveMixToProfile이 쓰는 ini 파일 하나). 믹스 하나에 번호가 다른 프로필을 여럿 둘 수 있다.
// AudioEngineSubsystem의 SaveControlMixProfile이 만든다.
ROCKS_STRUCT()
struct ControlMixProfile {
    ROCKS_GENERATED_BODY()

    explicit ControlMixProfile(Allocator& allocator) noexcept : stages(allocator) {
    }

    // ControlMix 에셋이다.
    ROCKS_PROPERTY() AssetId mix {};
    // 프로필 번호다(0–MaxControlMixProfileIndex).
    ROCKS_PROPERTY() uint32 index = 0;
    ROCKS_PROPERTY() Array<ControlMixProfileStage> stages;
};

} // namespace rocks
