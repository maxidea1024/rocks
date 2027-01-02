#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Material/MaterialBase.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>

// 메시가 된 나무다(Docs/Design/Foliage 17.2절). Mesh Builder 노드가 만들고, 그 뒤의 노드가 읽는다.
namespace rocks::plant {

// 몸의 뼈대의 점이 자랄 때의 뼈대에서 어디였는지다.
struct PlantBodyOrigin {
    // 자랄 때의 점이다. 더한 점이면 그 점이 든 가지에서 바로 앞의 것이다.
    uint32 point = 0;
    // 가지를 따라 다음 원래 점까지의 비율이다. 0 이상 1 미만이고, 원래 점이면 0이다.
    float fraction = 0.0f;

    bool operator==(const PlantBodyOrigin& other) const noexcept = default;
};

struct PlantTrunkVertex {
    static constexpr usize UvCount = 3;

    Vec3 position;
    Vec3 normal;
    // 0은 나무껍질 그림, 1은 가지마다 이어진 그림, 2는 뿌리에서 잰 길이(m)와 굵기의 비율이다.
    Vec2 uvs[UvCount];
    // PlantBody::skeleton의 점이다. 한 점에 붙은 가지들의 첫 고리는 모두 그 점을 적는다.
    uint32 point = 0;

    bool operator==(const PlantTrunkVertex& other) const noexcept = default;
};

// 가지 하나의 정점과 삼각형이다. 메시가 없는 가지면 수가 0이다.
struct PlantTrunkPart {
    uint32 firstVertex = 0;
    uint32 vertexCount = 0;
    uint32 firstIndex = 0;
    uint32 indexCount = 0;
    // PlantBody::materials의 색인이다.
    uint32 slot = 0;

    bool operator==(const PlantTrunkPart& other) const noexcept = default;
};

// 줄기와 가지의 메시다. parts는 뼈대의 가지와 차례가 같고, 정점과 색인은 그 차례대로 이어진다.
struct PlantTrunkMesh {
    static constexpr usize MaxVertices = 4000000;

    explicit PlantTrunkMesh(Allocator& allocator) noexcept
        : vertices(allocator), indices(allocator), parts(allocator) {
    }

    Array<PlantTrunkVertex> vertices;
    // 셋이 삼각형 하나다. 감김은 엔진의 메시와 같다.
    Array<uint32> indices;
    Array<PlantTrunkPart> parts;
};

// 사용 예(가지마다 정점을 돈다):
//   for (usize branch = 0; branch < body.mesh.parts.Size(); ++branch) {
//       const PlantTrunkPart& part = body.mesh.parts[branch];
//       Use(body.mesh.vertices.View().Slice(part.firstVertex, part.vertexCount));
//   }
//
// 스레드: 고치지 않는 동안 여러 스레드가 함께 읽을 수 있다.
struct PlantBody {
    explicit PlantBody(Allocator& allocator) noexcept
        : skeleton(allocator), origins(allocator), baseRadii(allocator), mesh(allocator),
          materials(allocator) {
    }

    // 배열들이 차지한 바이트다.
    ROCKS_PLANTGRAPHTOOLS_API usize ByteSize() const noexcept;

    // 굵기를 고치고 점을 더하고 구부린 뼈대다. 자랄 때의 점은 색인과 눈 번호가 그대로다.
    PlantSkeleton skeleton;
    // skeleton.points와 길이가 같다.
    Array<PlantBodyOrigin> origins;
    // 가지마다 시작하는 굵기(cm)다. 줄기가 아닌 가지의 첫 점에는 부모의 굵기가 적혀 있다.
    Array<float> baseRadii;
    PlantTrunkMesh mesh;
    // 슬롯의 머티리얼이다. 빈 것일 수 있다.
    Array<SoftObjectRef<MaterialBase>> materials;
};

} // namespace rocks::plant
