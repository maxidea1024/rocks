#pragma once

#include <PolyteBuild/PolyteAttachment.h>

#include "PolyteBoxTree.h"
#include "PolytePlacement.h"
#include "PolyteVoxelSurface.h"

// voxel을 잴 때 광선을 쏘는 원본 전체다(Docs/Design/Polyte 10.3.3절, 11.3.3절): 바탕 메시와, 놓인
// 자리마다의 부품이다. 부품의 표면은 한 벌만 둔다.
namespace rocks::polyte_build {

// 광선이 처음 맞은 자리다. distance는 방향 벡터의 배수다.
struct VoxelSourceHit {
    bool found = false;
    double distance = 0.0;
    uint32 triangle = 0;
    // SurfacePoint::placed와 같다.
    uint32 placed = 0;
};

// 만든 뒤에는 여러 스레드가 함께 읽는다. 표면과 붙임은 이 객체보다 오래 살아야 한다. 자리와 방향은
// 모두 메시 공간이다.
class ROCKS_POLYTEBUILD_API VoxelSource {
public:
    explicit VoxelSource(Allocator& allocator) noexcept
        : surfaces_(allocator), attachments_(allocator), tree_(allocator) {
    }

    // base는 바탕 메시다. surfaces는 부품마다의 표면이고 attachments의 part가 그 번호다. 오류: 할당
    // 실패.
    Result<void> Build(const VoxelSurface& base, Span<const VoxelSurface* const> surfaces,
                       Span<const PolyteAttachment> attachments) noexcept;

    // origin에서 origin + direction까지의 선분이 처음 맞는 자리다. 거리가 같으면 바탕 메시,
    // 그다음은 번호가 작은 붙임이다.
    VoxelSourceHit Trace(const Vec3d& origin, const Vec3d& direction) const noexcept;

    SurfacePoint PointAt(const VoxelSourceHit& hit, const Vec3d& position) const noexcept;

    // 보간한 정점 법선이다. 길이가 1이다.
    Vec3d NormalAt(const SurfacePoint& point) const noexcept;

    uint32 SectionAt(const SurfacePoint& point) const noexcept {
        return SurfaceOf(point.placed).SectionAt(point);
    }

    const WorkMesh& MeshAt(const SurfacePoint& point) const noexcept {
        return SurfaceOf(point.placed).Mesh();
    }

    // 맞은 것이 붙임이면 그 붙임이다. 바탕 메시면 null이다.
    const PolyteAttachment* AttachmentAt(const SurfacePoint& point) const noexcept {
        return point.placed != 0 ? &attachments_[point.placed - 1].source : nullptr;
    }

private:
    friend class VoxelSurroundings;

    struct Placed {
        PolyteAttachment source;
        Placement placement;
        BoxTree::Box box;
    };

    const VoxelSurface& SurfaceOf(uint32 placed) const noexcept {
        return placed != 0 ? *surfaces_[attachments_[placed - 1].source.part] : *base_;
    }

    const VoxelSurface* base_ = nullptr;
    Array<const VoxelSurface*> surfaces_;
    Array<Placed> attachments_;
    BoxTree tree_;
};

} // namespace rocks::polyte_build
