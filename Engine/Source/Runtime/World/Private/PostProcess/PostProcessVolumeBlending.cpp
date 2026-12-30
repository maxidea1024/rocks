#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/PostProcess/PostProcessAssets.generated.h>
#include <World/PostProcess/PostProcessBlending.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/PostProcess/PostProcessSettings.generated.h>
#include <World/PostProcess/PostProcessVolumeBlending.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 후처리 볼륨 모으기·정렬·가중 혼합이다(Docs/Design/EngineRuntime 28.4절).
namespace rocks {

namespace {

// 0으로 나누기를 피하는 최소 혼합 거리(cm)다(UE DoPostProcessVolume "BlendRadius >= 1").
constexpr float PostProcessMinimumBlendRadius = 1.0f;

struct PostProcessVolumeEntry {
    ObjectHandle handle;
    PostProcessVolumeProperties properties;
};

// UE VolumeGuid 대신 handle(slot, generation) 순이다(28.4절 ERD56).
bool HandleBefore(ObjectHandle first, ObjectHandle second) noexcept {
    if (first.slot != second.slot) {
        return first.slot < second.slot;
    }

    return first.generation < second.generation;
}

bool EntryBefore(const PostProcessVolumeEntry& first,
                 const PostProcessVolumeEntry& second) noexcept {
    if (PostProcessVolumeLess(first.properties, second.properties)) {
        return true;
    }

    if (PostProcessVolumeLess(second.properties, first.properties)) {
        return false;
    }

    return HandleBefore(first.handle, second.handle);
}

bool IsRegisteredState(World& world, ObjectHandle component) noexcept {
    auto state = world.GetComponentState(component);
    return state && (state.Value() == ComponentState::Initialized ||
                     state.Value() == ComponentState::Playing);
}

// component가 PostProcessComponent면 정렬 자리에 넣는다(UE InsertPostProcessVolumeEntry 삽입 정렬).
Result<void> InsertVolume(World& world, ObjectHandle component,
                          Array<PostProcessVolumeEntry>& entries) noexcept {
    if (!IsRegisteredState(world, component)) {
        return Result<void>::Success();
    }

    auto properties = world.With<PostProcessComponent>(
        component, [](PostProcessComponent& volume) noexcept { return volume.VolumeProperties(); });
    if (!properties) {
        return Result<void>::Success();
    }

    const PostProcessVolumeEntry entry{component, properties.Value()};
    usize index = 0;
    while (index < entries.Size() && !EntryBefore(entry, entries[index])) {
        ++index;
    }

    return entries.TryInsert(entry, index);
}

} // namespace

bool PostProcessVolumeLess(const PostProcessVolumeProperties& first,
                           const PostProcessVolumeProperties& second) noexcept {
    if (first.priority != second.priority) {
        return first.priority < second.priority;
    }

    if (first.unbound != second.unbound) {
        // 경계 없는 볼륨이 먼저다.
        return first.unbound;
    }

    // 큰 볼륨이 먼저다.
    return first.size > second.size;
}

float PostProcessVolumeWeight(const PostProcessVolumeProperties& properties,
                              const PostProcessEncompass& encompass) noexcept {
    if (!properties.enabled) {
        return 0.0f;
    }

    float weight = math::Clamp(properties.blendWeight, 0.0f, 1.0f);
    if (properties.unbound) {
        return weight;
    }

    const float distance = static_cast<float>(encompass.distance);
    if (!(distance >= 0.0f) || distance > properties.blendRadius) {
        return 0.0f;
    }

    if (properties.blendRadius >= PostProcessMinimumBlendRadius) {
        weight *= 1.0f - distance / properties.blendRadius;
        if (!(weight >= 0.0f && weight <= 1.0f)) {
            return 0.0f;
        }
    }

    return weight;
}

Result<void> CollectPostProcessLayers(World& world, const Vec3d& viewLocation,
                                      Array<PostProcessLayer>& layers) noexcept {
    layers.Clear();
    if (!viewLocation.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<PostProcessVolumeEntry> entries(layers.GetAllocator());
    for (const ObjectHandle source : world.PostProcessSources()) {
        if (auto inserted = InsertVolume(world, source, entries); !inserted) {
            return inserted;
        }
    }

    if (auto reserved = layers.TryReserve(entries.Size()); !reserved) {
        return reserved;
    }

    for (const PostProcessVolumeEntry& entry : entries) {
        // UE DoPostProcessVolume: bounded면 sphereRadius 0으로 거리를 잰다.
        auto encompass = world.With<PostProcessComponent>(
            entry.handle, [&](PostProcessComponent& volume) noexcept {
                return entry.properties.unbound ? PostProcessEncompass{true, 0.0}
                                                : volume.EncompassesPoint(viewLocation);
            });
        const float weight =
            encompass ? PostProcessVolumeWeight(entry.properties, encompass.Value()) : 0.0f;
        if (weight > 0.0f) {
            if (auto pushed = layers.TryPushBack(PostProcessLayer{entry.handle, weight}); !pushed) {
                layers.Clear();
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

void BlendPostProcessLayers(World& world, Span<const PostProcessLayer> layers,
                            PostProcessSettings& settings) noexcept {
    // 표지 합(28.4절): view 연결이 층이 건드린 필드만 옮긴다.
    const auto blend = [&settings](const PostProcessSettings& source, float weight) noexcept {
        OverridePostProcessSettings(settings, source, weight);
        MergePostProcessOverrides(settings, source);
    };
    for (const PostProcessLayer& layer : layers) {
        if (layer.settings != nullptr) {
            blend(*layer.settings, layer.weight);
            continue;
        }

        (void)world.With<PostProcessComponent>(
            layer.source,
            [&](PostProcessComponent& volume) noexcept { blend(volume.Settings(), layer.weight); });
    }
}

Result<uint32> BlendPostProcessVolumes(World& world, Allocator& scratch, const Vec3d& viewLocation,
                                       PostProcessSettings& settings) noexcept {
    Array<PostProcessLayer> layers(scratch);
    if (auto collected = CollectPostProcessLayers(world, viewLocation, layers); !collected) {
        return Result<uint32>::Failure(collected.Error());
    }

    BlendPostProcessLayers(world, layers.View(), settings);
    return Result<uint32>::Success(static_cast<uint32>(layers.Size()));
}

} // namespace rocks
