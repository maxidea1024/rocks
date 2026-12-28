#pragma once

#include <Base/Types.h>

namespace rocks {

// 값을 읽을 자리다(TerrainVertexSource::Find의 결과).
struct TerrainVertexPlace {
    // TerrainVertexSource에 넘긴 칸 목록의 번호다.
    int32 component = 0;
    // 그 component 평면(행 우선)의 정점 번호다.
    int32 index = 0;

    friend constexpr bool operator==(const TerrainVertexPlace&,
                                     const TerrainVertexPlace&) noexcept = default;
};

} // namespace rocks
