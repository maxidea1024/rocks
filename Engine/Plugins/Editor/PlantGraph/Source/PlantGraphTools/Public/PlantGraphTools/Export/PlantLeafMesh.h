#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Material/MaterialBase.h>
#include <Object/SoftObjectRef.h>

// 내보낼 나무에 놓인 잎 메시 하나의 내용이다(Docs/Design/Foliage 19.3절). 내보내는 쪽이 에셋에서
// 읽어 채운다.
namespace rocks::plant {

struct PlantLeafSlot {
    explicit PlantLeafSlot(Allocator& allocator) noexcept : name(allocator), material(allocator) {
    }

    String name;
    SoftObjectRef<MaterialBase> material;
};

// 한 슬롯을 쓰는 삼각형들이다.
struct PlantLeafSection {
    uint32 firstIndex = 0;
    uint32 indexCount = 0;
    // PlantLeafMesh::slots의 색인이다.
    uint32 slot = 0;
};

// 가장 자세한 LOD의 삼각형이다. 색인은 모두 정점의 수보다 작다.
struct PlantLeafGeometry {
    explicit PlantLeafGeometry(Allocator& allocator) noexcept
        : positions(allocator), normals(allocator), uvs(allocator), colors(allocator),
          indices(allocator), sections(allocator) {
    }

    Array<Vec3> positions;
    // positions와 길이가 같다.
    Array<Vec3> normals;
    uint32 uvChannels = 0;
    // 채널 c의 정점 v는 uvs[c × 정점의 수 + v]다.
    Array<Vec2> uvs;
    // 비었거나 positions와 길이가 같다.
    Array<Vec4> colors;
    Array<uint32> indices;
    Array<PlantLeafSection> sections;
};

struct PlantLeafMesh {
    explicit PlantLeafMesh(Allocator& allocator) noexcept
        : name(allocator), slots(allocator), geometry(allocator) {
    }

    // 에셋의 이름이다.
    String name;
    Array<PlantLeafSlot> slots;
    // 이 메시를 부품으로 한 번 붙일 때 쿠킹이 세는 붙임의 수다. 조립 메시면 그 안의 것까지다.
    uint32 attachmentCount = 1;
    // 잎을 펼칠 때만 채운다.
    PlantLeafGeometry geometry;
};

} // namespace rocks::plant
