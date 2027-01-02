#pragma once

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraphTools/Meshes/PlantSourceMesh.h>

namespace rocks::plant {

// 노드 하나가 쓰는 메시의 삼각형을 모두 더한 상한이다.
inline constexpr usize PlantNodeTriangleLimit = 2'000'000;

// 식물 그래프의 계획에 메시를 주는 곳이다(Docs/Design/Foliage 16.8절). 제품은 PlantAssetMeshes를
// 쓰고 시험은 손으로 만든 메시를 준다.
//
// 스레드: 계획을 만드는 스레드에서만 부른다.
class PlantMeshSource {
public:
    virtual ~PlantMeshSource() noexcept = default;

    // mesh의 삼각형이다. mesh는 null이 아니다. 기다리지 않는다.
    //
    // 오류: 아직 불러오는 중이면 NotReady(나중에 계획을 다시 만든다), 삼각형이
    // PlantNodeTriangleLimit를 넘으면 CapacityExceeded, 할당 실패 OutOfMemory. 그 밖은 읽을 수 없는
    // 메시다: 없는 에셋 NotFound, 정점이 메모리에 없는 메시 Unsupported 등.
    virtual Result<SharedPtr<const PlantSourceMesh>>
    Find(const SoftObjectRef<StaticMesh>& mesh) noexcept = 0;
};

} // namespace rocks::plant
