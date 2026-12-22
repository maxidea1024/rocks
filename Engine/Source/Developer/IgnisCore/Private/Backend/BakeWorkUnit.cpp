#include <IgnisCore/Backend/BakeWorkUnit.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

#include "../Scene/BakeLightBounds.h"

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

    // 메시 하나를 여러 인스턴스가 쓰므로 지역 상자는 한 번만 잰다.
    Array<BakeBox> boxes(units.GetAllocator());
    if (!boxes.TryResize(scene.meshes.Size())) {
        return ErrorCode::OutOfMemory;
    }

    for (usize index = 0; index < scene.allocations.Size(); ++index) {
        const BakeInstance& instance = scene.instances[scene.allocations[index].instance];
        BakeBox& local = boxes[instance.mesh];
        if (local.isEmpty) {
            local = BakeMeshBox(scene.meshes[instance.mesh]);
        }

        if (!IsReachedByChannel(scene, TransformBakeBox(instance.localToWorld, local))) {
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

} // namespace BakeWorkUnit_cpp

Result<Array<BakeWorkUnit>> ListBakeWorkUnits(const BakeScene& scene,
                                              Allocator& allocator) noexcept {
    using namespace BakeWorkUnit_cpp;
    Array<BakeWorkUnit> units(allocator);
    ErrorCode error = AppendLightmapUnits(scene, units);
    if (error == ErrorCode::None) {
        RunDeterministicBody([&]() noexcept { error = AppendShadowUnits(scene, units); });
    }

    return error == ErrorCode::None
               ? Result<Array<BakeWorkUnit>>::Success(static_cast<Array<BakeWorkUnit>&&>(units))
               : Result<Array<BakeWorkUnit>>::Failure(error);
}

} // namespace rocks::ignis
