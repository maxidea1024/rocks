#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Estimate/BakeTexelAccumulator.h>
#include <IgnisCore/Estimate/BakeTexelPoints.h>
#include <IgnisCore/Estimate/BakeTileTriangles.h>

namespace rocks::ignis {

// 양면 할당의 반구 수다. 한면 할당은 1이다.
inline constexpr uint32 BakeTwoSidedHemispheres = 2;

// 인스턴스의 라이트맵 texel마다의 반구 수다.
constexpr uint32 BakeHemispheresOf(const BakeInstance& instance) noexcept {
    return HasBakeInstanceFlag(instance, BakeInstanceFlags::UseTwoSidedLighting)
               ? BakeTwoSidedHemispheres
               : 1;
}

// 작업 단위 하나의 표본점과 누적 값이다(Docs/Design/Ignis 14.10.12절). 백엔드가 표본을 더하고,
// 다 끝나면 단위 파일로 나간다.
//
// 스레드: 줄이 다르면 함께 써도 된다. 줄마다의 값이 따로 있다.
struct BakeUnitData {
    explicit BakeUnitData(Allocator& allocator) noexcept
        : points(allocator), texels(allocator), overflowRays(allocator), openPoints(allocator) {
    }

    // 표본을 여러 구간으로 나눠 더할 때 부른다. 백엔드가 고른 표본점을 남겨 다음 구간에서 다시
    // 고르지 않는다. 결과는 같다.
    //
    // 실패: OutOfMemory.
    ErrorCode KeepOpenPoints() noexcept {
        return openPoints.TryResize(texels.Size()) ? ErrorCode::None : ErrorCode::OutOfMemory;
    }

    // 표본을 모두 더한 뒤 KeepOpenPoints가 잡은 메모리를 돌려준다.
    void DropOpenPoints() noexcept {
        openPoints = Array<uint8>(openPoints.GetAllocator());
    }

    // texel(rect 안 번호)과 반구의 누적 값이다. 반구 1은 양면 texel의 뒷면이다.
    BakeTexelAccumulator& At(usize texel, uint32 hemisphere) noexcept {
        return texels[texel * hemispheres + hemisphere];
    }

    const BakeTexelAccumulator& At(usize texel, uint32 hemisphere) const noexcept {
        return texels[texel * hemispheres + hemisphere];
    }

    BakeWorkUnit unit;
    uint32 hemispheres = 1;
    BakeTexelPoints points;
    Array<BakeTexelAccumulator> texels;
    // 줄마다 반투명 층이 넘친 광선 수다(IGN022).
    Array<uint64> overflowRays;
    // texels와 같은 순서의 고른 표본점(PackBakeOpenPoints)이다. 아직 고르지 않은 것은 0이다.
    // KeepOpenPoints를 부르지 않았으면 비어 있다. 같은 단위를 다시 계산할 때 옮겨 와도 된다.
    Array<uint8> openPoints;
};

// 단위의 표본점과 0으로 채운 누적 값을 만든다.
//
// 예:
//   auto data = MakeBakeUnitData(scene, unit, allocator);
//   backend.Accumulate(BakeRowRange{0, unit.rect.height}, 0, 64, data.Value(), cancel);
//
// 실패: InvalidArgument(BuildTexelSamplePoints와 같다), OutOfMemory.
// 스레드: 장면을 읽기만 한다.
ROCKS_IGNISCORE_API Result<BakeUnitData>
MakeBakeUnitData(const BakeScene& scene, const BakeWorkUnit& unit, Allocator& allocator) noexcept;

// 위와 같지만 tile의 삼각형만 본다. tiles는 unit의 할당에서 만든 목록이고 unit은
// ListBakeWorkUnits가 나눈 tile이다. 결과는 위와 같다.
ROCKS_IGNISCORE_API Result<BakeUnitData> MakeBakeUnitData(const BakeScene& scene,
                                                          const BakeWorkUnit& unit,
                                                          const BakeTileTriangles& tiles,
                                                          Allocator& allocator) noexcept;

} // namespace rocks::ignis
