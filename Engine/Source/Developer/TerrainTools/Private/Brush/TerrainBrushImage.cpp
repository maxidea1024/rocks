// 붓 그림(Docs/Design/Terrain 8.9.4절 — UE LandscapeEdModeBrushes.cpp:1140–1180).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Brush/TerrainBrushImage.h>
#include <TerrainTools/Brush/TerrainImagePlacement.h>

namespace rocks {

namespace {

constexpr float BrushImageMax = 255.0f;

// 한 축에서 섞을 두 texel과 뒤쪽 texel의 몫이다.
struct BrushImageAxis {
    int32 low = 0;
    int32 high = 0;
    float along = 0.0f;
};

BrushImageAxis BrushImageAxisOf(double texel, int32 size) noexcept {
    const double wrapped = TerrainImagePlacement::Wrap(texel, size);
    BrushImageAxis axis;
    axis.low = static_cast<int32>(wrapped);
    axis.high = axis.low + 1 == size ? 0 : axis.low + 1;
    axis.along = static_cast<float>(wrapped - static_cast<double>(axis.low));
    return axis;
}

} // namespace

TerrainBrushImage::TerrainBrushImage(IntVec2 size, Array<uint8>&& values) noexcept
    : size_(size), values_(Move(values)) {
}

Result<SharedPtr<const TerrainBrushImage>>
TerrainBrushImage::Create(IntVec2 size, Array<uint8>&& values) noexcept {
    using CreateResult = Result<SharedPtr<const TerrainBrushImage>>;
    const bool isValid = size.x >= 1 && size.y >= 1 && size.x <= MaxSide && size.y <= MaxSide &&
                         values.Size() == static_cast<usize>(size.x) * static_cast<usize>(size.y);
    if (!isValid) {
        return CreateResult::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<TerrainBrushImage>::TryMake(TerrainAllocator(), size, Move(values));
    return made ? CreateResult::Success(Move(made.Value())) : CreateResult::Failure(made.Error());
}

float TerrainBrushImage::Sample(const Vec2d& texel) const noexcept {
    const BrushImageAxis x = BrushImageAxisOf(texel.x, size_.x);
    const BrushImageAxis y = BrushImageAxisOf(texel.y, size_.y);
    const auto at = [this](int32 column, int32 row) noexcept {
        return static_cast<float>(values_[static_cast<usize>(row) * static_cast<usize>(size_.x) +
                                          static_cast<usize>(column)]);
    };
    const float top = math::Lerp(at(x.low, y.low), at(x.high, y.low), x.along);
    const float bottom = math::Lerp(at(x.low, y.high), at(x.high, y.high), x.along);
    return math::Lerp(top, bottom, y.along) / BrushImageMax;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
