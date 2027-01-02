#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <MeshOperations/MeshWeightMap.h>

namespace rocks {

class DynamicMesh;
class MeshOperationStop;

// SmoothMeshImplicit의 설정이다. 기본값은 UE와 같다.
struct MeshImplicitSmoothSettings {
    static constexpr double MaxSmoothness = 100.0;
    static constexpr double MaxVolumeCorrection = 10.0;

    // 다듬는 세기다(0–MaxSmoothness, 쓸 만한 범위는 0–1). 정점 수에 맞춰 늘린다.
    double smoothness = 0.2;
    // 삼각형의 모양을 지켜 UV가 덜 늘어난다. 끄면 정점 사이의 간격도 고르게 한다.
    bool preserveUvs = true;
    // 줄어든 부피를 법선 쪽으로 메우는 거리다(0–MaxVolumeCorrection). 단위는 메시의 크기다
    // (겉넓이가 같은 정육면체의 한 변이 1).
    double volumeCorrection = 0.0;
    // minimum은 가중치 0인 정점의 세기에 곱하는 배수다.
    MeshWeightMap weights{};
};

// 굽음이 가장 작아지는 자리를 한 번에 푼다(UE FCotanSmoothingOp — Docs/Design/MeshModeling 4.3절).
// SmoothMesh를 아주 많이 되풀이한 것만큼 매끈해지면서 원래 모양에 묶여 있다. 경계의 정점은
// 그대로다. 법선 층이 있으면 이음매를 두고 다시 센다.
//
// stop이 참이 되면 성공으로 돌아오고 mesh는 그대로다. 오류(mesh는 그대로다): 설정이 범위를 벗어나면
// InvalidArgument, 풀 행렬이 너무 크면 CapacityExceeded, allocator 오류.
ROCKS_MESHOPERATIONS_API Result<void> SmoothMeshImplicit(DynamicMesh& mesh,
                                                         const MeshImplicitSmoothSettings& settings,
                                                         const MeshOperationStop& stop) noexcept;

} // namespace rocks
