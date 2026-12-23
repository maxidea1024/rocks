#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <TerrainTools/Files/TerrainHeightImage.h>
#include <TerrainTools/Sculpt/TerrainHeightGrid.h>
#include <TerrainTools/World/TerrainImportPlacement.h>

namespace rocks {

// 높이 파일의 값을 지형의 정점에 놓는 식이다(Docs/Design/Terrain 8.9.8절 — UE
// FLandscapeImportHelper::TransformHeightmapImportData). World를 모른다.
//
// 사용 예:
//   const TerrainImportMap map(image, placement, extent);
//   auto filled = map.Fill(grid); // grid.bounds의 정점마다 파일의 값
//
// 수명: image를 빌린다.
class TerrainImportMap {
public:
    // image와 extent는 유효해야 한다(계약). Resample이면 extent의 한 변은 정점 둘
    // 이상이고 TerrainFileSize의 상한 안이다.
    TerrainImportMap(const TerrainHeightImage& image, const TerrainImportPlacement& placement,
                     const IntRect& extent) noexcept
        : image_(image), placement_(placement), extent_(extent) {
    }

    // grid.bounds(TargetRect 안)의 모든 값을 바꾼다. 오류: 할당 실패 OutOfMemory(grid는 그대로다).
    Result<void> Fill(TerrainHeightGrid& grid) const noexcept;

private:
    // 축 하나에서 정점이 읽는 자리다. low와 다음 값 사이를 fraction / 축의 칸 수로 섞는다.
    struct Tap {
        static constexpr int32 Outside = -1;

        int32 low = Outside;
        int64 fraction = 0;
    };

    // 축마다의 값이다. offset은 지형의 첫 정점에서 센 정점이고 position은 파일이 놓인 정점이다.
    struct Axis {
        int32 first = 0;
        int32 position = 0;
        // 파일의 값 수와 지형의 칸 수다.
        int32 count = 0;
        int64 steps = 1;
    };

    Tap TapAt(const Axis& axis, int32 vertex) const noexcept;
    uint16 ValueAt(const Tap& x, const Tap& y, int64 stepsX, int64 stepsY) const noexcept;

    const TerrainHeightImage& image_;
    const TerrainImportPlacement placement_;
    const IntRect extent_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
