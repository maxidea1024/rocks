#pragma once

#include <Core/Math/Vector2.h>
#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Scene/BakeScene.h>

#include "BakeTexelTriangle.h"

namespace rocks::ignis {

// 할당 하나의 삼각형을 읽는다. 결정적 부동소수점 상태에서 쓴다.
class BakeTexelTriangleReader {
public:
    BakeTexelTriangleReader(const BakeMesh& mesh, const BakeInstance& instance,
                            uint32 resolution) noexcept
        : mesh_(&mesh), instance_(&instance), resolution_(resolution) {
    }

    uint32 TriangleCount() const noexcept {
        return static_cast<uint32>(mesh_->indices.Size() / 3);
    }

    Vec3 WorldCorner(uint32 triangle, uint32 corner) const noexcept {
        return TransformBakePoint(instance_->localToWorld,
                                  mesh_->positions[VertexOf(triangle, corner)]);
    }

    Vec3d FrontOf(uint32 triangle) const noexcept {
        return BakeTriangleFront(
            WorldCorner(triangle, 0), WorldCorner(triangle, 1), WorldCorner(triangle, 2),
            HasBakeInstanceFlag(*instance_, BakeInstanceFlags::NegativeDeterminant));
    }

    // 삼각형의 texel 좌표를 읽는다. UV나 장면에서 넓이가 0이면 false다.
    bool Read(uint32 triangle, BakeTexelTriangle& out) const noexcept {
        constexpr uint32 PaddedResolution = 3;
        const double margin = resolution_ >= PaddedResolution ? 1.0 : 0.0;
        const double scale = resolution_ - 2.0 * margin;
        for (uint32 corner = 0; corner < 3; ++corner) {
            const Vec2& uv = mesh_->lightmapUvs[VertexOf(triangle, corner)];
            out.corners[corner] = Vec2d(uv.x * scale + margin, uv.y * scale + margin);
        }

        const double area = BakeTexelEdge(out.corners[0], out.corners[1], out.corners[2]);
        out.orientation = area < 0.0 ? -1.0 : 1.0;
        return area != 0.0 && static_cast<bool>(FrontOf(triangle).TryNormalize());
    }

private:
    uint32 VertexOf(uint32 triangle, uint32 corner) const noexcept {
        return mesh_->indices[static_cast<usize>(triangle) * 3 + corner];
    }

    const BakeMesh* mesh_;
    const BakeInstance* instance_;
    uint32 resolution_;
};

} // namespace rocks::ignis
