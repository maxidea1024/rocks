#pragma once

#include <Base/Types.h>
#include <Core/Containers/InlineArray.h>
#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

// mip 사슬 하나의 배치다. mip 0부터 1 × 1까지 차례로 이어 붙인다. 텍스처 원본(TextureSource)의
// bulk와 같은 배치라 만든 byte를 그대로 넘긴다.
//
// 예:
//   const LightmapMipChain chain(1024, 1024);
//   bytes.TryResize(chain.TexelCount() * 4);
//   const LightmapMipChain::Level& level = chain.LevelAt(2); // 256 × 256
class LightmapMipChain {
public:
    // 한 변이 16,384인 사슬까지 담는다.
    static constexpr uint32 MaxLevels = 15;

    struct Level {
        uint32 width = 0;
        uint32 height = 0;
        // 사슬의 처음부터 센 texel 수다.
        usize offset = 0;

        usize TexelCount() const noexcept {
            return static_cast<usize>(width) * height;
        }
    };

    // width와 height는 1 이상 16,384 이하인 2의 거듭제곱이다.
    LightmapMipChain(uint32 width, uint32 height) noexcept {
        Level level{width, height, 0};
        levels_.PushBack(level);
        while (level.width > 1 || level.height > 1) {
            level = Level{math::Max(level.width / 2, 1u), math::Max(level.height / 2, 1u),
                          level.offset + level.TexelCount()};
            levels_.PushBack(level);
        }
    }

    uint32 LevelCount() const noexcept {
        return static_cast<uint32>(levels_.Size());
    }

    const Level& LevelAt(uint32 mip) const noexcept {
        return levels_[mip];
    }

    // 모든 mip의 texel 수다.
    usize TexelCount() const noexcept {
        const Level& last = levels_[levels_.Size() - 1];
        return last.offset + last.TexelCount();
    }

private:
    InlineArray<Level, MaxLevels> levels_;
};

} // namespace rocks::ignis
