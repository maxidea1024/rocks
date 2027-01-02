#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <MeshOperations/MeshWeightMap.h>

namespace rocks {

class DynamicMesh;
class MeshOperationStop;

// OffsetMesh의 설정이다. 기본값은 UE와 같다.
struct MeshOffsetSettings {
    static constexpr uint32 MaxSteps = 1000;

    // 법선 쪽으로 미는 거리다(cm). 음수면 안으로 민다.
    double distance = 1.0;
    // 거리를 나누는 걸음의 수다(0–MaxSteps, 0은 1과 같다). 걸음마다 법선을 다시 세므로 굽은 자리가
    // 덜 꼬인다.
    uint32 steps = 10;
    // 경계의 정점도 민다.
    bool moveBoundary = true;
    // 걸음마다 이웃의 가운데로 당기는 몫이다(0–1). 걸음이 하나면 쓰지 않는다.
    double smoothing = 0.0;
    // 당긴 정점을 당기기 전의 면으로 되돌린다. 거리가 더 고르지만 느리다.
    bool reproject = false;
    // 원래 면을 남겨 두께가 있는 껍질을 만든다.
    bool createShell = false;
    // minimum은 가중치 0인 정점의 거리다. distance보다 멀리는 밀지 않고 방향은 distance를 따른다.
    MeshWeightMap weights{.minimum = 1.0};
};

// 정점을 법선 쪽으로 민다(UE FIterativeOffsetMeshOp — Docs/Design/MeshModeling 4.3절). 삼각형이
// 없는 정점은 그대로다. 법선 층이 있으면 이음매를 두고 다시 센다.
//
// createShell이면 원래 면의 사본이 뒤에 붙고(번호는 원래 번호 + 지금의 번호 상한), 열린 경계는 띠로
// 잇는다. 띠의 머티리얼과 색은 붙은 면의 것이고, 모든 묶음 층에서 새 묶음 하나다. UV는 경계의
// 길이를 따라 편다. moveBoundary가 거짓이면 띠 대신 두 경계를 붙인다. 붙일 수 없는 모서리(삼각형
// 하나뿐인 조각)는 같은 자리에 겹친 채 남는다. 가중치와 morph는 사본이 함께 갖는다.
//
// 사용 예(옷을 1cm 띄운다):
//   if (auto moved = OffsetMesh(mesh, {.distance = 1.0}, stop); !moved) { return moved; }
//
// stop이 참이 되면 걸음 사이에서 성공으로 돌아오고 mesh는 그대로다. 오류: 설정이 범위를 벗어나거나
// 민 자리가 유한하지 않으면 InvalidArgument(mesh는 그대로다), allocator 오류(껍질을 만들다 실패하면
// mesh는 반쯤 고친 채일 수 있다).
ROCKS_MESHOPERATIONS_API Result<void> OffsetMesh(DynamicMesh& mesh,
                                                 const MeshOffsetSettings& settings,
                                                 const MeshOperationStop& stop) noexcept;

} // namespace rocks
