#include <IgnisCore/Backend/BakeWorkUnit.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

#include "../Scene/BakeImportanceBox.h"
#include "../Scene/BakeLightBounds.h"
#include "../Scene/BakeMeshBoxes.h"
#include "../Shadow/BakeDepthProjection.h"

namespace rocks::ignis {

namespace BakeWorkUnit_cpp {

ErrorCode AppendUnit(BakeWorkUnit unit, Array<BakeWorkUnit>& units) noexcept {
    if (units.Size() >= NumericLimits<uint32>::Max()) {
        return ErrorCode::CapacityExceeded;
    }

    unit.index = static_cast<uint32>(units.Size());
    return units.TryPushBack(unit) ? ErrorCode::None : ErrorCode::OutOfMemory;
}

ErrorCode AppendLightmapUnits(const BakeScene& scene, Array<BakeWorkUnit>& units) noexcept {
    for (usize index = 0; index < scene.allocations.Size(); ++index) {
        const uint32 resolution = scene.allocations[index].resolution;
        for (uint32 y = 0; y < resolution; y += BakeTileSize) {
            for (uint32 x = 0; x < resolution; x += BakeTileSize) {
                BakeWorkUnit unit;
                unit.allocation = static_cast<uint32>(index);
                unit.rect = BakeTexelRect{x, y, math::Min(BakeTileSize, resolution - x),
                                          math::Min(BakeTileSize, resolution - y)};
                if (const ErrorCode error = AppendUnit(unit, units); error != ErrorCode::None) {
                    return error;
                }
            }
        }
    }

    return ErrorCode::None;
}

bool HasShadowChannel(const BakeScene& scene) noexcept {
    for (const int32 channel : scene.shadowChannels) {
        if (channel != NoShadowMapChannel) {
            return true;
        }
    }

    return false;
}

bool IsReachedByChannel(const BakeScene& scene, const BakeBox& box) noexcept {
    for (usize light = 0; light < scene.lights.Size(); ++light) {
        if (scene.shadowChannels[light] != NoShadowMapChannel &&
            DoesBakeLightReachBox(scene.lights[light], box)) {
            return true;
        }
    }

    return false;
}

ErrorCode AppendShadowUnits(const BakeScene& scene, Array<BakeWorkUnit>& units) noexcept {
    if (!HasShadowChannel(scene)) {
        return ErrorCode::None;
    }

    BakeMeshBoxes boxes(scene, units.GetAllocator());
    if (const ErrorCode error = boxes.Prepare(); error != ErrorCode::None) {
        return error;
    }

    for (usize index = 0; index < scene.allocations.Size(); ++index) {
        const BakeInstance& instance = scene.instances[scene.allocations[index].instance];
        if (!IsReachedByChannel(scene, boxes.InstanceBox(instance))) {
            continue;
        }

        BakeWorkUnit unit;
        unit.allocation = static_cast<uint32>(index);
        unit.rect = WholeBakeAllocation(scene.allocations[index]);
        unit.kind = BakeWorkUnitKind::StaticShadow;
        if (const ErrorCode error = AppendUnit(unit, units); error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

// 채널을 받지 못한 광원도 만든다(UE GPU Lightmass Scene.cpp CastsStationaryShadow).
ErrorCode AppendDepthMapUnits(const BakeScene& scene, Array<BakeWorkUnit>& units) noexcept {
    // 장면 전체를 재므로 directional이 있을 때 한 번만 구한다.
    Optional<BakeBox> importance;
    for (usize index = 0; index < scene.lights.Size(); ++index) {
        const BakeLight& light = scene.lights[index];
        if (light.mobility != BakeLightMobility::Stationary || !light.castShadow) {
            continue;
        }

        if (light.type == BakeLightType::Directional && !importance.HasValue()) {
            BakeBox box;
            if (const ErrorCode error = MeasureBakeImportanceBox(scene, units.GetAllocator(), box);
                error != ErrorCode::None) {
                return error;
            }

            importance.Emplace(box);
        }

        const BakeDepthProjection projection(light, importance.HasValue() ? importance.Value()
                                                                          : BakeBox{});
        BakeWorkUnit unit;
        unit.allocation = BakeNoIndex;
        unit.rect = BakeTexelRect{0, 0, projection.Width(), projection.Height()};
        unit.kind = BakeWorkUnitKind::ShadowDepthMap;
        unit.light = static_cast<uint32>(index);
        if (const ErrorCode error = AppendUnit(unit, units); error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

ErrorCode AppendVolumeUnits(uint32 brickCount, Array<BakeWorkUnit>& units) noexcept {
    for (uint32 first = 0; first < brickCount;) {
        BakeWorkUnit unit;
        unit.allocation = BakeNoIndex;
        unit.kind = BakeWorkUnitKind::VolumeBricks;
        unit.firstBrick = first;
        unit.brickCount = math::Min(BakeBricksPerUnit, brickCount - first);
        if (const ErrorCode error = AppendUnit(unit, units); error != ErrorCode::None) {
            return error;
        }

        first += unit.brickCount;
    }

    return ErrorCode::None;
}

Result<Array<BakeWorkUnit>> TakeUnits(ErrorCode error, Array<BakeWorkUnit>& units) noexcept {
    return error == ErrorCode::None
               ? Result<Array<BakeWorkUnit>>::Success(static_cast<Array<BakeWorkUnit>&&>(units))
               : Result<Array<BakeWorkUnit>>::Failure(error);
}

} // namespace BakeWorkUnit_cpp

Result<Array<BakeWorkUnit>> ListBakeWorkUnits(const BakeScene& scene, uint32 brickCount,
                                              Allocator& allocator) noexcept {
    using namespace BakeWorkUnit_cpp;
    Array<BakeWorkUnit> units(allocator);
    ErrorCode error = AppendLightmapUnits(scene, units);
    if (error == ErrorCode::None) {
        RunDeterministicBody([&]() noexcept {
            error = AppendShadowUnits(scene, units);
            error = error == ErrorCode::None ? AppendDepthMapUnits(scene, units) : error;
        });
    }

    error = error == ErrorCode::None ? AppendVolumeUnits(brickCount, units) : error;
    return TakeUnits(error, units);
}

Result<Array<BakeWorkUnit>> ListBakeLightmapUnits(const BakeScene& scene,
                                                  Allocator& allocator) noexcept {
    using namespace BakeWorkUnit_cpp;
    Array<BakeWorkUnit> units(allocator);
    const ErrorCode error = AppendLightmapUnits(scene, units);
    return TakeUnits(error, units);
}

} // namespace rocks::ignis
