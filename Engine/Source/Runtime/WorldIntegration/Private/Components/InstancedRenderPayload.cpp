#include "InstancedRenderPayload.h"

#include <RenderBase/LcgFractionStream.h>

namespace rocks::instanced_render {

render::RenderInstanceMatrix ToMatrix(const Transform& transform) noexcept {
    const Mat4d matrix = transform.ToMatrix();
    render::RenderInstanceMatrix result;
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 4; ++row) {
            result.columns[column][row] = static_cast<float>(matrix.At(row, column));
        }
    }

    return result;
}

void FillRandoms(int32 seed, uint32 first, Span<float> out) noexcept {
    render::LcgFractionStream stream(static_cast<uint32>(seed));
    stream.Skip(first);
    for (float& value : out) {
        value = stream.NextFraction();
    }
}

float RandomAt(int32 seed, uint32 index) noexcept {
    render::LcgFractionStream stream(static_cast<uint32>(seed));
    stream.Skip(index);
    return stream.NextFraction();
}

} // namespace rocks::instanced_render
