#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/CookedShape.h>
#include <World/Physics/TriangleMeshData.h>
#include <World/Physics/TriangleUvData.h>

namespace rocks {

// 정적 메시 컴포넌트의 충돌 형상 소스다(Docs/Design/EngineRuntime 46.5절 —
// StaticMeshComponent::CollisionShapes). 보통은 로드 사본의 값이고, 메시를 바꿔 놓는 파생 클래스는
// 바꾼 값을 준다. 단순·복잡 충돌의 역할과 재질은 기반이 정한다.
struct StaticMeshCollisionShapes {
    // 단순 충돌 원소다(컴포넌트 공간, scale 전 cm). 그 컴포넌트가 바뀌기 전까지 유효하다.
    Span<const BodyShapeElement> elements;
    // 복잡 충돌 삼각형이다. 둘 중 하나만 있어도 되고, 둘 다 비면 복잡 형상이 없다.
    SharedPtr<TriangleMeshData> triangles;
    SharedPtr<CookedShape> cookedTriangles;
    // 복잡 충돌 삼각형의 모서리 UV다. 메시가 물리 재질 마스크를 쓰지 않으면 비어 있다.
    SharedPtr<const TriangleUvData> triangleUvs;

    bool HasTriangles() const noexcept {
        return static_cast<bool>(triangles) || static_cast<bool>(cookedTriangles);
    }
};

} // namespace rocks
