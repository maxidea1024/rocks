#pragma once

#include <Core/Result.h>
#include <MeshRepresentation/TriangleBvh.h>

#include "PolyteWorkMesh.h"

// voxel을 잴 때 광선을 쏘는 원본 메시다(Docs/Design/Polyte 10.3.3절).
namespace rocks::polyte_build {

// 원본 표면의 한 자리다. 무게는 삼각형의 둘째와 셋째 꼭짓점의 것이다(첫째는 1에서 뺀 나머지).
struct SurfacePoint {
    uint32 triangle = 0;
    double second = 0.0;
    double third = 0.0;
};

// 만든 뒤에는 여러 스레드가 함께 읽는다. work는 이 객체보다 오래 살아야 한다.
class VoxelSource {
public:
    explicit VoxelSource(Allocator& allocator) noexcept : bvh_(allocator) {
    }

    Result<void> Build(const WorkMesh& work) noexcept;

    const WorkMesh& Mesh() const noexcept {
        return *work_;
    }

    // origin에서 origin + direction까지의 선분이 처음 맞는 자리다.
    TriangleBvhHit Trace(const Vec3d& origin, const Vec3d& direction) const noexcept {
        return bvh_.ClosestHit(origin, direction);
    }

    SurfacePoint PointAt(uint32 triangle, const Vec3d& position) const noexcept;

    // 보간한 정점 법선이다. 길이가 1이고, 법선이 지워지면 삼각형의 면이 향한 쪽이다.
    Vec3d NormalAt(const SurfacePoint& point) const noexcept;

    uint32 SectionAt(const SurfacePoint& point) const noexcept {
        return TriangleSection(*work_, &work_->indices[usize{point.triangle} * 3]);
    }

private:
    TriangleBvh bvh_;
    const WorkMesh* work_ = nullptr;
};

} // namespace rocks::polyte_build
