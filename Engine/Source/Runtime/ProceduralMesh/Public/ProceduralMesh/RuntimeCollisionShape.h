#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/TriangleMeshData.h>

namespace rocks {

// 실행 중에 바뀌는 메시의 충돌 형상이다(Docs/Design/DynamicMesh 4.6절): 단순 충돌 원소들과,
// 삼각형이 있으면 마지막의 메시 원소 하나. 메시가 바뀐 뒤에도 body는 새 형상이 준비될 때까지 이것을
// 쓴다. RuntimeCollisionMeshComponent::BuildCollisionShape가 elements, faceIds, faceVersion만
// 채운다. 나머지는 기반이 쓴다.
struct RuntimeCollisionShape {
    explicit RuntimeCollisionShape(Allocator& allocator) noexcept
        : elements(allocator), faceIds(allocator), movedVertices(allocator) {
    }

    // 삼각형이 없으면 null이다.
    const TriangleMeshData* Triangles() const noexcept {
        return elements.IsEmpty() ? nullptr : elements.Last().triangles.Get();
    }

    Array<BodyShapeElement> elements;
    // 삼각형 메시의 면마다 파생 클래스가 붙인 번호다. 맞은 면에서 제 메시의 삼각형을 찾을 때 쓴다.
    // 쓰지 않는 파생 클래스는 비워 둔다.
    Array<uint32> faceIds;
    // faceIds를 적을 때의 메시 버전이다. 번호를 다시 쓰는 메시에서 앞 번호를 가려낸다.
    uint64 faceVersion = 0;
    // 만들 때의 머티리얼 슬롯 수다. 삼각형의 재질 슬롯은 모두 이보다 작다.
    usize slotCount = 0;
    // body에 정점만 보낸 뒤의 정점이다. 비었으면 원소의 정점이 그대로다. 매 프레임 바꾸는 메시가
    // 번호까지 복사하지 않게 따로 두고, body를 다시 만들 때 원소에 넣는다.
    Array<Vec3d> movedVertices;
};

} // namespace rocks
