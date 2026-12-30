#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <MeshRepresentation/MeshDistanceFieldBuild.h>
#include <MeshRepresentation/TriangleBvh.h>
#include <RenderBase/LcgFractionStream.h>

// 메시 표현 빌드(거리장·카드)가 함께 쓰는 삼각형 모으기와 광선 방향이다(Docs/Design/Renderer 37.5a·
// 37.5e절). 결정적 부동소수점 환경 안에서 부른다.
namespace rocks::mesh_representation {

inline constexpr uint32 TriangleCorners = 3;

// 넣기로 한 삼각형과 그 BVH다.
struct RepresentationTriangles {
    explicit RepresentationTriangles(Allocator& allocator) noexcept
        : bvh(allocator), indices(allocator), twoSided(allocator) {
    }

    bool IsEmpty() const noexcept {
        return indices.IsEmpty();
    }

    TriangleBvh bvh;
    // 넣은 삼각형의 정점 번호 셋씩이다(BVH의 삼각형 번호 순서).
    Array<uint32> indices;
    // 삼각형마다 양면인지다.
    Array<uint8> twoSided;
    // 한 면 삼각형이 하나라도 있는지다.
    bool anyOneSided = false;
    // 넣지 않은 섹션까지 센 양면 삼각형이 넷에 하나 이상이다(또는 모두 양면으로 본다).
    bool mostlyTwoSided = false;
};

// 구간이 index 안이고 index가 정점 안인지다.
bool ValidTriangles(Span<const Vec3> positions, Span<const uint32> indices,
                    Span<const MeshDistanceFieldSection> sections) noexcept;

// included 섹션의 삼각형 가운데 넓이가 있는 것을 모으고 BVH를 만든다. 하나도 없으면 out이 비어 있고
// 성공이다. 오류: 할당 실패.
Result<void> CollectTriangles(Span<const Vec3> positions, Span<const uint32> indices,
                              Span<const MeshDistanceFieldSection> sections, bool asIfTwoSided,
                              RepresentationTriangles& out) noexcept;

// +Z 반구를 grid × grid 층으로 나눈 방향이다. out은 grid × grid개다. random은 UE와 같은 수열이고
// 부른 만큼 나아간다.
void FillHemisphereDirections(render::LcgFractionStream& random, uint32 grid,
                              Span<Vec3d> out) noexcept;

} // namespace rocks::mesh_representation
