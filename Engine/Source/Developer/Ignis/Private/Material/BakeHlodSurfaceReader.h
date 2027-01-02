#pragma once

#include "BakeHlodSurface.h"
#include "BakeMaterialSlot.h"

#include <Base/Types.h>

namespace rocks::bake_material {

class BakeMaterialEvaluator;
struct BakeHlodProgram;

// 평가한 묶음에서 점마다의 머티리얼 값을 만든다(Docs/Design/Ignis 14.9.12절 "결과 읽기").
// evaluator의 마지막 Evaluate 칸을 빌리므로 묶음마다 새로 만든다. 결정적 부동소수 환경
// (platform::RunWithDeterministicFloatingPoint)에서 쓴다.
//
// 사용 예:
//   const BakeHlodSurfaceReader reader(program, evaluator);
//   const BakeHlodSurface surface = reader.Read(lane, points[lane].isFront);
class ROCKS_IGNIS_API BakeHlodSurfaceReader {
public:
    BakeHlodSurfaceReader(const BakeHlodProgram& program,
                          const BakeMaterialEvaluator& evaluator) noexcept;

    // isFront는 그 칸의 점이 삼각형의 앞면인가다(BakeSupplyPoint::isFront).
    BakeHlodSurface Read(uint32 lane, bool isFront) const noexcept;

private:
    bool IsUnlit(uint32 lane) const noexcept;
    void ReadNormal(uint32 lane, bool isFront, BakeHlodSurface& out) const noexcept;

    const BakeHlodProgram& program_;
    BakeMaterialSlot baseColor_;
    BakeMaterialSlot emissive_;
    BakeMaterialSlot metallic_;
    BakeMaterialSlot specular_;
    BakeMaterialSlot roughness_;
    BakeMaterialSlot ambientOcclusion_;
    BakeMaterialSlot opacityMask_;
    BakeMaterialSlot shadingModel_;
    BakeMaterialSlot normal_;
};

} // namespace rocks::bake_material
