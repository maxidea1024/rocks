#include "BakeSupplyGeometry.h"

#include "BakeSupplyCanvas.h"

namespace rocks::bake_material_supply_geometry {

namespace {

// texel 중심이다.
constexpr double TexelCenter = 0.5;

// lane 칸의 quad 번호다.
uint32 QuadOf(uint32 lane) noexcept {
    const uint32 x = lane % bake_material::BakeMaterialGridSide;
    const uint32 y = lane / bake_material::BakeMaterialGridSide;
    return (y / bake_material::BakeMaterialQuadLanes) * bake_material::BakeMaterialQuadSide +
           x / bake_material::BakeMaterialQuadLanes;
}

} // namespace

} // namespace rocks::bake_material_supply_geometry

namespace rocks::bake_material {

BakeNoScaleAxes NoScaleAxesOf(const BakeSupplyInstance& instance) noexcept {
    const Mat4d& matrix = instance.localToWorld;
    BakeNoScaleAxes axes;
    axes.x = matrix.GetScaledAxis(0).NormalizedOr(Vec3d::Zero());
    axes.y = matrix.GetScaledAxis(1).NormalizedOr(Vec3d::Zero());
    axes.z = matrix.GetScaledAxis(2).NormalizedOr(Vec3d::Zero());
    return axes;
}

Span<const BakeSupplyPoint> PointsOf(const BakeSupplyState& state) noexcept {
    return state.place.points.IsEmpty() ? state.place.pointQuads : state.place.points;
}

uint32 TriangleOf(const BakeSupplyState& state, uint32 lane) noexcept {
    const Span<const BakeSupplyPoint> points = PointsOf(state);
    return points.IsEmpty()
               ? state.place.quads[bake_material_supply_geometry::QuadOf(lane)].triangle
               : points[lane].triangle;
}

bool SampleOf(const BakeSupplyState& state, const BakeMaterialBatch& batch, uint32 lane,
              BakeSupplySample& out) noexcept {
    out = BakeSupplySample{};
    if (batch.kind == BakeMaterialBatchKind::Vertex) {
        out.vertices[0] = state.place.vertices[lane];
        return true;
    }

    const usize first = static_cast<usize>(TriangleOf(state, lane)) * BakeMaterialCorners;
    if (batch.corner < BakeMaterialCorners) {
        out.vertices[0] = state.mesh->indices[first + batch.corner];
        return true;
    }

    if (batch.barycentrics == nullptr) {
        return false;
    }

    for (uint32 corner = 0; corner < BakeMaterialCorners; ++corner) {
        out.vertices[corner] = state.mesh->indices[first + corner];
    }

    out.interpolated = true;
    out.b1 = batch.barycentrics[lane * BakeMaterialBarycentrics];
    out.b2 = batch.barycentrics[lane * BakeMaterialBarycentrics + 1];
    return true;
}

Vec2 MeshTexCoord(const BakeSupplyMesh& mesh, uint32 channel, uint32 vertex) noexcept {
    if (mesh.texCoordChannels == 0) {
        return Vec2(0.0f, 0.0f);
    }

    const uint32 clamped = channel < mesh.texCoordChannels ? channel : mesh.texCoordChannels - 1;
    return mesh.texCoords[static_cast<usize>(clamped) * mesh.VertexCount() + vertex];
}

BakeSurfaceBasis SurfaceBasis(const BakeSupplyState& state, const BakeNoScaleAxes& axes,
                              const BakeSupplySample& sample) noexcept {
    const BakeSupplyMesh& mesh = *state.mesh;
    const float determinantSign = state.instance->determinantSign;
    BakeSurfaceBasis basis;
    basis.tangent = sample.Evaluate([&mesh, &axes](uint32 vertex) noexcept {
        const Vec3d normal(mesh.normals[vertex]);
        const Vec3d tangent(mesh.tangents[vertex]);
        const double sign = mesh.binormalSigns[vertex];
        const Vec3d binormal = Cross(normal, tangent) * sign;
        return Vec3(axes.Transform(Cross(binormal, normal) * sign));
    });
    basis.normal = sample.Evaluate([&mesh, &axes](uint32 vertex) noexcept {
        return Vec3(axes.Transform(Vec3d(mesh.normals[vertex])));
    });
    basis.sign = sample.Evaluate([&mesh, determinantSign](uint32 vertex) noexcept {
        return mesh.binormalSigns[vertex] * determinantSign;
    });
    return basis;
}

uint32 GridSideOf(const BakeSupplyState& state, const BakeMaterialBatch& batch) noexcept {
    return batch.kind == BakeMaterialBatchKind::Vertex ? 1 : state.view->gridSide;
}

Vec2d GridPositionOf(const BakeSupplyState& state, const BakeMaterialBatch& batch,
                     uint32 lane) noexcept {
    using namespace bake_material_supply_geometry;
    if (batch.kind == BakeMaterialBatchKind::Vertex) {
        return Vec2d(TexelCenter, TexelCenter);
    }

    // 점의 화면 자리는 격자에서 나오지 않는다. 꼭짓점의 자리는 카메라가 있는 공급이 정한다.
    if (batch.kind == BakeMaterialBatchKind::Point ||
        batch.kind == BakeMaterialBatchKind::PointQuad) {
        return PointsOf(state)[lane].position;
    }

    if (batch.corner < BakeMaterialCorners) {
        const uint32 triangle = TriangleOf(state, lane);
        const double side = state.view->gridSide;
        Vec2 uv;
        if (state.space == BakeSupplySpace::Material) {
            uv = BakeCanvasUvs[triangle][batch.corner];
        } else {
            const usize index = static_cast<usize>(triangle) * BakeMaterialCorners + batch.corner;
            uv = MeshTexCoord(*state.mesh, state.mesh->lightmapChannel, state.mesh->indices[index]);
        }

        return Vec2d(uv.x * side, uv.y * side);
    }

    const BakeSupplyQuad& quad = state.place.quads[QuadOf(lane)];
    const uint32 x = quad.texelX + lane % BakeMaterialQuadLanes;
    const uint32 y = quad.texelY + (lane / BakeMaterialGridSide) % BakeMaterialQuadLanes;
    return Vec2d(x + TexelCenter, y + TexelCenter);
}

} // namespace rocks::bake_material
