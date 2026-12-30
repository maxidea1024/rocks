#include "MaterialSceneRadiaVolumeImage.h"

#include <Core/Math/MathUtility.h>

#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox::radia_test {

RadiaVolumeImage::RadiaVolumeImage(const Array<uint8>& texels,
                                   const render::RadiaTranslucencyLayout& layout) noexcept
    : texels_(texels), layout_(layout) {
}

bool RadiaVolumeImage::IsComplete() const noexcept {
    const IntVec2 size = layout_.TextureSize();
    return !layout_.IsEmpty() &&
           texels_.Size() == static_cast<usize>(size.x) * static_cast<usize>(size.y) * 8;
}

RadiaVolumeLight RadiaVolumeImage::Cell(const IntVec3& cell) const noexcept {
    const usize width = static_cast<usize>(layout_.TextureSize().x);
    const usize row = static_cast<usize>(cell.y);
    const usize column = static_cast<usize>(cell.z * layout_.cells.x + cell.x);
    const usize first = row * width + column;
    const usize second = first + static_cast<usize>(layout_.cells.y) * width;
    return RadiaVolumeLight{PixelColor(texels_, first), PixelColor(texels_, second),
                            PixelAlpha(texels_, first)};
}

RadiaVolumeLight RadiaVolumeImage::Sample(const Vec3d& at) const noexcept {
    int32 lower[3];
    double between[3];
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double last = static_cast<double>(CellsAlong(axis) - 1);
        const double position = math::Clamp(at[axis] - 0.5, 0.0, last);
        lower[axis] = static_cast<int32>(position);
        between[axis] = position - lower[axis];
    }

    RadiaVolumeLight sum;
    for (uint32 corner = 0; corner < 8; ++corner) {
        int32 cell[3];
        double weight = 1.0;
        for (uint32 axis = 0; axis < 3; ++axis) {
            const bool upper = ((corner >> axis) & 1u) != 0;
            cell[axis] = math::Min(lower[axis] + (upper ? 1 : 0), CellsAlong(axis) - 1);
            weight *= upper ? between[axis] : 1.0 - between[axis];
        }

        const RadiaVolumeLight light = Cell(IntVec3{cell[0], cell[1], cell[2]});
        sum.average = sum.average + light.average * weight;
        sum.moment = sum.moment + light.moment * weight;
        sum.valid += light.valid * weight;
    }

    const double scale = sum.valid > 0.0 ? 1.0 / sum.valid : 0.0;
    sum.average = sum.average * scale;
    sum.moment = sum.moment * scale;
    return sum;
}

RadiaVolumeLight RadiaVolumeImage::OnRay(uint32 column, uint32 row, double depth) const noexcept {
    const double pixels = layout_.pixelSize;
    const float slice = render::RadiaTranslucencySliceOfDepth(static_cast<float>(depth));
    return Sample(Vec3d((column + 0.5) / pixels, (row + 0.5) / pixels, static_cast<double>(slice)));
}

int32 RadiaVolumeImage::CellsAlong(uint32 axis) const noexcept {
    return axis == 0 ? layout_.cells.x : axis == 1 ? layout_.cells.y : layout_.cells.z;
}

} // namespace sandbox::radia_test
