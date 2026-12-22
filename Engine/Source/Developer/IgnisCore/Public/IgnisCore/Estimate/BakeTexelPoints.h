#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Containers/Span.h>
#include <IgnisCore/Backend/BakeTexelRect.h>
#include <IgnisCore/Estimate/BakeTexelPoint.h>
#include <IgnisCore/Scene/BakeScene.h>

namespace rocks::ignis {

// texel 하나의 덮음을 세는 단위다(값 / 8이 덮음 비율). 부분 위치 하나가 2이고, 부분 위치를 하나도
// 덮지 못해 가장 가까운 점을 쓴 texel은 1이다.
inline constexpr uint32 BakeTexelCoverageUnits = 8;

// texel 하나의 표본점 수 상한이다(부분 위치 넷).
inline constexpr uint32 BakeMaxTexelPoints = 4;

// 라이트맵 할당 안 사각형 하나의 표본점이다(Docs/Design/Ignis 14.10.6절). texel 번호는 사각형 안의
// 줄 순서다(y × rect.width + x).
struct BakeTexelPoints {
    explicit BakeTexelPoints(Allocator& allocator) noexcept
        : firstPoint(allocator), coverage(allocator), points(allocator) {
    }

    // texel의 표본점이다(0–BakeMaxTexelPoints개). 표본마다 어느 점을 쓰는지는 FindOpenTexelPoints가
    // 정한다. 빈 texel은 굽지 않는다.
    Span<const BakeTexelPoint> PointsOf(uint32 texel) const noexcept {
        const uint32 first = firstPoint[texel];
        return Span<const BakeTexelPoint>(points.Data() + first, firstPoint[texel + 1] - first);
    }

    BakeTexelRect rect;
    // points 안 texel마다의 시작이다(texel 수 + 1).
    Array<uint32> firstPoint;
    // texel마다의 덮음이다(BakeTexelCoverageUnits 분의 몇).
    Array<uint8> coverage;
    Array<BakeTexelPoint> points;
};

// 할당 안 사각형 하나의 texel 표본점을 만든다. 할당을 어떻게 나눠도 texel의 표본점은 같다.
// 라이트맵 UV를 여백 안쪽에 맞추고, texel마다 부분 위치 넷이 놓인 삼각형을 찾는다. 겹치면 번호가
// 작은 삼각형이고, 넷이 모두 비었는데 삼각형이 texel과 겹치면 중심에서 가장 가까운 점 하나를 쓴다.
// 삼각형의 변에 너무 가까운 점은 안쪽으로 옮긴다.
//
// 사용 예:
//   auto points = BuildTexelSamplePoints(scene, unit.allocation, unit.rect, allocator);
//   for (const BakeTexelPoint& point : points.Value().PointsOf(texel)) { ... }
//
// 인자:
// - scene: ValidateBakeScene을 통과한 장면이다.
// - allocation: scene.allocations 번호다.
// - rect: 할당 안의 사각형이다.
//
// 실패: InvalidArgument(번호나 사각형이 범위 밖이거나 메시에 라이트맵 UV가 없음), OutOfMemory.
// 스레드: 장면을 읽기만 한다. platform::RunWithDeterministicFloatingPoint 안에서 부른다.
ROCKS_IGNISCORE_API Result<BakeTexelPoints> BuildTexelSamplePoints(const BakeScene& scene,
                                                                   uint32 allocation,
                                                                   const BakeTexelRect& rect,
                                                                   Allocator& allocator) noexcept;

// 위와 같지만 triangles의 삼각형만 본다. triangles는 rect와 겹칠 수 있는 삼각형을 빠짐없이 담은
// 오름차순 번호다(BakeTileTriangles::In). 결과는 위와 같다.
ROCKS_IGNISCORE_API Result<BakeTexelPoints>
BuildTexelSamplePoints(const BakeScene& scene, uint32 allocation, const BakeTexelRect& rect,
                       Span<const uint32> triangles, Allocator& allocator) noexcept;

} // namespace rocks::ignis
