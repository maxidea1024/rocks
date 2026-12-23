#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Region/TerrainRegionClipLayer.h>
#include <TerrainTools/Region/TerrainRegionHeightFit.h>

namespace rocks {

// 지형에서 복사한 한 부분이다(Docs/Design/Terrain 8.9.7절 — UE ALandscapeGizmoActiveActor의
// SelectedData). CopyTerrainRegion이나 ReadTerrainRegionText가 만들고, 만든 뒤에는 바꾸지 않으므로
// SharedPtr<const TerrainRegionClip>으로 나누어 갖는다.
//
// 샘플은 상자를 samples.x × samples.y로 고르게 나눈 칸의 가운데 값이다. 배열은 행 우선(y 바깥)이다.
struct ROCKS_TERRAINTOOLS_API TerrainRegionClip {
    // 한 변의 샘플 수와 모든 샘플 수의 상한이다.
    static constexpr int32 MaxSide = 16384;
    static constexpr int64 MaxSamples = int64{1} << 26;
    // 칠 layer 수의 상한이다.
    static constexpr usize MaxLayers = 1024;

    // 복사할 때마다 다르다. 클립보드의 글자가 이미 가진 복사본인지 이 값으로 안다.
    Guid id;
    IntVec2 samples;
    // 복사한 상자의 크기(cm, 모두 0보다 큼)다. 다른 편집기에서 받은 복사본의 상자를 이 크기로
    // 놓는다.
    Vec3d size;
    // 상자의 바닥이 0, 천장이 1이다.
    Array<float> heights{TerrainAllocator()};
    // 샘플마다 얼마나 복사되었는지(0–1)다. 비어 있으면 모두 1이다.
    Array<float> ratios{TerrainAllocator()};
    // 높이만 복사했으면 비어 있다.
    Array<TerrainRegionClipLayer> layers{TerrainAllocator()};

    usize SampleCount() const noexcept {
        return heights.Size();
    }

    // samples 안의 자리여야 한다(계약).
    usize IndexOf(int32 x, int32 y) const noexcept {
        return static_cast<usize>(y) * static_cast<usize>(samples.x) + static_cast<usize>(x);
    }

    float RatioAt(usize index) const noexcept {
        return ratios.IsEmpty() ? 1.0f : ratios[index];
    }

    // 샘플과 칠 layer의 수가 상한 안이고, 배열의 길이가 맞고, 높이와 비율이 0–1인지다. 밖에서 읽은
    // 자료를 본다.
    bool IsValid() const noexcept;

    // 복사한 높이의 최소와 최대가 상자의 바닥과 천장이 되게 하는 값이다(UE FitMinMaxHeight). 비율이
    // 0인 샘플은 보지 않는다. 높이가 모두 같으면 빈 값이다.
    Optional<TerrainRegionHeightFit> FitHeights() const noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
