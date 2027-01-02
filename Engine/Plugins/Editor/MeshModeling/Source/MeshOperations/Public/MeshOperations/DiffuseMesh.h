#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

class DynamicMesh;
class MeshOperationStop;

// DiffuseMesh의 설정이다. 기본값은 UE와 같다.
struct MeshDiffusionSettings {
    static constexpr uint32 MaxSteps = 1000;

    // 한 걸음의 시간이다(0–1).
    double strength = 0.8;
    // 되풀이하는 횟수다(0–MaxSteps).
    uint32 steps = 1;
    // 삼각형의 모양을 지켜 UV가 덜 늘어난다. 끄면 평균값 무게를 쓴다.
    bool preserveUvs = true;
};

// 굽음을 확산시켜 작은 굴곡부터 없앤다(UE ComputeSmoothing_BiHarmonic — Docs/Design/MeshModeling
// 4.3절). 걸음이 커도 흔들리지 않는다. 경계의 정점은 그대로다. 법선 층이 있으면 이음매를 두고 다시
// 센다.
//
// stop과 오류는 SmoothMeshImplicit와 같다.
ROCKS_MESHOPERATIONS_API Result<void> DiffuseMesh(DynamicMesh& mesh,
                                                  const MeshDiffusionSettings& settings,
                                                  const MeshOperationStop& stop) noexcept;

} // namespace rocks
