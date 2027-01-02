#include <IgnisCore/Backend/BakeShadowDepthMap.h>

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>

#include "../Scene/BakeImportanceBox.h"
#include "BakeDepthProjection.h"

namespace rocks::ignis {

namespace BakeShadowDepthMap_cpp {

// 한 줄을 BakeMaxRayBatch개씩 쏜다.
ErrorCode TraceRow(const BakeDepthProjection& projection, uint32 y, BakeBackend& backend,
                   const CancelToken& cancel, Span<uint16> out, Allocator& allocator) noexcept {
    Array<BakeRay> rays(allocator);
    Array<float> distances(allocator);
    for (usize first = 0; first < out.Size(); first += BakeMaxRayBatch) {
        const usize count = math::Min<usize>(BakeMaxRayBatch, out.Size() - first);
        if (!rays.TryResize(count) || !distances.TryResize(count)) {
            return ErrorCode::OutOfMemory;
        }

        for (usize index = 0; index < count; ++index) {
            rays[index] = projection.RayAt(static_cast<uint32>(first + index), y);
        }

        auto traced =
            backend.TraceOccluders(rays.View(), Span<float>(distances.Data(), count), cancel);
        if (!traced) {
            return traced.Error();
        }

        for (usize index = 0; index < count; ++index) {
            const float depth = distances[index] < 0.0f
                                    ? 1.0f
                                    : math::Min(distances[index] / rays[index].maxDistance, 1.0f);
            out[first + index] = Float16::FromFloat(depth).bits;
        }
    }

    return ErrorCode::None;
}

} // namespace BakeShadowDepthMap_cpp

Result<BakeDepthMapUnitData> BakeShadowDepthMap(const BakeScene& scene, const BakeWorkUnit& unit,
                                                BakeBackend& backend, BakeWorkSplitter& splitter,
                                                const CancelToken& cancel,
                                                Allocator& allocator) noexcept {
    if (unit.kind != BakeWorkUnitKind::ShadowDepthMap || unit.light >= scene.lights.Size()) {
        return Result<BakeDepthMapUnitData>::Failure(ErrorCode::InvalidArgument);
    }

    BakeDepthMapUnitData out(allocator);
    out.unit = unit;
    Optional<BakeDepthProjection> made;
    ErrorCode measured = ErrorCode::None;
    RunDeterministicBody([&]() noexcept {
        const BakeLight& light = scene.lights[unit.light];
        BakeBox importance;
        if (light.type == BakeLightType::Directional) {
            measured = MeasureBakeImportanceBox(scene, allocator, importance);
        }

        made.Emplace(light, importance);
        out.worldToLight = made.Value().WorldToLight(scene.origin);
    });
    if (measured != ErrorCode::None) {
        return Result<BakeDepthMapUnitData>::Failure(measured);
    }

    const BakeDepthProjection& projection = made.Value();
    const uint32 width = projection.Width();
    if (unit.rect != BakeTexelRect{0, 0, width, projection.Height()}) {
        return Result<BakeDepthMapUnitData>::Failure(ErrorCode::InvalidArgument);
    }

    if (!out.depths.TryResize(unit.rect.TexelCount())) {
        return Result<BakeDepthMapUnitData>::Failure(ErrorCode::OutOfMemory);
    }

    const ErrorCode error = splitter.ForEach(unit.rect.height, [&](usize row) noexcept {
        const ErrorCode traced = BakeShadowDepthMap_cpp::TraceRow(
            projection, static_cast<uint32>(row), backend, cancel,
            Span<uint16>(out.depths.Data() + row * width, width), allocator);
        splitter.AddProgress(width);
        return traced;
    });
    return error == ErrorCode::None
               ? Result<BakeDepthMapUnitData>::Success(static_cast<BakeDepthMapUnitData&&>(out))
               : Result<BakeDepthMapUnitData>::Failure(error);
}

} // namespace rocks::ignis
