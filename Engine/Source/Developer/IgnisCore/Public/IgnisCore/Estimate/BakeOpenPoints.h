#pragma once

#include <Core/Containers/Span.h>
#include <IgnisCore/Estimate/BakePathStart.h>
#include <IgnisCore/Estimate/BakeRayQuery.h>
#include <IgnisCore/Estimate/BakeTexelPoints.h>
#include <IgnisCore/Estimate/BakeTraceScene.h>

namespace rocks::ignis {

// texel 반구 하나가 쓰는 표본점의 번호다. 표본 번호 i는 indices[i mod count]를 쓴다.
struct BakeOpenPoints {
    uint32 IndexOf(uint32 sample) const noexcept {
        return indices[sample % count];
    }

    uint32 indices[BakeMaxTexelPoints] = {};
    uint32 count = 0;
};

// open을 점 번호마다 bit 하나로 담는다. 고른 점은 늘 하나 이상이라 0은 "아직 고르지 않음"으로 쓸
// 수 있다.
constexpr uint8 PackBakeOpenPoints(const BakeOpenPoints& open) noexcept {
    static_assert(BakeMaxTexelPoints <= 8);
    uint32 bits = 0;
    for (uint32 index = 0; index < open.count; ++index) {
        bits |= 1u << open.indices[index];
    }

    return static_cast<uint8>(bits);
}

// PackBakeOpenPoints의 값을 푼다. FindOpenTexelPoints는 번호가 커지는 순서로 담으므로 같은 값이
// 된다.
constexpr BakeOpenPoints UnpackBakeOpenPoints(uint8 bits) noexcept {
    BakeOpenPoints out;
    for (uint32 index = 0; index < BakeMaxTexelPoints; ++index) {
        if ((bits & (1u << index)) != 0) {
            out.indices[out.count] = index;
            ++out.count;
        }
    }

    return out;
}

// 점 하나가 다른 물체 안에 묻혔는지다. 반구로 광선 몇 개를 쏘아 절반 넘게 한면 표면의 뒷면에 닿으면
// 묻힌 점이다. seed는 BakeOpenPointSeed 값이다.
//
// 스레드: 여러 스레드가 함께 부른다. 결정적 부동소수점 환경 안에서 부른다.
ROCKS_IGNISCORE_API bool IsBakePointBuried(const BakeTraceScene& trace, const BakeRayQuery& query,
                                           const BakePathStart& start, uint32 seed) noexcept;

// texel의 표본점 하나를 살피는 광선의 seed다. index는 텍셀 안 점의 번호다.
ROCKS_IGNISCORE_API uint32 BakeOpenPointSeed(uint32 texelSeed, uint32 index) noexcept;

// texel의 표본점에서 다른 물체 안에 묻힌 점을 뺀다(Docs/Design/Ignis 14.10.9절, 결정 IGD82). 벽
// 밑에 반쯤 걸친 바닥 texel은 묻힌 점에 빛이 닿지 않아, 그대로 평균하면 벽을 따라 어두운 띠가
// 생긴다.
//
// 점마다 반구로 광선 몇 개를 쏘아 절반 넘게 한면 표면의 뒷면에 닿으면 묻힌 점이다. 이 광선은 표본과
// 따로 뽑으므로 남은 점의 값이 치우치지 않는다. 모든 점이 묻혔으면 모두 남긴다(그 texel은 뒷면 수로
// 무효가 된다).
//
// 인자:
// - points: BakeTexelPoints::PointsOf 값이다. 비어 있지 않아야 한다.
// - component·lod: 그 인스턴스의 BakeTraceScene::ComponentOf 값과 LOD다.
// - isFlipped: 양면 texel의 뒷면 반구다.
// - texelSeed: 그 반구의 BakeTexelSeed 값이다.
//
// 스레드: 여러 스레드가 함께 부른다. 결정적 부동소수점 환경 안에서 부른다.
ROCKS_IGNISCORE_API BakeOpenPoints FindOpenTexelPoints(const BakeTraceScene& trace,
                                                       const BakeRayQuery& query,
                                                       Span<const BakeTexelPoint> points,
                                                       uint32 component, uint32 lod, bool isFlipped,
                                                       uint32 texelSeed) noexcept;

} // namespace rocks::ignis
