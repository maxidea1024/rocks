#include <Base/NumericLimits.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/MathUtility.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstances.h>

#include "InstancedRenderPayload.h"

// 한 번에 넣을 인스턴스 묶음이다(Docs/Design/EngineRuntime 43.12절).
namespace rocks {

InstancedStaticMeshInstances::InstancedStaticMeshInstances(Allocator& allocator) noexcept
    : instances_(allocator), customData_(allocator) {
}

Result<void>
InstancedStaticMeshInstances::Assign(Array<InstancedStaticMeshInstanceData>&& instances,
                                     Array<float>&& customData,
                                     int32 numCustomDataFloats) noexcept {
    constexpr usize MaxCount = static_cast<usize>(NumericLimits<int32>::Max());
    if (numCustomDataFloats < 0 || instances.Size() > MaxCount ||
        customData.Size() != instances.Size() * static_cast<usize>(numCustomDataFloats)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const InstancedStaticMeshInstanceData& instance : instances) {
        if (!instance.transform.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const float value : customData) {
        if (!math::IsFinite(value)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    instances_ = Move(instances);
    customData_ = Move(customData);
    numCustomDataFloats_ = numCustomDataFloats;
    payload_ = SharedPtr<const render::RenderInstancePayload>();
    hasBounds_ = false;
    return Result<void>::Success();
}

Result<void> InstancedStaticMeshInstances::Prepare(int32 randomSeed,
                                                   const ComponentBounds* meshBounds) noexcept {
    Allocator& allocator = instances_.GetAllocator();
    auto made = SharedPtr<render::RenderInstancePayload>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 새로 넣은 인스턴스는 자리가 번호와 같다. 점유·세대·표시는 비워 둔다(모두 같다).
    render::RenderInstancePayload& payload = *made.Value();
    if (auto sized = payload.transforms.TryResize(instances_.Size()); !sized) {
        return sized;
    }

    if (auto sized = payload.randoms.TryResize(instances_.Size()); !sized) {
        return sized;
    }

    if (auto copied = payload.customData.TryAppend(customData_.View()); !copied) {
        return copied;
    }

    for (usize index = 0; index < instances_.Size(); ++index) {
        payload.transforms[index] = instanced_render::ToMatrix(instances_[index].transform);
    }

    instanced_render::FillRandoms(randomSeed, 0, payload.randoms.View());
    payload_ = Move(made.Value());
    preparedSeed_ = randomSeed;
    hasBounds_ = meshBounds != nullptr && !instances_.IsEmpty();
    if (hasBounds_) {
        meshBounds_ = *meshBounds;
        ComponentBounds box = *meshBounds;
        box.sphereRadius = 0.0;
        for (usize index = 0; index < instances_.Size(); ++index) {
            const ComponentBounds instance = TransformComponentBounds(
                box, instances_[index].transform.ToMatrix(), BoundsSphereRule::BoxExtent);
            localBounds_ = index == 0 ? instance : UnionBoxSphereBounds(localBounds_, instance);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
