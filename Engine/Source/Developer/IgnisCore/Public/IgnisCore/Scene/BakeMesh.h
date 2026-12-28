#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Object/AssetId.h>

namespace rocks {

// 메시 section이다: 삼각형 범위다. 머티리얼은 인스턴스마다 다르므로(컴포넌트 override) 인스턴스가
// 담는다(BakeInstance::firstMaterial).
struct BakeMeshSection {
    uint32 firstIndex = 0;
    uint32 triangleCount = 0;

    friend constexpr bool operator==(const BakeMeshSection&,
                                     const BakeMeshSection&) noexcept = default;
};

// 굽기 LOD 하나의 기하다(Docs/Design/Ignis 4.4·14.8.3절). 같은 메시 에셋의 같은 모양과 LOD는
// 장면에 한 번만 담고 인스턴스가 번호로 가리킨다. 좌표는 메시 지역 공간(cm)이다.
//
// 길이 규칙: normals·tangents·uv0은 positions와 같다. lightmapUvs·colors는 비거나 같다(라이트맵을
// 받지 않는 가림 메시는 lightmapUvs가 빈다). indices는 3의 배수이고 값은 positions 번호다.
// tangents의 w는 쌍법선 부호(±1)다. colors는 선형 색이다.
//
// 예:
//   BakeMesh& mesh = *scene.meshes.TryEmplaceBack(scene.meshes.GetAllocator()).Value();
//   mesh.asset = boxAsset;
//   (void)mesh.positions.TryPushBack(Vec3(0.0f, 0.0f, 0.0f));
struct BakeMesh {
    explicit BakeMesh(Allocator& allocator) noexcept
        : positions(allocator), normals(allocator), tangents(allocator), uv0(allocator),
          lightmapUvs(allocator), colors(allocator), indices(allocator), sections(allocator) {
    }

    // 메시 에셋, 모양 번호, 굽기 LOD 번호다(이 순서가 장면 안 정렬 키). variant는 같은 에셋에서
    // 나온 다른 모양을 가른다: 0은 에셋 그대로이고 1부터는 스플라인으로 휜 모양이다.
    AssetId asset;
    uint32 variant = 0;
    uint32 lod = 0;
    Array<Vec3> positions;
    Array<Vec3> normals;
    Array<Vec4> tangents;
    Array<Vec2> uv0;
    Array<Vec2> lightmapUvs;
    Array<LinearColor> colors;
    Array<uint32> indices;
    Array<BakeMeshSection> sections;
};

} // namespace rocks
