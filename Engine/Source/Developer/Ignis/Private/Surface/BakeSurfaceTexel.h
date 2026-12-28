#pragma once

#include "../Material/BakeMaterialSlot.h"
#include "BakeSurfacePass.h"

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

struct BakeSurfaceChannels;

} // namespace rocks

namespace rocks::bake_material {

class BakeMaterialEvaluator;

} // namespace rocks::bake_material

namespace rocks::bake_surface {

struct BakeSurfacePlan;

// 채널에 담는 float16 bit다. 유한 범위를 넘는 값은 최대 유한값으로 자르고 NaN은 0이다.
ROCKS_IGNIS_API uint16 StoredBakeChannelValue(float value) noexcept;

// 평가한 묶음에서 칸마다의 채널 값을 만든다(Docs/Design/Ignis 14.9.5절 "채널" 테이블). 결과가 없는
// 값은 UE 미연결 기본값이다: 색 0, 불투명도 1, 노멀 (0, 0, 1). evaluator의 마지막 Evaluate 칸을
// 빌리므로 묶음마다 새로 만든다. 결정적 부동소수 환경에서 쓴다.
class BakeSurfaceTexel {
public:
    BakeSurfaceTexel(const BakeSurfacePlan& plan, const BakeSurfacePass& pass,
                     const bake_material::BakeMaterialEvaluator& evaluator) noexcept;

    // lane 칸의 채널 값을 channels의 element번째 자리에 쓴다(pass의 채널만).
    void Store(uint32 lane, usize element, BakeSurfaceChannels& channels) const noexcept;

private:
    bool IsUnlit(uint32 lane) const noexcept;
    float Opacity(uint32 lane) const noexcept;
    Vec3 Transmission(uint32 lane) const noexcept;

    const BakeSurfacePlan& plan_;
    const BakeSurfacePass& pass_;
    bake_material::BakeMaterialSlot baseColor_;
    bake_material::BakeMaterialSlot emissive_;
    bake_material::BakeMaterialSlot normal_;
    bake_material::BakeMaterialSlot shadingModel_;
    bake_material::BakeMaterialSlot opacity_;
    bake_material::BakeMaterialSlot opacityMask_;
};

} // namespace rocks::bake_surface
