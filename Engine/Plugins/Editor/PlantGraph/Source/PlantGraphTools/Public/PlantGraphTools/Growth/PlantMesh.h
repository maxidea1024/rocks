#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MeshRepresentation/TriangleBvh.h>

// 식물의 계산이 쓰는 메시 하나다(Docs/Design/Foliage 16.4절). 잎과 장애물이 빛을 가리고, 가지가
// 장애물을 비켜 간다.
namespace rocks::plant {

// 삼각형과 그것을 빨리 찾는 나무다. 단위는 cm이고 메시의 좌표다.
//
// 사용 예:
//   PlantMesh leaf(allocator);
//   if (auto built = leaf.Build(positions, indices); !built) { return built; }
//   const TriangleBvhHit hit = leaf.Tree().ClosestHit(origin, direction);
//
// 스레드: 만든 뒤에는 여러 스레드가 함께 읽는다.
class PlantMesh {
public:
    explicit PlantMesh(Allocator& allocator) noexcept
        : positions_(allocator), indices_(allocator), tree_(allocator) {
    }

    // 삼각형 목록을 복사해 만든다(앞 내용은 버린다). 삼각형이 없어도 된다. 오류: index의 수가 3의
    // 배수가 아니거나, 정점의 수 이상이거나, 삼각형이 쓰는 정점이 유한하지 않거나, 삼각형이 2^31개
    // 이상이면 InvalidArgument, 할당 실패. 실패하면 빈 메시가 된다. 쓰이지 않는 정점은 보지 않는다.
    ROCKS_PLANTGRAPHTOOLS_API Result<void> Build(Span<const Vec3> positions,
                                                 Span<const uint32> indices) noexcept;

    bool IsEmpty() const noexcept {
        return indices_.IsEmpty();
    }

    // 삼각형이 쓰는 정점들의 범위다. 비었으면 둘 다 0이다.
    const Vec3& Min() const noexcept {
        return min_;
    }

    const Vec3& Max() const noexcept {
        return max_;
    }

    const TriangleBvh& Tree() const noexcept {
        return tree_;
    }

    // 삼각형의 앞쪽을 보는 벡터다. 길이는 넓이의 두 배다. triangle은 Tree가 준 번호다.
    ROCKS_PLANTGRAPHTOOLS_API Vec3d FacingOf(uint32 triangle) const noexcept;

    Span<const Vec3> Positions() const noexcept {
        return positions_.View();
    }

    Span<const uint32> Indices() const noexcept {
        return indices_.View();
    }

private:
    Result<void> Fill(Span<const Vec3> positions, Span<const uint32> indices) noexcept;

    Array<Vec3> positions_;
    Array<uint32> indices_;
    TriangleBvh tree_;
    Vec3 min_;
    Vec3 max_;
};

} // namespace rocks::plant
