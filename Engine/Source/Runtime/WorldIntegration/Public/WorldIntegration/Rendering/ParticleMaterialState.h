#pragma once

#include <RenderData/RenderIds.h>
#include <WorldIntegration/Rendering/ParticleResourceState.h>

namespace rocks {

// 입자 행 머티리얼 칸 하나의 렌더 id와 상태다(RenderSceneSubsystem::ParticleMaterialOf). id는
// Ready일 때만 쓰고, null 참조·Failed면 null(엔진 기본 머티리얼)이다.
struct ParticleMaterialState {
    render::RenderMaterialId id;
    ParticleResourceState state = ParticleResourceState::Pending;
};

} // namespace rocks
