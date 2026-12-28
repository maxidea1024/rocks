#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileSize.h>

namespace rocks {

// 정점마다 값 하나인 그림 한 장이다. 행 우선이다. 파일과 지형 사이에서 오간다.
template <class TSample>
struct TerrainSampleImage {
    TerrainFileSize size;
    Array<TSample> values{TerrainAllocator()};

    // 크기가 상한 안이고 값의 수가 크기와 맞는지다.
    bool IsValid() const noexcept {
        return size.IsValid() && values.Size() == size.Count();
    }

    void Clear() noexcept {
        size = {};
        values.Clear();
    }
};

// 높이다. 32768이 높이 0이다.
using TerrainHeightImage = TerrainSampleImage<uint16>;
// 칠 layer 하나의 weight나 구멍이다. 255가 모두 칠한 것이다.
using TerrainWeightImage = TerrainSampleImage<uint8>;

} // namespace rocks
