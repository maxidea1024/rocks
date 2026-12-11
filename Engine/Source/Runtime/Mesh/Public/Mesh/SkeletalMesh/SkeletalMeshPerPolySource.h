#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

// 스킨 메시 per-poly 충돌 원천이다(Docs/Design/PhysicsModule 9.9.1절 PH9e2a — UE
// USkeletalMesh::GetPhysicsTriMeshData와 CPU skinning 입력). 쿠킹 LOD 0에서 꺼낸 쉬는 자세 정점,
// 삼각형, 삼각형별 머티리얼 슬롯, 정점별 영향이다. 물리는 정점을 자세마다 skinning해 삼각형 메시를
// 다시 만든다.
//
// 사용 예(CPU skinning):
//   for (uint32 vertex = 0; vertex < source.vertices.Size(); ++vertex) {
//       for (uint32 slot = 0; slot < source.influencesPerVertex; ++slot) {
//           const usize at = vertex * source.influencesPerVertex + slot;
//           if (source.influenceWeights[at] == 0.0f) { continue; }  // 빈 칸
//           skinned += bones[source.influenceBones[at]].TransformPoint(source.vertices[vertex]) *
//                      source.influenceWeights[at];
//       }
//   }
//
// 스레드: 값 타입이다(동기화 없음). 로드 사본에 넣은 뒤에는 바꾸지 않는다.
namespace rocks {

struct SkeletalMeshPerPolySource {
    explicit SkeletalMeshPerPolySource(Allocator& allocator) noexcept
        : vertices(allocator), indices(allocator), materialSlots(allocator),
          influenceBones(allocator), influenceWeights(allocator) {
    }

    // LOD 0 쉬는 자세 정점 위치(메시 공간 cm)다.
    Array<Vec3d> vertices;
    // 삼각형마다 정점 번호 셋이다(v0·v1을 바꾼 기하 앞면 순서 — UE bFlipNormals). 모든 렌더 섹션의
    // 삼각형이다(섹션 충돌 표지·cloth로 거르지 않는다 — UE).
    Array<uint32> indices;
    // 삼각형마다 섹션 머티리얼 슬롯 번호다(쿠킹 값은 이미 lodMaterialMap을 적용했다).
    Array<uint16> materialSlots;
    // 정점당 영향 칸 수(4 또는 8)다.
    uint32 influencesPerVertex = 0;
    // 정점 × 칸 순의 메시 뼈 번호(LOD bone map으로 푼 값)와 가중치(형식 합으로 나눈 [0, 1] — 정규화
    // 없음, 빈 칸은 0)다.
    Array<uint16> influenceBones;
    Array<float> influenceWeights;
};

} // namespace rocks
