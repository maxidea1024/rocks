#pragma once

#include <Core/Result.h>
#include <MeshRepresentation/TriangleBvh.h>

#include "PolyteWorkMesh.h"

// voxel을 잴 때 광선을 쏘는 메시 하나다(Docs/Design/Polyte 10.3.3절).
namespace rocks::polyte_build {

// 원본 표면의 한 자리다. 무게는 삼각형의 둘째와 셋째 꼭짓점의 것이다(첫째는 1에서 뺀 나머지).
struct SurfacePoint {
    uint32 triangle = 0;
    // 맞은 메시다: 0은 바탕 메시, 그 밖은 붙임 번호 + 1이다.
    uint32 placed = 0;
    double second = 0.0;
    double third = 0.0;
};

// 만든 뒤에는 여러 스레드가 함께 읽는다. 좌표는 이 메시의 것이다.
class VoxelSurface {
public:
    explicit VoxelSurface(Allocator& allocator) noexcept : mesh_(allocator), bvh_(allocator) {
    }

    // 채운 뒤 Build를 부른다.
    WorkMesh& Mesh() noexcept {
        return mesh_;
    }

    const WorkMesh& Mesh() const noexcept {
        return mesh_;
    }

    Result<void> Build() noexcept {
        return bvh_.Build(mesh_.positions.View(), mesh_.indices.View());
    }

    // origin에서 origin + direction까지의 선분이 처음 맞는 자리다.
    TriangleBvhHit Trace(const Vec3d& origin, const Vec3d& direction) const noexcept {
        return bvh_.ClosestHit(origin, direction);
    }

    const TriangleBvh& Tree() const noexcept {
        return bvh_;
    }

    SurfacePoint PointAt(uint32 triangle, const Vec3d& position) const noexcept;

    // 보간한 정점 법선이다. 법선이 지워지면 삼각형의 면이 향한 쪽이다. 길이는 맞추지 않는다.
    Vec3d NormalAt(const SurfacePoint& point) const noexcept;

    uint32 SectionAt(const SurfacePoint& point) const noexcept {
        return TriangleSection(mesh_, &mesh_.indices[usize{point.triangle} * 3]);
    }

private:
    WorkMesh mesh_;
    TriangleBvh bvh_;
};

} // namespace rocks::polyte_build
