#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// 삼각형 메시 하나의 최소 정점 수다.
inline constexpr usize TriangleMeshMinVertices = 3;
// 삼각형 하나의 index 수다.
inline constexpr usize TriangleMeshIndicesPerTriangle = 3;

// 삼각형 메시 원소의 정점·삼각형이다(Docs/Design/PhysicsModule 7.1.29절 — UE complex 충돌
// trimesh). 정점은 원소 공간 cm이고 indices는 삼각형마다 정점 번호 셋이다(3의 배수). 삼각형 순서는
// 기하 앞면 순서(앞면 법선 Cross(b − a, c − a) — 어댑터 경계 4절)다. 렌더 메시에서 옮길 때는 두
// 정점을 바꾼다(UE bFlipNormals). 만든 뒤 바꾸지 않는다: 물리 장면이 원소 사본을 들고 있으므로
// BodyShapeElement가 SharedPtr로 나눠 쥔다.
//
// 사용 예:
//   auto mesh = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
//   mesh.Value()->vertices.TryPushBack(a);  // b, c도
//   mesh.Value()->indices.TryPushBack(0);   // 1, 2도
//   geometry.Add(BodyShapeElement::TriangleMesh(Move(mesh.Value())));
struct TriangleMeshData {
    explicit TriangleMeshData(Allocator& allocator) noexcept
        : vertices(allocator), indices(allocator), materialSlots(allocator) {
    }

    Array<Vec3d> vertices;
    Array<uint32> indices;
    // 삼각형마다 컴포넌트 머티리얼 슬롯 번호다(PhysicsModule 7.1.32절 PH7b2 — 섹션 materialIndex,
    // UE face 재질 index). 비면 삼각형별 재질이 없다(모든 삼각형이 부분 재질). 있으면 길이는 삼각형
    // 수다. 슬롯 재질 값은 body 부분의 삼각형 재질 표(BodyCreateDesc::triangleMaterials)에서
    // 고른다.
    Array<uint16> materialSlots;
};

} // namespace rocks
