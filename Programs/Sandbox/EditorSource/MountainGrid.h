#pragma once

#include <Base/Types.h>

namespace sandbox::mountain {

// 산맥을 푸는 정사각 격자다. 값은 행 우선이고 (0, 0)이 X와 Y가 가장 작은 모서리다.
struct MountainGrid {
    // 한 변의 정점 수다.
    rocks::int32 size = 0;
    // 이웃한 정점 사이의 거리(m)다.
    float cell = 0.0f;

    rocks::usize Count() const noexcept {
        return static_cast<rocks::usize>(size) * static_cast<rocks::usize>(size);
    }

    rocks::int32 IndexOf(rocks::int32 x, rocks::int32 y) const noexcept {
        return y * size + x;
    }

    bool Contains(rocks::int32 x, rocks::int32 y) const noexcept {
        return x >= 0 && y >= 0 && x < size && y < size;
    }
};

// 여덟 이웃 하나다.
struct MountainNeighbor {
    rocks::int32 dx = 0;
    rocks::int32 dy = 0;
    // 칸 단위의 거리다.
    float distance = 0.0f;
};

inline constexpr float MountainDiagonal = 1.41421356f;
inline constexpr MountainNeighbor MountainNeighbors[] = {
    {1, 0, 1.0f},
    {-1, 0, 1.0f},
    {0, 1, 1.0f},
    {0, -1, 1.0f},
    {1, 1, MountainDiagonal},
    {-1, 1, MountainDiagonal},
    {1, -1, MountainDiagonal},
    {-1, -1, MountainDiagonal},
};
inline constexpr rocks::usize MountainNeighborCount =
    sizeof(MountainNeighbors) / sizeof(MountainNeighbors[0]);

} // namespace sandbox::mountain
