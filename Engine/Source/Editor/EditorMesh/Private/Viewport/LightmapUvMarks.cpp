#include "LightmapUvMarks.h"

#include <Core/Math/MathUtility.h>
#include <MeshTools/LightmapUvTexels.h>

namespace rocks::editor {

namespace lightmap_uv_marks_file {

namespace {

// 격자의 안쪽을 묶음으로 나눈 것이다.
struct MarkGrid {
    const LightmapUvTexels& texels;
    // 안쪽이 시작하는 texel과 안쪽의 한 변이다.
    uint32 border = 0;
    uint32 inner = 0;
    // 묶음의 한 변(texel)과 묶음의 수다.
    uint32 step = 1;
    uint32 side = 0;

    // 묶음 (x, y)에 잘못된 texel이 있는지다.
    bool IsMarked(uint32 x, uint32 y) const noexcept {
        const uint32 endY = math::Min((y + 1) * step, inner);
        const uint32 endX = math::Min((x + 1) * step, inner);
        for (uint32 v = y * step; v < endY; ++v) {
            const usize row = static_cast<usize>(v + border) * texels.resolution + border;
            for (uint32 u = x * step; u < endX; ++u) {
                if (texels.texels[row + u] != LightmapUvTexel::Clean) {
                    return true;
                }
            }
        }

        return false;
    }

    // 묶음의 경계 at의 UV다.
    float Uv(uint32 at) const noexcept {
        return static_cast<float>(math::Min(at * step, inner)) / static_cast<float>(inner);
    }
};

} // namespace

} // namespace lightmap_uv_marks_file

using namespace lightmap_uv_marks_file;

Result<void> CollectLightmapUvMarks(const LightmapUvTexels& texels,
                                    Array<LightmapUvMark>& out) noexcept {
    out.Clear();
    if (texels.overlappingCount == 0 && texels.crowdedCount == 0) {
        return Result<void>::Success();
    }

    const uint32 border = texels.resolution > 2 ? 1 : 0;
    const uint32 inner = texels.resolution - 2 * border;
    const uint32 step = (inner + LightmapUvMarksMaxSide - 1) / LightmapUvMarksMaxSide;
    const MarkGrid grid{.texels = texels,
                        .border = border,
                        .inner = inner,
                        .step = step,
                        .side = (inner + step - 1) / step};
    for (uint32 y = 0; y < grid.side; ++y) {
        uint32 x = 0;
        while (x < grid.side) {
            if (!grid.IsMarked(x, y)) {
                ++x;
                continue;
            }

            const uint32 first = x;
            while (x < grid.side && grid.IsMarked(x, y)) {
                ++x;
            }

            if (auto added =
                    out.TryPushBack({{grid.Uv(first), grid.Uv(y)}, {grid.Uv(x), grid.Uv(y + 1)}});
                !added) {
                out.Clear();
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
