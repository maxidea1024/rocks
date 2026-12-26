#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <ProceduralMesh/ProceduralMeshVertex.h>

namespace rocks {

// 머티리얼 하나로 그리는 삼각형 묶음이다(UE FProcMeshSection — Docs/Design/DynamicMesh 3.1절).
// 삼각형 (a, b, c)의 앞면 법선은 Cross(c - a, b - a) 방향이다(정적 메시와 같다. 앞에서 보면 반시계
// 방향이다).
//
// 사용 예:
//   ProceduralMeshSection section(allocator);
//   usize dropped = 0;
//   if (auto built = BuildProceduralSection(streams, indices, section, dropped); !built) { ... }
//
// 저장하는 구간의 상한은 정점과 번호가 각각 1,048,576개(삼각형 349,525개)다. 더 크면 저장할 때
// 오류다. 실행 중에만 쓰는 구간에는 상한이 없다.
ROCKS_STRUCT()
struct ProceduralMeshSection {
    ROCKS_GENERATED_BODY()

    explicit ProceduralMeshSection(Allocator& allocator) noexcept
        : vertices(allocator), indices(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Section", MaxElements = 1048576)
    Array<ProceduralMeshVertex> vertices;
    // 삼각형마다 정점 번호 셋이다.
    ROCKS_PROPERTY(Edit, Category = "Section", MaxElements = 1048576)
    Array<uint32> indices;
    // 이 구간의 삼각형을 컴포넌트의 충돌 메시에 넣는다.
    ROCKS_PROPERTY(Edit, Category = "Section",
                   Help = "Adds the triangles of this section to the collision mesh.")
    bool collisionEnabled = false;
    ROCKS_PROPERTY(Edit, Category = "Section")
    bool visible = true;
};

} // namespace rocks
