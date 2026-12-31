#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Renderer/VirtualShadowMapList.h>

namespace sandbox {

// 가상 그림자에 그린 구 하나다. 자리는 세계 좌표(cm)다.
struct PolyteShadowSphere {
    rocks::Vec3d center;
    double radius = 0.0;
    // 정적 층에도 그린다.
    bool still = false;
    // WPO를 끄는 거리(cm)다. 0이 아니면, 거리로 흔들림이 꺼지는 맵에서만 정적 층에 그린다.
    double offsetDisableDistance = 0.0;
    // 거친 단계가 voxel이라 표면이 두껍고 작은 구멍이 있을 수 있다.
    bool voxel = false;
    // 자리가 멀어서 float로 잃는 정밀도(cm)다.
    double slack = 0.0;
    // 그려지지 않는 물체다. 어느 깊이에도 없어야 한다.
    bool missing = false;
    // 방향광의 맵에는 그리지 않는다.
    bool localOnly = false;
};

// 이 맵의 정적 층에도 그리는 구인가다.
bool IsStillInMap(const PolyteShadowSphere& sphere,
                  const rocks::render::VirtualShadowMap& map) noexcept;

// 견준 texel의 수다.
struct PolyteShadowTally {
    rocks::uint32 texels = 0;
    // 구가 꼭 덮어야 하는 texel과, 그 가운데 정적 층의 것이다.
    rocks::uint32 covered = 0;
    rocks::uint32 coveredStatic = 0;
    // voxel인 구만 꼭 덮어야 하는 texel과, 그 가운데 빠진 것이다.
    rocks::uint32 voxels = 0;
    rocks::uint32 holes = 0;
    // 가까운 면보다 앞이라 그 면에 눌린 texel이다.
    rocks::uint32 clamped = 0;
    // page가 덜 올라와 성기게 그렸다고 적혀 견주지 않은 층과, 그 가운데 정적 층의 수다.
    rocks::uint32 coarse = 0;
    rocks::uint32 coarseStatic = 0;
    rocks::uint32 wrong = 0;
};

// 풀의 페이지 하나에 있어야 할 깊이를 구의 식으로 구해 견준다. texel 가운데를 지나는 광선이 조금
// 큰 구와 조금 작은 구에 처음 닿는 자리 사이면 맞다. 줄인 메시의 오차와 삼각형으로 나눈 오차가 그
// 사이에 든다.
//
// 사용 예:
//   const PolyteShadowExpectation expected(map, mip, spheres);
//   expected.Compare(page, layer, texels, rowTexels, tally);
class PolyteShadowExpectation {
public:
    static constexpr rocks::usize MaxSpheres = 16;
    // 구가 없는 깊이다. 어떤 깊이보다도 크다.
    static constexpr double Empty = rocks::NumericLimits<double>::Max();
    // 줄인 메시가 처음 메시에서 벗어난 만큼(texel)이다.
    static constexpr double ReducedMeshTexels = 1.5;

    // 광선 하나에서 그려진 표면의 z(cm, 광원에서 멀수록 크다)가 있을 수 있는 자리다. 표면은
    // front보다 앞일 수 없고, back과 thick보다 뒤일 수 없다. thick은 voxel인 구의 것이라 작은
    // 구멍으로 빠질 수 있다. back이 Empty면 비어 있어도 된다.
    struct Range {
        double front = Empty;
        double back = Empty;
        double thick = Empty;
    };

    // spheres는 MaxSpheres개까지다. 이 맵에 그리지 않거나 닿지 않는 구는 뺀다. meshTexels는 그린
    // 메시가 처음 메시에서 벗어난 만큼이다. 줄이지 않은 메시는 0이다.
    PolyteShadowExpectation(const rocks::render::VirtualShadowMap& map, rocks::uint32 mip,
                            rocks::Span<const PolyteShadowSphere> spheres,
                            double meshTexels = ReducedMeshTexels) noexcept;

    // 맵의 ndc를 지나는 광선의 답이다. 가까운 면보다 앞인 표면은 그 면에 눌린다.
    Range RangeAt(const rocks::Vec2d& ndc, bool onlyStill) const noexcept;

    // texels는 페이지의 왼쪽 위 texel이고 다음 줄은 rowTexels 뒤다. 처음 틀린 몇 개는 찍는다.
    void Compare(rocks::IntVec2 page, rocks::uint32 layer, const rocks::uint32* texels,
                 rocks::usize rowTexels, PolyteShadowTally& tally) const noexcept;

private:
    // 맵의 축으로 잰 구다.
    struct Ball {
        rocks::Vec3d center;
        double outer = 0.0;
        double inner = 0.0;
        bool still = false;
        bool voxel = false;
    };

    // 광선이 반지름 radius인 구에 처음 닿는 z(cm)다. 닿지 않으면 Empty다.
    double FrontOf(const Ball& ball, double radius, const rocks::Vec2d& ndc) const noexcept;
    // 직교 맵의 가장 가까운 z다. 원근 맵은 0이다.
    double Nearest() const noexcept;
    // 풀의 값에서 z(cm)를 구한다. 비었으면 Empty다.
    double DepthOf(rocks::uint32 word) const noexcept;

    const rocks::render::VirtualShadowMap& map_;
    rocks::uint32 mip_ = 0;
    Ball balls_[MaxSpheres];
    rocks::usize count_ = 0;
};

} // namespace sandbox
