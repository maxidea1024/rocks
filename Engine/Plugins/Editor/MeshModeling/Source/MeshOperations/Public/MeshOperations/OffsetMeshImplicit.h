#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <MeshOperations/MeshWeightMap.h>

namespace rocks {

class DynamicMesh;
class MeshOperationStop;

// OffsetMeshImplicit의 설정이다. 기본값은 UE와 같다.
struct MeshImplicitOffsetSettings {
    static constexpr double MaxSmoothness = 100.0;

    // 법선 쪽으로 미는 거리다(cm). 음수면 안으로 민다.
    double distance = 1.0;
    // 민 자리에 얼마나 붙들어 두는지다(0–MaxSmoothness). 이름은 UE를 따르지만, 크면 민 자리에
    // 가깝고 작으면 원래 면의 굴곡을 지킨다.
    double smoothness = 0.2;
    // 삼각형의 모양을 지켜 UV가 덜 늘어난다.
    bool preserveUvs = true;
    // minimum은 가중치 0인 정점의 거리다(MeshOffsetSettings와 같다).
    MeshWeightMap weights{.minimum = 1.0};
};

// 원래 면의 굴곡을 지키면서 법선 쪽으로 민다(UE FLaplacianOffsetMeshOp — Docs/Design/MeshModeling
// 4.3절). 경계의 정점은 그대로다. 법선 층이 있으면 이음매를 두고 다시 센다.
//
// stop과 오류는 SmoothMeshImplicit와 같다.
ROCKS_MESHOPERATIONS_API Result<void> OffsetMeshImplicit(DynamicMesh& mesh,
                                                         const MeshImplicitOffsetSettings& settings,
                                                         const MeshOperationStop& stop) noexcept;

} // namespace rocks
