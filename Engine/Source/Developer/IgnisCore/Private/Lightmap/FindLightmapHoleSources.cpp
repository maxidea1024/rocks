#include <IgnisCore/Lightmap/FindLightmapHoleSources.h>

#include <IgnisCore/Backend/BakeWorkUnit.h>

namespace rocks::ignis {

namespace FindLightmapHoleSources_cpp {

constexpr uint32 PassCount = 2;

struct NeighborOffset {
    int32 x;
    int32 y;
};

// 먼저 만난 이웃을 쓴다. UE DilateDirectionalLuminancePairForDenoising이 마지막에 남기는 이웃과
// 같다.
constexpr NeighborOffset NeighborOrder[] = {{1, 1},  {1, 0},  {1, -1}, {0, 1},
                                            {0, -1}, {-1, 1}, {-1, 0}, {-1, -1}};

class HolePass {
public:
    HolePass(Span<const uint32> previous, uint32 width, uint32 height) noexcept
        : previous_(previous), width_(width), height_(height) {
    }

    uint32 Find(uint32 x, uint32 y) const noexcept {
        const uint32 own = previous_[IndexOf(x, y)];
        if (own != BakeNoIndex) {
            return own;
        }

        for (const NeighborOffset& offset : NeighborOrder) {
            // 왼쪽과 위로 나가면 uint32로 돌아 큰 값이 되므로 한 번의 비교로 걸러진다.
            const uint32 column = x + static_cast<uint32>(offset.x);
            const uint32 row = y + static_cast<uint32>(offset.y);
            if (column < width_ && row < height_ &&
                previous_[IndexOf(column, row)] != BakeNoIndex) {
                return previous_[IndexOf(column, row)];
            }
        }

        return BakeNoIndex;
    }

private:
    usize IndexOf(uint32 x, uint32 y) const noexcept {
        return static_cast<usize>(y) * width_ + x;
    }

    Span<const uint32> previous_;
    uint32 width_;
    uint32 height_;
};

} // namespace FindLightmapHoleSources_cpp

ErrorCode FindLightmapHoleSources(Span<const LightmapTexelValue> texels, uint32 width,
                                  uint32 height, BakeWorkSplitter& splitter,
                                  Array<uint32>& out) noexcept {
    using namespace FindLightmapHoleSources_cpp;
    const usize count = static_cast<usize>(width) * height;
    if (texels.Size() != count || count >= BakeNoIndex) {
        return ErrorCode::InvalidArgument;
    }

    Array<uint32> previous(out.GetAllocator());
    if (!out.TryResize(count) || !previous.TryResize(count)) {
        return ErrorCode::OutOfMemory;
    }

    for (usize texel = 0; texel < count; ++texel) {
        out[texel] = texels[texel].mapped ? static_cast<uint32>(texel) : BakeNoIndex;
    }

    for (uint32 pass = 0; pass < PassCount; ++pass) {
        Array<uint32> found = static_cast<Array<uint32>&&>(previous);
        previous = static_cast<Array<uint32>&&>(out);
        out = static_cast<Array<uint32>&&>(found);
        const HolePass holes(previous.View(), width, height);
        const ErrorCode error = splitter.ForEach(height, [&](usize row) noexcept {
            const uint32 y = static_cast<uint32>(row);
            for (uint32 x = 0; x < width; ++x) {
                out[row * width + x] = holes.Find(x, y);
            }

            return ErrorCode::None;
        });
        if (error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

} // namespace rocks::ignis
