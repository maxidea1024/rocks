#include "BasicShapeWriter.h"

#include <Core/Math/MathUtility.h>
#include <MeshTools/Import/BasicShapeMesh.h>

// 기본 도형 메시 짓기 도우미다(Docs/Design/RocksStrata 36.3절 24 STD228).
namespace rocks {

namespace {

// 한 다각형의 최대 코너 수다(뚜껑 — 둘레 조각 수).
constexpr usize BasicShapeMaxPolygonCorners = BasicShapeSides;

} // namespace

Vec2 ShapeRingDirection(uint32 index, uint32 sides) noexcept {
    const float angle =
        math::TwoPi<float> * static_cast<float>(index % sides) / static_cast<float>(sides);
    return Vec2(math::Cos(angle), math::Sin(angle));
}

float ShapeRingU(uint32 index, uint32 sides) noexcept {
    return 1.0f - static_cast<float>(index) / static_cast<float>(sides);
}

BasicShapeWriter::BasicShapeWriter(MeshSource& mesh) noexcept
    : mesh_(mesh), edges_(mesh.GetAllocator()) {
}

Result<void> BasicShapeWriter::Begin() noexcept {
    auto normal =
        mesh_.AddAttribute(MeshElement::Corner, MeshAttributeName::Normal, MeshValueType::Vec3, 1);
    if (!normal) {
        return Result<void>::Failure(normal.Error());
    }

    auto uv = mesh_.AddAttribute(MeshElement::Corner, MeshAttributeName::TexCoord,
                                 MeshValueType::Vec2, 1);
    if (!uv) {
        return Result<void>::Failure(uv.Error());
    }

    auto slot = mesh_.AddAttribute(MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName,
                                   MeshValueType::Name, 1);
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    normal_ = normal.Value();
    uv_ = uv.Value();
    auto group = mesh_.AddPolygonGroup();
    if (!group) {
        return Result<void>::Failure(group.Error());
    }

    return mesh_.SetNameValue(slot.Value(), 0, group.Value(), BasicShapeSlotName);
}

Result<uint32> BasicShapeWriter::Vertex(const Vec3& position) noexcept {
    return mesh_.AddVertex(position);
}

Result<void> BasicShapeWriter::Polygon(Span<const Corner> corners, const Vec3& outward) noexcept {
    const usize count = corners.Size();
    if (count < 3 || count > BasicShapeMaxPolygonCorners) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const Vec3> positions = mesh_.Positions();
    const Vec3 a = positions[corners[0].vertex];
    const Vec3 b = positions[corners[1].vertex];
    const Vec3 c = positions[corners[2].vertex];
    const bool reverse = Dot(Cross(b - a, c - a), outward) > 0.0f;
    uint32 made[BasicShapeMaxPolygonCorners] = {};
    uint32 vertices[BasicShapeMaxPolygonCorners] = {};
    for (usize side = 0; side < count; ++side) {
        const Corner& corner = corners[reverse ? count - 1 - side : side];
        auto added = mesh_.AddCorner(corner.vertex);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        made[side] = added.Value();
        vertices[side] = corner.vertex;
        mesh_.SetVec3(normal_, 0, made[side], corner.normal);
        mesh_.SetVec2(uv_, 0, made[side], corner.uv);
    }

    for (usize side = 0; side < count; ++side) {
        if (auto edge = Edge(vertices[side], vertices[(side + 1) % count]); !edge) {
            return edge;
        }
    }

    auto polygon = mesh_.AddPolygon(Span<const uint32>(made, count), 0);
    if (!polygon) {
        return Result<void>::Failure(polygon.Error());
    }

    for (usize fan = 1; fan + 1 < count; ++fan) {
        if (auto triangle = mesh_.AddTriangle(made[0], made[fan], made[fan + 1], polygon.Value());
            !triangle) {
            return Result<void>::Failure(triangle.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> BasicShapeWriter::Edge(uint32 a, uint32 b) noexcept {
    const uint32 low = a < b ? a : b;
    const uint32 high = a < b ? b : a;
    auto added = edges_.Add((static_cast<uint64>(low) << 32) | high);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (added.Value() == InsertOutcome::AlreadyPresent) {
        return Result<void>::Success();
    }

    auto edge = mesh_.AddEdge(a, b);
    return edge ? Result<void>::Success() : Result<void>::Failure(edge.Error());
}

} // namespace rocks
