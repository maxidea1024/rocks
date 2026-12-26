#pragma once

#include "MountainShots.h"
#include "MountainTerrain.h"
#include "MountainView.h"
#include "MountainViewGoal.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace sandbox::mountain {

// 산맥의 높이와 weight에서 카메라 자리를 고른다(Docs/Design/Terrain 14.7.5절 TN5g4). 자리를 손으로
// 적지 않으므로 seed를 바꿔도 장면이 선다. 후보마다 성긴 화면 격자로 광선을 쏘아 layer와 하늘이
// 차지하는 비율을 재고 가장 좋은 것을 고른다. 같은 산맥이면 같은 자리다.
//
// 사용 예:
//   MountainViewFinder finder(allocator, mountain);
//   MountainShots shots;
//   if (auto found = finder.Find(shots); !found) { return found; }
//
// 수명: allocator와 terrain을 빌리고 둘보다 먼저 부순다. 스레드: 한 스레드에서만 쓴다.
class MountainViewFinder final {
public:
    MountainViewFinder(rocks::Allocator& allocator, const MountainTerrain& terrain) noexcept;

    // 카메라와 해를 정한다. 오류: 고를 자리가 없으면 NotFound, 할당 실패는 OutOfMemory다. 실패하면
    // shots를 읽지 않는다.
    rocks::Result<void> Find(MountainShots& shots) noexcept;

private:
    // 여러 layer가 만나는 정점을 고르는 기준이다.
    struct MixedSpotRule {
        // 살펴보는 정점의 간격과, 둘레를 재는 간격(칸)이다.
        rocks::int32 stride = 1;
        rocks::int32 reachStride = 1;
        // 가장자리에서 떨어지는 거리와 고른 자리끼리의 거리(칸)다.
        rocks::int32 margin = 1;
        rocks::int32 separation = 1;
        rocks::usize count = 1;
        // 이 정점에서 둘째로 큰 weight의 하한과 기울기의 상한이다.
        rocks::uint8 secondWeight = 0;
        float slopeLimit = 1.0e9f;
        // HollowAt의 상한이다.
        float hollowLimit = 1.0e9f;
    };

    MountainView FindOverview(bool& found) const noexcept;
    MountainView FindMiddle(rocks::Span<const rocks::IntVec2> targets, bool& found) const noexcept;
    MountainView FindGround(rocks::Span<const rocks::IntVec2> spots, bool& found) const noexcept;

    // 둘레에 여러 layer가 고르게 있는 정점을 좋은 순서로 고른다.
    rocks::Result<void> FindMixedSpots(const MixedSpotRule& rule,
                                       rocks::Array<rocks::IntVec2>& out) const noexcept;

    // 클수록 좋다. 화면의 layer, 하늘, 햇빛, 가린 곳, 지형 밖의 비율로 정한다.
    double Score(const MountainView& view, const MountainViewGoal& goal) const noexcept;

    // eye에서 direction(단위 벡터)으로 나가 지형에 닿는 거리(m)다. 닿지 않으면 음수다.
    double March(const rocks::Vec3d& eye, const rocks::Vec3d& direction) const noexcept;

    // 격자 안쪽의 정점에 햇빛이 바로 드는지다(가린 능선까지 본다).
    bool IsLit(rocks::usize vertex) const noexcept;

    // 정점이 둘레보다 얼마나 패였는가다. 마주 보는 두 정점의 평균 높이에서 이 정점의 높이를 빼
    // 거리로 나눈 값 가운데 가장 큰 것이며, 비탈과 봉우리에서는 0에 가깝다. 정점은 가장자리에서
    // SpotReach칸 넘게 떨어져야 한다.
    float HollowAt(rocks::int32 x, rocks::int32 y) const noexcept;

    // 자리(m)의 높이와, 가장 가까운 정점의 번호다. 격자 안이어야 한다.
    double HeightAt(double x, double y) const noexcept;
    rocks::usize NearestVertex(double x, double y) const noexcept;
    bool Contains(double x, double y, double margin) const noexcept;

    rocks::Allocator& allocator_;
    const MountainTerrain& terrain_;
    // 한 변의 길이(m)와 가장 높은 정점이다.
    double extent_ = 0.0;
    double highest_ = 0.0;
    rocks::int32 peak_ = 0;
    // 지형에서 해를 보는 단위 벡터다(전경을 고른 뒤에 정한다).
    rocks::Vec3d toSun_;
};

} // namespace sandbox::mountain
