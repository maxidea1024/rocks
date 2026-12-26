#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class World;

} // namespace rocks

namespace sandbox {

// 지형 전체의 병합 결과를 정점 격자 하나로 모은 것이다. 장면 판정이 화면의 자리에서 칠 layer의
// weight를 읽거나, component 경계가 맞는지 보는 데 쓴다. 모은 뒤의 지형 편집은 따라가지 않는다.
//
// 사용 예:
//   TerrainMergedGrid grid(allocator);
//   if (auto gathered = grid.Gather(world, terrainGuid, layerInfos); !gathered) { return gathered;
//   } if (grid.SeamMismatches() != 0) { ... } const uint8 rock = grid.Weight(2, grid.IndexOf(x,
//   y));
class TerrainMergedGrid final {
public:
    // allocator는 이 객체보다 오래 산다.
    explicit TerrainMergedGrid(rocks::Allocator& allocator) noexcept;

    // 지형의 모든 component를 모은다. weight는 layers의 순서로 두고, component에 없는 layer는
    // 0이다. component가 네모난 격자를 채우지 않으면 빈 정점은 높이와 weight가 0이다. 오류: 지형이
    // 색인에 없거나 component가 없으면 NotFound, 병합 결과가 없는 component는 NotReady, 할당 실패는
    // OutOfMemory다.
    rocks::Result<void> Gather(rocks::World& world, const rocks::Guid& terrainGuid,
                               rocks::Span<const rocks::AssetId> layers) noexcept;

    // 정점 수다(가로, 세로).
    rocks::IntVec2 Size() const noexcept {
        return size_;
    }

    rocks::usize IndexOf(rocks::int32 x, rocks::int32 y) const noexcept {
        return static_cast<rocks::usize>(y) * static_cast<rocks::usize>(size_.x) +
               static_cast<rocks::usize>(x);
    }

    rocks::uint16 Height(rocks::usize vertex) const noexcept {
        return heights_[vertex];
    }

    rocks::uint8 Weight(rocks::usize layer, rocks::usize vertex) const noexcept {
        return weights_[layer * heights_.Size() + vertex];
    }

    // 정점 좌표(소수) 자리의 weight를 이웃 넷에서 섞는다(0–255). 격자 밖은 끝 값이다.
    double SampleWeight(rocks::usize layer, double x, double y) const noexcept;

    // 이웃한 component가 함께 가진 정점에서 높이, 법선, weight 가운데 하나라도 다른 수다.
    rocks::uint32 SeamMismatches() const noexcept {
        return seamMismatches_;
    }

private:
    rocks::Allocator& allocator_;
    rocks::IntVec2 size_;
    rocks::Array<rocks::uint16> heights_;
    rocks::Array<rocks::uint8> weights_;
    rocks::uint32 seamMismatches_ = 0;
};

} // namespace sandbox
