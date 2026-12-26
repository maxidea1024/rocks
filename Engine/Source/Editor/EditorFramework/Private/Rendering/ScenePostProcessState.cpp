#include "ScenePostProcessState.h"

#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/PostProcess/PostProcessAssets.generated.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/PostProcess/PostProcessSettings.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 후처리 볼륨의 바뀜을 알아채는 자리다(Docs/Design/RocksStrata 37장 37.13절 STD358).
namespace rocks::editor {

namespace {

bool SameProperties(const PostProcessVolumeProperties& a,
                    const PostProcessVolumeProperties& b) noexcept {
    return a.enabled == b.enabled && a.unbound == b.unbound && a.blendRadius == b.blendRadius &&
           a.blendWeight == b.blendWeight && a.priority == b.priority && a.size == b.size;
}

} // namespace

ScenePostProcessState::ScenePostProcessState(Allocator& allocator, const World& world) noexcept
    : world_(&world), volumes_(allocator) {
}

bool ScenePostProcessState::Update(World& world) noexcept {
    if (IsCurrent(world)) {
        return false;
    }

    if (!Remember(world)) {
        volumes_.Clear();
    }

    return true;
}

bool ScenePostProcessState::IsSame(const Volume& volume,
                                   const PostProcessComponent& component) noexcept {
    // 경계 없는 볼륨은 어디 있든 같다.
    const PostProcessVolumeProperties properties = component.VolumeProperties();
    return SameProperties(volume.properties, properties) &&
           (properties.unbound || volume.placement == component.WorldMatrix()) &&
           volume.settings == component.Settings() && volume.assets == component.Assets();
}

bool ScenePostProcessState::IsCurrent(World& world) const noexcept {
    usize at = 0;
    for (const ObjectHandle source : world.PostProcessSources()) {
        // 카메라도 소스 목록에 있지만 편집 view는 그 후처리를 쓰지 않는다.
        bool isSame = false;
        const auto read =
            world.With<PostProcessComponent>(source, [&](PostProcessComponent& component) noexcept {
                isSame = at < volumes_.Size() && volumes_[at].component == source &&
                         IsSame(volumes_[at], component);
            });
        if (!read) {
            continue;
        }

        if (!isSame) {
            return false;
        }

        ++at;
    }

    return at == volumes_.Size();
}

Result<void> ScenePostProcessState::Remember(World& world) noexcept {
    volumes_.Clear();
    for (const ObjectHandle source : world.PostProcessSources()) {
        Volume volume(volumes_.GetAllocator());
        volume.component = source;
        Result<void> copied = Result<void>::Success();
        const auto read =
            world.With<PostProcessComponent>(source, [&](PostProcessComponent& component) noexcept {
                volume.properties = component.VolumeProperties();
                volume.placement = component.WorldMatrix();
                volume.settings = component.Settings();
                copied = volume.assets.TryCopyFrom(component.Assets());
            });
        if (!read) {
            continue;
        }

        if (!copied) {
            return copied;
        }

        if (auto pushed = volumes_.TryPushBack(Move(volume)); !pushed) {
            return Result<void>::Failure(pushed.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
