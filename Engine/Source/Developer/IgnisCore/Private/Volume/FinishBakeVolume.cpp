#include <IgnisCore/Volume/FinishBakeVolume.h>

#include <Core/Math/MathUtility.h>

#include "BakeVolumeEncoder.h"

namespace rocks::ignis {

namespace FinishBakeVolume_cpp {

// 부모와 이만큼도 다르지 않은 벽돌을 거둔다(UE MinBrickError).
constexpr double MinBrickError = 0.01;

// 층 하나의 채널마다 제곱 오차를 모은다.
struct LayerError {
    void Add(const Vec3& difference) noexcept {
        x += double{difference.x} * difference.x;
        y += double{difference.y} * difference.y;
        z += double{difference.z} * difference.z;
    }

    double Largest() const noexcept {
        return math::Sqrt(math::Max(math::Max(x, y), z) / BakeVolumeBrickPoints);
    }

    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

bool IsLikeParent(const BakeVolumeField& field, uint32 brick) noexcept {
    LayerError ambient;
    LayerError sky;
    LayerError shadowing;
    for (uint32 point = 0; point < BakeVolumeBrickPoints; ++point) {
        const VolumeLightmapSample& sample = field.Sample(brick, point);
        const VolumeLightmapSample parent =
            field.SampleAt(1, field.Bricks()[brick].SampleAt(point));
        ambient.Add(sample.shCoefficients[0] - parent.shCoefficients[0]);
        sky.Add(sample.skyBentNormal - parent.skyBentNormal);
        shadowing.Add(
            Vec3(sample.directionalLightShadowing - parent.directionalLightShadowing, 0.0f, 0.0f));
    }

    return ambient.Largest() < MinBrickError && sky.Largest() < MinBrickError &&
           shadowing.Largest() < MinBrickError;
}

uint32 CountInvalid(const BakeVolumeField& field, uint32 brick) noexcept {
    uint32 count = 0;
    for (uint32 point = 0; point < BakeVolumeBrickPoints; ++point) {
        count += field.IsValid(brick, point) ? 0 : 1;
    }

    return count;
}

} // namespace FinishBakeVolume_cpp

uint32 RemoveBuriedBakeVolumeBricks(BakeVolumeField& field) noexcept {
    using namespace FinishBakeVolume_cpp;
    uint32 removed = 0;
    for (uint32 brick = 0; brick < field.Bricks().Size(); ++brick) {
        if (field.Bricks()[brick].step != BakeVolumeCoarsestStep && !field.HasChildren(brick) &&
            CountInvalid(field, brick) == BakeVolumeBrickPoints) {
            field.Remove(brick);
            ++removed;
        }
    }

    return removed;
}

Result<uint32> TrimBakeVolumeByError(BakeVolumeField& field, BakeWorkSplitter& splitter) noexcept {
    using namespace FinishBakeVolume_cpp;
    const usize count = field.Bricks().Size();
    Array<uint8> isMarked(field.GetAllocator());
    if (!isMarked.TryResize(count)) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    // 단계 1의 표본은 바뀌지 않으므로 벽돌마다 따로 정한다.
    constexpr usize BricksPerSlice = 8;
    const ErrorCode error =
        ForEachSlice(splitter, count, BricksPerSlice, [&](usize index) noexcept {
            const auto brick = static_cast<uint32>(index);
            const bool isFinest = field.Bricks()[brick].step == 0 && !field.IsRemoved(brick);
            isMarked[index] = isFinest && IsLikeParent(field, brick) ? 1 : 0;
        });
    if (error != ErrorCode::None) {
        return Result<uint32>::Failure(error);
    }

    uint32 removed = 0;
    for (uint32 brick = 0; brick < count; ++brick) {
        if (isMarked[brick] != 0) {
            field.Remove(brick);
            ++removed;
        }
    }

    return Result<uint32>::Success(removed);
}

Result<BakedVolume> FinishBakeVolume(BakeVolumeField& field, bool hasSkyLayer,
                                     BakeWorkSplitter& splitter) noexcept {
    using namespace FinishBakeVolume_cpp;
    BakedVolume out(field.GetAllocator());
    const BakeVolumeGrid& grid = field.Grid();
    out.minimum = grid.minimum;
    out.cellSize = grid.cellSize;
    out.indexCells = grid.IndexCells();
    out.hasSkyLayer = hasSkyLayer;
    for (uint32 brick = 0; brick < field.Bricks().Size(); ++brick) {
        out.invalidSamples += CountInvalid(field, brick);
    }

    out.buriedBricks = RemoveBuriedBakeVolumeBricks(field);
    if (const ErrorCode error = FillBakeVolume(field, splitter); error != ErrorCode::None) {
        return Result<BakedVolume>::Failure(error);
    }

    auto trimmed = TrimBakeVolumeByError(field, splitter);
    if (!trimmed) {
        return Result<BakedVolume>::Failure(trimmed.Error());
    }

    out.trimmedBricks = trimmed.Value();
    BakeVolumeEncoder encoder(field, splitter, out);
    const ErrorCode error = encoder.Encode();
    return error == ErrorCode::None ? Result<BakedVolume>::Success(static_cast<BakedVolume&&>(out))
                                    : Result<BakedVolume>::Failure(error);
}

} // namespace rocks::ignis
