#pragma once

#include <Base/Types.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainTools/World/TerrainResizeMode.h>

namespace rocks {

// 지형의 새 component 크기다(Docs/Design/Terrain 8.9.8절). 허용하는 값은 TerrainSizing과 같다.
//
// 사용 예:
//   const TerrainResize resize{.subsectionSizeQuads = 63,
//                              .numSubsections = 2,
//                              .mode = TerrainResizeMode::Expand};
//   const TerrainSizing next = resize.Apply(current); // component 수까지 정한다
struct TerrainResize {
    int32 subsectionSizeQuads = TerrainSizing::DefaultSubsectionSizeQuads;
    int32 numSubsections = TerrainSizing::DefaultNumSubsections;
    TerrainResizeMode mode = TerrainResizeMode::Expand;
    // 새 지형의 region 격자다(Terrain::gridSizeInComponents). KeepGridSize면 옛 지형과 같다. 격자만
    // 바꾸려면 ChangeTerrainGridSize를 쓴다.
    int32 gridSizeInComponents = KeepGridSize;

    static constexpr int32 KeepGridSize = -1;

    // 크기가 current인 지형의 새 크기다. component 수는 빈 칸까지 센 칸 범위의 크기다. Expand는
    // 올림, Clip은 내림(하나보다 작아지지 않는다), Resample은 그대로다. current와 이 값의 quad 수는
    // 1 이상이어야 한다. 결과가 상한을 넘는지는 보지 않는다(CheckTerrainResize).
    constexpr TerrainSizing Apply(const TerrainSizing& current) const noexcept {
        TerrainSizing next;
        next.subsectionSizeQuads = subsectionSizeQuads;
        next.numSubsections = numSubsections;
        const int32 quads = next.ComponentSizeQuads();
        next.componentCountX = CountFor(current.componentCountX, current.QuadCountX(), quads);
        next.componentCountY = CountFor(current.componentCountY, current.QuadCountY(), quads);
        return next;
    }

private:
    constexpr int32 CountFor(int32 count, int32 total, int32 quads) const noexcept {
        if (mode == TerrainResizeMode::Resample) {
            return count;
        }

        const int32 whole = total / quads;
        if (mode == TerrainResizeMode::Expand) {
            return total % quads == 0 ? whole : whole + 1;
        }

        return whole < 1 ? 1 : whole;
    }
};

} // namespace rocks
