#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <MeshOperations/MeshWeightMap.h>

namespace rocks {

class DynamicMesh;
class MeshOperationStop;

// SmoothMesh의 설정이다. 기본값은 UE와 같다.
struct MeshSmoothSettings {
    static constexpr uint32 MaxSteps = 1000;

    // 한 걸음에 이웃의 가운데로 가는 몫이다(0–1). 작으면 가는 부분이 덜 무너진다.
    double strength = 0.8;
    // 되풀이하는 횟수다(0–MaxSteps).
    uint32 steps = 10;
    // 경계의 정점도 경계를 따라 다듬는다. 끄면 그대로 둔다.
    bool smoothBoundary = true;
    // minimum은 가중치 0인 정점의 세기에 곱하는 배수다.
    MeshWeightMap weights{};
};

// 정점을 이웃의 가운데 쪽으로 되풀이해 옮긴다(UE ComputeSmoothing_Forward, 고른 가중치 —
// Docs/Design/MeshModeling 4.3절). 한 걸음의 모든 정점이 앞 걸음의 자리를 본다. 경계의 정점은
// 경계의 정점만 이웃으로 본다. 삼각형이 없는 정점은 그대로다. 법선 층이 있으면 이음매를 두고 다시
// 센다.
//
// 사용 예:
//   if (auto smoothed = SmoothMesh(mesh, {.strength = 0.5, .steps = 20}, stop); !smoothed) {
//       return smoothed;
//   }
//
// stop이 참이 되면 걸음 사이에서 성공으로 돌아오고 mesh는 그대로다. 오류(mesh는 그대로다): 설정이
// 범위를 벗어나면 InvalidArgument, allocator 오류.
ROCKS_MESHOPERATIONS_API Result<void> SmoothMesh(DynamicMesh& mesh,
                                                 const MeshSmoothSettings& settings,
                                                 const MeshOperationStop& stop) noexcept;

} // namespace rocks
