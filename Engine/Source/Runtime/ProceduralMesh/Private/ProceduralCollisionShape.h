#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/TriangleMeshData.h>

namespace rocks::detail {

// 절차 메시 컴포넌트의 충돌 형상이다(Docs/Design/DynamicMesh 4.6절): 볼록 원소들과, 삼각형이 있으면
// 마지막의 메시 원소 하나. 컴포넌트가 바뀐 뒤에도 body는 새 형상이 준비될 때까지 이것을 쓴다.
struct ProceduralCollisionShape {
    explicit ProceduralCollisionShape(Allocator& allocator) noexcept
        : elements(allocator), movedVertices(allocator) {
    }

    // 삼각형이 없으면 null이다.
    const TriangleMeshData* Triangles() const noexcept {
        return elements.IsEmpty() ? nullptr : elements.Last().triangles.Get();
    }

    Array<BodyShapeElement> elements;
    // 만들 때의 구간 수다. 삼각형의 재질 슬롯은 모두 이보다 작다.
    usize sectionCount = 0;
    // body에 정점만 보낸 뒤의 정점이다. 비었으면 원소의 정점이 그대로다. 매 프레임 바꾸는 메시가
    // 번호까지 복사하지 않게 따로 두고, body를 다시 만들 때 원소에 넣는다.
    Array<Vec3d> movedVertices;
};

// 삼각형 메시의 정점만 바꾼 사본이다. 나머지 원소는 나눠 쓴다. shape에 삼각형이 있고 정점 수가
// 같아야 한다. 오류: 할당 실패.
Result<SharedPtr<ProceduralCollisionShape>> WithVertices(const ProceduralCollisionShape& shape,
                                                         Span<const Vec3d> vertices,
                                                         Allocator& allocator) noexcept;

} // namespace rocks::detail
