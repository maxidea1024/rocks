#include <IgnisCore/Lightmap/ListRelevantStaticLights.h>

#include <Base/NumericLimits.h>
#include <IgnisCore/Estimate/DeterministicBody.h>

#include "../Scene/BakeLightsNear.h"

namespace rocks::ignis {

namespace ListRelevantStaticLights_cpp {

ErrorCode ListAll(const BakeScene& scene, Array<BakeBox>& boxes,
                  RelevantStaticLights& out) noexcept {
    for (usize index = 0; index < scene.allocations.Size(); ++index) {
        const BakeInstance& instance = scene.instances[scene.allocations[index].instance];
        BakeBox& local = boxes[instance.mesh];
        if (local.isEmpty) {
            local = BakeMeshBox(scene.meshes[instance.mesh]);
        }

        const BakeBox box = TransformBakeBox(instance.localToWorld, local);
        out.bounds[index] = box.isEmpty ? Box<double>::Empty() : Box<double>(box.low, box.high);
        bool isListed = true;
        ForEachBakeLightReaching(scene, box, [&](uint32 light) noexcept {
            if (scene.lights[light].mobility == BakeLightMobility::Static) {
                isListed = isListed && static_cast<bool>(out.lights.TryPushBack(light));
            }
        });
        if (!isListed) {
            return ErrorCode::OutOfMemory;
        }

        if (out.lights.Size() > NumericLimits<uint32>::Max()) {
            return ErrorCode::CapacityExceeded;
        }

        out.ends[index] = static_cast<uint32>(out.lights.Size());
    }

    return ErrorCode::None;
}

} // namespace ListRelevantStaticLights_cpp

Result<void> ListRelevantStaticLights(const BakeScene& scene, uint32 allocation,
                                      Array<uint32>& out) noexcept {
    out.Clear();
    bool isListed = true;
    RunDeterministicBody([&]() noexcept {
        ForEachBakeLightNear(scene, allocation, [&](uint32 light) noexcept {
            if (scene.lights[light].mobility == BakeLightMobility::Static) {
                isListed = isListed && static_cast<bool>(out.TryPushBack(light));
            }
        });
    });
    return isListed ? Result<void>::Success() : Result<void>::Failure(ErrorCode::OutOfMemory);
}

Result<void> ListAllRelevantStaticLights(const BakeScene& scene,
                                         RelevantStaticLights& out) noexcept {
    out.lights.Clear();
    out.ends.Clear();
    out.bounds.Clear();
    Array<BakeBox> boxes(out.ends.GetAllocator());
    if (!boxes.TryResize(scene.meshes.Size()) || !out.ends.TryResize(scene.allocations.Size()) ||
        !out.bounds.TryResize(scene.allocations.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ErrorCode error = ErrorCode::None;
    RunDeterministicBody(
        [&]() noexcept { error = ListRelevantStaticLights_cpp::ListAll(scene, boxes, out); });
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

} // namespace rocks::ignis
