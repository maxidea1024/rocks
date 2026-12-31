#include <Base/NumericLimits.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/MathUtility.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstances.h>

#include "InstancedRenderPayload.h"

// 한 번에 넣을 인스턴스 묶음이다(Docs/Design/EngineRuntime 43.12절).
namespace rocks {

namespace {

// 배열을 옮기면 그 allocator까지 따라온다. source의 것이 allocator가 아니면 복사해 둔다.
template <typename T>
Result<void> CopyForeignArray(Allocator& allocator, const Array<T>& source,
                              Array<T>& copy) noexcept {
    return &source.GetAllocator() == &allocator ? Result<void>::Success()
                                                : copy.TryAppend(source.View());
}

template <typename T>
Array<T>&& OwnArray(Allocator& allocator, Array<T>& source, Array<T>& copy) noexcept {
    return Move(&source.GetAllocator() == &allocator ? source : copy);
}

} // namespace

InstancedStaticMeshInstances::InstancedStaticMeshInstances(Allocator& allocator) noexcept
    : allocator_(&allocator), instances_(allocator), customData_(allocator), randoms_(allocator) {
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

    float largestScale = 0.0f;
    for (const InstancedStaticMeshInstanceData& instance : instances) {
        if (!instance.transform.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        largestScale =
            math::Max(largestScale, static_cast<float>(instance.transform.scale.MaxAbsComponent()));
    }

    for (const float value : customData) {
        if (!math::IsFinite(value)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 실패할 수 있는 복사를 먼저 모두 한다: 실패하면 넘긴 배열도 그대로다.
    Array<InstancedStaticMeshInstanceData> copiedInstances(*allocator_);
    if (auto copied = CopyForeignArray(*allocator_, instances, copiedInstances); !copied) {
        return copied;
    }

    Array<float> copiedCustomData(*allocator_);
    if (auto copied = CopyForeignArray(*allocator_, customData, copiedCustomData); !copied) {
        return copied;
    }

    instances_ = OwnArray(*allocator_, instances, copiedInstances);
    customData_ = OwnArray(*allocator_, customData, copiedCustomData);
    randoms_.Clear();
    numCustomDataFloats_ = numCustomDataFloats;
    largestScale_ = largestScale;
    payload_ = SharedPtr<const render::RenderInstancePayload>();
    hasBounds_ = false;
    return Result<void>::Success();
}

Result<void> InstancedStaticMeshInstances::SetRandoms(Array<float>&& randoms) noexcept {
    if (randoms.Size() != instances_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const float value : randoms) {
        // NaN은 어느 비교도 참이 아니다.
        if (!(value >= 0.0f && value < 1.0f)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Array<float> copied(*allocator_);
    if (auto made = CopyForeignArray(*allocator_, randoms, copied); !made) {
        return made;
    }

    randoms_ = OwnArray(*allocator_, randoms, copied);
    payload_ = SharedPtr<const render::RenderInstancePayload>();
    hasBounds_ = false;
    return Result<void>::Success();
}

Result<void> InstancedStaticMeshInstances::Prepare(int32 randomSeed,
                                                   const ComponentBounds* meshBounds) noexcept {
    auto made = SharedPtr<render::RenderInstancePayload>::TryMake(*allocator_, *allocator_);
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

    if (randoms_.IsEmpty()) {
        instanced_render::FillRandoms(randomSeed, 0, payload.randoms.View());
    } else {
        for (usize index = 0; index < randoms_.Size(); ++index) {
            payload.randoms[index] = randoms_[index];
        }
    }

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
