#pragma once

#include "PolyteClusterRays.h"
#include "VirtualShadowPageCheck.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Renderer/VirtualShadowMapList.h>

namespace rocks {
struct PolyteDag;
}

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
    // 0이 아니면(단위 벡터) 가운데에서 이쪽에 있는 반쪽은 그리지 않는다. 열린 쪽으로 구의 안이
    // 보인다.
    rocks::Vec3d openSide;
    // 안쪽 면도 그린다. openSide가 있을 때만 뜻이 있다.
    bool twoSided = false;
    // Polyte page가 올라오는 중이라, 제자리에서 변하는 맵에서는 성긴 단계일 수 있다. 그런 물체는
    // 어차피 다시 그리므로 페이지에 성기다고 적지 않는다(Docs/Design/VirtualShadows 9.6절).
    bool loading = false;
    // loading인 구의 page가 다 올라왔다. 이번에 요청한 페이지는 온전한 단계로 다시 그렸다.
    bool settled = false;
    // 그린 메시의 cluster다. voxel인 구에 주면, 비어 있는 텍셀이 메시에도 있는 구멍인지 본다.
    const rocks::PolyteDag* clusters = nullptr;
    // 메시의 세 축이 배율까지 담아 세계로 옮겨진 것이다. clusters를 줄 때만 쓴다.
    rocks::Vec3d axes[3];
    // 그리지 않는 섹션의 bit다. clusters를 줄 때만 쓴다.
    rocks::uint32 hiddenSections = 0;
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
    // voxel인 구만 꼭 덮어야 하는 texel과, 그 가운데 정적 층의 것, 빠진 것이다.
    rocks::uint32 voxels = 0;
    rocks::uint32 voxelsStatic = 0;
    rocks::uint32 holes = 0;
    // 빠진 것 가운데 꼭 그려지는 cluster가 막고 있는 것이다. 래스터가 놓친 것이라 없어야 한다.
    rocks::uint32 missed = 0;
    // voxels에서 고르게 고른 것과, 그 가운데 꼭 그려지는 cluster가 막는 것이다. 막는 것이 너무
    // 적으면 missed가 0이어도 뜻이 없다.
    rocks::uint32 probed = 0;
    rocks::uint32 blocked = 0;
    // 성긴 단계일 수 있는 구(PolyteShadowSphere::loading)가 닿아 견주지 않은 texel이다.
    rocks::uint32 loading = 0;
    // 그런 구가 닿지만 page가 다 올라와 견준 texel이다.
    rocks::uint32 settled = 0;
    // 가까운 면보다 앞이라 그 면에 눌린 texel이다.
    rocks::uint32 clamped = 0;
    // 열린 반쪽으로 들어가 안쪽 면에 꼭 닿는 texel과, 안쪽 면을 그리지 않아 꼭 비는 texel이다.
    rocks::uint32 inside = 0;
    rocks::uint32 open = 0;
    // 물체가 먼 면보다 뒤라 꼭 비는 texel이다.
    rocks::uint32 beyond = 0;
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
//   expected.Compare(page, tally);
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
        // PolyteShadowTally의 같은 이름과 같다. open과 beyond는 다른 구가 그 texel을 덮어도 켜진다.
        bool inside = false;
        bool open = false;
        bool beyond = false;
        // thick을 준 구의 번호다.
        rocks::usize thickBall = 0;
        // 성긴 단계일 수 있는 구가 닿을 수 있다.
        bool loading = false;
        // 그런 구가 모두 PolyteShadowSphere::settled다.
        bool settled = true;
    };

    // spheres는 MaxSpheres개까지다. 이 맵에 그리지 않거나 닿지 않는 구는 뺀다. meshTexels는 그린
    // 메시가 처음 메시에서 벗어난 만큼이다. 줄이지 않은 메시는 0이다.
    PolyteShadowExpectation(const rocks::render::VirtualShadowMap& map, rocks::uint32 mip,
                            rocks::Span<const PolyteShadowSphere> spheres,
                            double meshTexels = ReducedMeshTexels) noexcept;

    // 맵의 ndc를 지나는 광선의 답이다. 가까운 면보다 앞인 표면은 그 면에 눌린다.
    Range RangeAt(const rocks::Vec2d& ndc, bool onlyStill) const noexcept;

    // page는 이 맵의 이 mip에 있는 것이다. 켜지 않은 칸은 견주지 않는다. dense면 모든 texel을,
    // 아니면 페이지의 둘레와 안쪽의 일부를 본다. 처음 틀린 몇 개는 찍는다.
    void Compare(const VirtualShadowTestPage& page, PolyteShadowTally& tally,
                 bool dense = false) const noexcept;

private:
    // 맵의 축으로 잰 구다.
    struct Ball {
        rocks::Vec3d center;
        double outer = 0.0;
        double inner = 0.0;
        double error = 0.0;
        bool still = false;
        bool voxel = false;
        // openSide를 맵의 축으로 잰 것이다. isOpen이 거짓이면 쓰지 않는다.
        rocks::Vec3d openSide;
        bool isOpen = false;
        bool twoSided = false;
        bool loading = false;
        bool settled = false;
        // 메시의 cluster로 확인하는 구만 갖는다. view의 좌표는 맵의 축이다.
        const rocks::PolyteDag* clusters = nullptr;
        PolyteClusterView view;
        // 텍셀 가운데에서 이만큼(cm) 벗어난 광선까지 막혀야 꼭 그려진다고 본다.
        double margin = 0.0;
    };

    // 광선이 구에 들어가고 나오는 z(cm)다. 닿지 않으면 둘 다 Empty다.
    struct Crossing {
        double enter = Empty;
        double leave = Empty;
    };

    Crossing Cross(const Ball& ball, double radius, const rocks::Vec2d& ndc) const noexcept;
    // 구의 메시에서 꼭 그려지는 cluster가 farthest보다 앞에서 막는가다. 모서리를 스치는 광선은
    // 막히지 않는다고 본다.
    bool IsBlocked(const Ball& ball, const rocks::Vec2d& ndc, double farthest) const noexcept;
    // 구 하나의 답이다. 가까운 면과 먼 면은 보지 않는다.
    Range RangeOf(const Ball& ball, const rocks::Vec2d& ndc) const noexcept;
    // 한쪽이 열린 구의 답이다. outer와 inner는 두 반지름에서 만난 자리다.
    Range OpenRange(const Ball& ball, const rocks::Vec2d& ndc, const Crossing& outer,
                    const Crossing& inner) const noexcept;
    // 직교 맵의 가장 가까운 z다. 원근 맵은 0이다.
    double Nearest() const noexcept;
    // 직교 맵에서 이보다 가까우면 꼭 그리고, 여유의 두 배를 넘게 더 멀면 꼭 잘린다. 원근 맵은
    // Empty다.
    double Farthest() const noexcept;
    double DepthMargin() const noexcept;

    const rocks::render::VirtualShadowMap& map_;
    rocks::uint32 mip_ = 0;
    Ball balls_[MaxSpheres];
    rocks::usize count_ = 0;
};

} // namespace sandbox
