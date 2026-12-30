#include <IgnisCore/Lightmap/PadLightmapBorder.h>

namespace rocks::ignis {

namespace PadLightmapBorder_cpp {

// 테두리 양쪽의 texel 수다. 한 변이 이 이하면 안쪽이 없다.
constexpr uint32 BorderTexels = 2;

template <typename T>
Result<void> Pad(Span<T> texels, uint32 width, uint32 height) noexcept {
    if (texels.Size() != static_cast<usize>(width) * height) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (width <= BorderTexels || height <= BorderTexels) {
        return Result<void>::Success();
    }

    // 왼쪽과 오른쪽을 먼저 채우면 위와 아래 줄을 통째로 옮길 때 모서리도 맞는다.
    for (uint32 y = 1; y + 1 < height; ++y) {
        const usize row = static_cast<usize>(y) * width;
        texels[row] = texels[row + 1];
        texels[row + width - 1] = texels[row + width - 2];
    }

    const usize lastRow = static_cast<usize>(height - 1) * width;
    for (uint32 x = 0; x < width; ++x) {
        texels[x] = texels[width + x];
        texels[lastRow + x] = texels[lastRow - width + x];
    }

    return Result<void>::Success();
}

} // namespace PadLightmapBorder_cpp

Result<void> PadLightmapBorder(Span<LightmapTexelValue> texels, uint32 width,
                               uint32 height) noexcept {
    return PadLightmapBorder_cpp::Pad(texels, width, height);
}

Result<void> PadLightmapBorder(Span<float> values, uint32 width, uint32 height) noexcept {
    return PadLightmapBorder_cpp::Pad(values, width, height);
}

} // namespace rocks::ignis
