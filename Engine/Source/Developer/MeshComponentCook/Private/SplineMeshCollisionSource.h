#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <MeshTools/StaticMeshCollisionBuild.h>
#include <World/Physics/BodyShapeElement.h>

namespace rocks {

// 휘기 전의 메시 충돌이다(SplineMeshCollisionCooker가 마지막 하나를 쥔다).
struct SplineMeshCollisionSource {
    explicit SplineMeshCollisionSource(Allocator& allocator) noexcept
        : build(allocator), elements(allocator) {
    }

    // 만든 때의 메시와 의존의 지문이다.
    ContentHash key{};
    StaticMeshCollisionBuild build;
    // 단순 충돌의 원소다. 실행 중 로드 사본과 차례와 값이 같다.
    Array<BodyShapeElement> elements;
};

} // namespace rocks
