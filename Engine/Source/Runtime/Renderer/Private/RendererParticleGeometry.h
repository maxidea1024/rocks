// 메시가 없는 입자(sprite·ribbon)의 정점 번호와 index 구간이다(Renderer 내부 — Docs/Design/Renderer
// 53.13·53.13b절). index 버퍼는 RendererGpu::ParticleIndexBuffer가 모양마다 하나 만들고, 메시
// pass와 볼륨 안개 voxel화(53.13d절)가 함께 쓴다.
#pragma once

#include <Base/Types.h>
#include <RenderData/RenderRibbonBatch.h>
#include <Renderer/ParticleDrawTable.h>
#include <Renderer/RenderMeshTable.h>

namespace rocks::render {

// 입자 sprite의 정점 번호다(53.13절 FU13 — UE GParticleIndexBuffer와 8정점 cutout의 부채꼴). 정점
// 넷은 (0,0)·(0,1)·(1,1)·(1,0) 순서다(ParticleSprite.rsh).
inline constexpr uint16 SpriteIndices[] = {0, 2, 3, 0, 1, 2, 0, 1, 2, 0, 2, 3,
                                           0, 3, 4, 0, 4, 5, 0, 5, 6, 0, 6, 7};
inline constexpr RenderMeshSection SpriteQuadSection{0, 6};
inline constexpr RenderMeshSection SpriteCutoutSection{6, 18};
inline constexpr uint32 SpriteCutoutVertexCount = 8;
// sprite 머티리얼의 UV 채널 수다(프레임 A·B와 크기 부호를 뺀 A·B).
inline constexpr uint32 SpriteTexCoordCount = 4;
// ribbon 단면 사각형 하나의 정점 번호다(53.13b절 FU13b). 정점은 (구간 시작, 첫 단면 정점)·(시작,
// 둘째)·(끝, 첫)·(끝, 둘째)다(ParticleRibbonMath.rsh). 버퍼는 사각형 MaxRenderRibbonSlicePairs개다.
inline constexpr uint16 RibbonPairIndices[] = {0, 1, 2, 1, 3, 2};
inline constexpr uint32 RibbonIndicesPerPair = 6;
inline constexpr uint32 RibbonVerticesPerPair = 4;
static_assert(MaxRenderRibbonSlicePairs * RibbonVerticesPerPair <= 0x1'0000u);
// ribbon 머티리얼의 UV 채널 수(UV0·UV1)다.
inline constexpr uint32 RibbonTexCoordCount = 2;

// 메시가 없는 입자 그리기(sprite·ribbon)의 index 구간이다.
inline RenderMeshSection ParticleSection(const ParticleDraw& particle) noexcept {
    if (particle.shape == RenderParticleShape::Ribbon) {
        return RenderMeshSection{0, particle.slicePairs * RibbonIndicesPerPair};
    }

    return particle.vertexCount == SpriteCutoutVertexCount ? SpriteCutoutSection
                                                           : SpriteQuadSection;
}

} // namespace rocks::render
