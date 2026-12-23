#include "../IgnisAllocator.h"
#include "UnbuiltComponents.h"

#include <Core/Move.h>
#include <Ignis/IgnisValidityProvider.h>
#include <Ignis/UnbuiltLighting.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// 다시 구워야 하는 물체의 목록이다(Docs/Design/Ignis 14.16.7절).
namespace rocks {

namespace unbuilt_lighting {

namespace {

// actor의 구운 결과가 levels 가운데 하나의 자료에 들어가는지다. Level 인스턴스의 것은 주 Level에
// 들어간다. 영구 Level의 것은 굽지 않는다.
bool IsInLevels(World& world, ObjectHandle actor, Span<const ObjectHandle> levels) noexcept {
    auto level = world.GetActorLevel(actor);
    if (!level || level.Value() == world.PersistentLevel()) {
        return false;
    }

    if (levels.IsEmpty()) {
        return true;
    }

    auto instance = world.GetLevelInstanceGuid(level.Value());
    const bool isInstance = instance && !(instance.Value() == Guid{});
    const ObjectHandle owner = isInstance ? world.MainLevel() : level.Value();
    for (const ObjectHandle candidate : levels) {
        if (candidate == owner) {
            return true;
        }
    }

    return false;
}

Result<void> AppendActor(const bake_validity::UnbuiltQuery& query, ObjectHandle actor,
                         Array<ObjectHandle>& components, UnbuiltLightingObjects& out) noexcept {
    if (auto listed = bake_validity::ListLiveComponents(query.world, actor, components); !listed) {
        return listed;
    }

    for (const ObjectHandle component : components) {
        const bake_validity::UnbuiltKind kind =
            bake_validity::ClassifyUnbuilt(query, actor, component);
        if (kind == bake_validity::UnbuiltKind::None) {
            continue;
        }

        Array<ObjectHandle>& target =
            kind == bake_validity::UnbuiltKind::Light ? out.lights : out.primitives;
        if (auto pushed = target.TryPushBack(component); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace unbuilt_lighting

UnbuiltLightingObjects::UnbuiltLightingObjects() noexcept
    : primitives(detail::IgnisAllocator()), lights(detail::IgnisAllocator()) {
}

Result<void> FindUnbuiltLighting(World& world, IgnisValidityProvider& provider,
                                 Span<const ObjectHandle> levels,
                                 UnbuiltLightingObjects& out) noexcept {
    using namespace unbuilt_lighting;
    out = UnbuiltLightingObjects();
    auto* registry = world.GetSubsystem<LevelLightingRegistry>();
    bool disabled = false;
    bool forceVolume = false;
    auto read = world.WithWorldSettings<WorldSettings>([&](WorldSettings& settings) noexcept {
        disabled = settings.forceNoPrecomputedLighting;
        forceVolume = settings.forceVolumeLightmapsOnly;
    });
    if (!read || disabled || registry == nullptr) {
        return read;
    }

    Array<ObjectHandle> actors(detail::IgnisAllocator());
    Result<void> listed = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (listed && IsInLevels(world, actor, levels)) {
            listed = actors.TryPushBack(actor);
        }
    });
    if (!listed) {
        return listed;
    }

    const bake_validity::UnbuiltQuery query{world, provider, *registry, forceVolume};
    Array<ObjectHandle> components(detail::IgnisAllocator());
    for (const ObjectHandle actor : actors) {
        if (auto appended = AppendActor(query, actor, components, out); !appended) {
            out = UnbuiltLightingObjects();
            return appended;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
