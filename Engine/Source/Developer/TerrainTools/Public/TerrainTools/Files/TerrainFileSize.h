#pragma once

#include <Base/Types.h>

namespace rocks {

// 지형 파일 하나나 타일을 붙인 전체의 크기다(정점 수).
struct TerrainFileSize {
    // 읽는 한 변의 상한이다. 새 지형은 한 변이 8192 정점 아래라 이보다 큰 파일은 쓸 곳이 없다.
    static constexpr int32 MaxSide = 16384;

    int32 width = 0;
    int32 height = 0;

    constexpr bool IsValid() const noexcept {
        return width > 0 && height > 0 && width <= MaxSide && height <= MaxSide;
    }

    constexpr usize Count() const noexcept {
        return static_cast<usize>(width) * static_cast<usize>(height);
    }

    friend constexpr bool operator==(const TerrainFileSize&,
                                     const TerrainFileSize&) noexcept = default;
};

} // namespace rocks
