// DynamicMesh를 절차 메시의 구간으로 바꾸기다(Docs/Design/DynamicMesh 5.6.2절).
#include "OverlaySet.h"

#include <Core/Math/Color.h>
#include <Core/Math/VectorUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMeshFramework/ProceduralSections.h>
#include <MeshSource/MeshSourceTypes.h>

namespace rocks {

namespace {

constexpr uint32 ProceduralUvLayers = 4;

class ProceduralSectionsBuilder {
public:
    ProceduralSectionsBuilder(const DynamicMesh& mesh,
                              Array<ProceduralMeshSection>& sections) noexcept
        : mesh_(mesh), attributes_(mesh.Attributes()), sections_(sections),
          groups_(sections.GetAllocator()), locals_(sections.GetAllocator()) {
    }

    Result<void> Build() noexcept {
        if (auto added = AddSections(); !added) {
            return added;
        }

        const detail::OverlaySet overlays(attributes_, ProceduralUvLayers);
        auto grouped = groups_.Build(mesh_, [&](const detail::TriangleCorner& left,
                                                const detail::TriangleCorner& right) noexcept {
            return Compare(overlays, left, right);
        });
        if (!grouped) {
            return grouped;
        }

        if (auto added = AddVertices(); !added) {
            return added;
        }

        return AddTriangles();
    }

private:
    uint32 MaterialOf(uint32 triangle) const noexcept {
        const MeshTriangleLayer* const materials = attributes_.MaterialIds();
        return materials == nullptr ? 0 : materials->Get(triangle);
    }

    Result<void> AddSections() noexcept {
        usize count = 0;
        for (const uint32 triangle : mesh_.Triangles()) {
            const usize needed = usize{MaterialOf(triangle)} + 1;
            count = needed > count ? needed : count;
        }

        if (count > MeshMaxPolygonGroups) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        for (usize section = 0; section < count; ++section) {
            if (auto added = sections_.TryEmplaceBack(sections_.GetAllocator()); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return Result<void>::Success();
    }

    int32 Compare(const detail::OverlaySet& overlays, const detail::TriangleCorner& left,
                  const detail::TriangleCorner& right) const noexcept {
        const uint32 first = MaterialOf(left.triangle);
        const uint32 second = MaterialOf(right.triangle);
        if (first != second) {
            return first < second ? -1 : 1;
        }

        if (const int32 difference = overlays.Compare(left, right); difference != 0) {
            return difference;
        }

        // 법선이 없으면 면의 법선을 쓰므로 삼각형마다 따로다. 여기까지 왔으면 두 코너의 법선은
        // 같다.
        if (left.triangle != right.triangle && NormalAt(left) == Vec3()) {
            return left.triangle < right.triangle ? -1 : 1;
        }

        return 0;
    }

    // 길이가 0인 법선은 "계산할 값"이므로 없는 것과 같다. 없으면 0이다.
    Vec3 NormalAt(const detail::TriangleCorner& at) const noexcept {
        const uint32 element = detail::ElementOf(attributes_.Normals(), at);
        return element == InvalidMeshId
                   ? Vec3()
                   : attributes_.Normals()->GetValue(element).NormalizedOr(Vec3());
    }

    ProceduralMeshVertex MakeVertex(const detail::TriangleCorner& at) const noexcept {
        ProceduralMeshVertex vertex;
        vertex.position = Vec3(mesh_.Position(mesh_.TriangleVertices(at.triangle)[at.corner]));

        const Vec3 face = Vec3(mesh_.TriangleNormal(at.triangle)).NormalizedOr(vertex.normal);
        const Vec3 normal = NormalAt(at);
        vertex.normal = normal == Vec3() ? face : normal;

        Vec3 perpendicular;
        Vec3 unused;
        math::FindBestAxisVectors(vertex.normal, perpendicular, unused);
        vertex.tangent.direction = perpendicular;
        const uint32 tangent = detail::ElementOf(attributes_.Tangents(), at);
        if (tangent != InvalidMeshId) {
            const Vec4 value = attributes_.Tangents()->GetValue(tangent);
            vertex.tangent.direction = Vec3(value.x, value.y, value.z).NormalizedOr(perpendicular);
            vertex.tangent.flipBitangent = value.w < 0.0f;
        }

        const uint32 color = detail::ElementOf(attributes_.Colors(), at);
        if (color != InvalidMeshId) {
            const Vec4 value = attributes_.Colors()->GetValue(color);
            vertex.color = LinearColor(value.x, value.y, value.z, value.w).ToSRGB();
        }

        Vec2* const uvs[ProceduralUvLayers] = {&vertex.uv0, &vertex.uv1, &vertex.uv2, &vertex.uv3};
        for (uint32 layer = 0; layer < ProceduralUvLayers; ++layer) {
            const uint32 uv = detail::ElementOf(attributes_.UvLayer(layer), at);
            if (uv != InvalidMeshId) {
                *uvs[layer] = attributes_.UvLayer(layer)->GetValue(uv);
            }
        }

        return vertex;
    }

    Result<void> AddVertices() noexcept {
        if (auto reserved = locals_.TryReserve(groups_.Count()); !reserved) {
            return reserved;
        }

        for (uint32 group = 0; group < groups_.Count(); ++group) {
            const detail::TriangleCorner head = groups_.Head(group);
            const ProceduralMeshVertex vertex = MakeVertex(head);
            if (!vertex.position.IsFinite()) {
                return Result<void>::Failure(ErrorCode::Overflow);
            }

            auto& vertices = sections_[MaterialOf(head.triangle)].vertices;
            if (auto added = locals_.TryPushBack(static_cast<uint32>(vertices.Size())); !added) {
                return Result<void>::Failure(added.Error());
            }

            if (auto added = vertices.TryPushBack(vertex); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddTriangles() noexcept {
        for (const uint32 triangle : mesh_.Triangles()) {
            auto& indices = sections_[MaterialOf(triangle)].indices;
            for (uint32 corner = 0; corner < 3; ++corner) {
                const uint32 group = groups_.Groups()[usize{triangle} * 3 + corner];
                if (auto added = indices.TryPushBack(locals_[group]); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }
        }

        return Result<void>::Success();
    }

    const DynamicMesh& mesh_;
    const MeshAttributes& attributes_;
    Array<ProceduralMeshSection>& sections_;
    detail::CornerGroups groups_;
    // 묶음마다 구간 안의 정점 번호다.
    Array<uint32> locals_;
};

} // namespace

Result<void> BuildProceduralSections(const DynamicMesh& mesh,
                                     Array<ProceduralMeshSection>& sections) noexcept {
    Array<ProceduralMeshSection> built(sections.GetAllocator());
    if (auto finished = ProceduralSectionsBuilder(mesh, built).Build(); !finished) {
        return finished;
    }

    sections = Move(built);
    return Result<void>::Success();
}

} // namespace rocks
