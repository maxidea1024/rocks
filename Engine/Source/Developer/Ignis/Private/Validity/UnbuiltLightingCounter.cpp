#include "../IgnisAllocator.h"
#include "UnbuiltComponents.h"

#include <Ignis/IgnisValidityProvider.h>
#include <Ignis/UnbuiltLightingCounter.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// 다시 구워야 하는 물체 수를 프레임에 나눠 센다(Docs/Design/Ignis 14.16.7절).
namespace rocks {

UnbuiltLightingCounter::UnbuiltLightingCounter() noexcept
    : actors_(detail::IgnisAllocator()), components_(detail::IgnisAllocator()) {
}

void UnbuiltLightingCounter::Clear() noexcept {
    actors_.Clear();
    components_.Clear();
    cursor_ = 0;
    count_ = UnbuiltLighting();
    seen_ = Seen();
    isSweeping_ = false;
    requested_ = true;
    isWaiting_ = false;
}

void UnbuiltLightingCounter::Update(World& world, IgnisValidityProvider& provider,
                                    uint32 actors) noexcept {
    auto* registry = world.GetSubsystem<LevelLightingRegistry>();
    bool disabled = false;
    auto read = world.WithWorldSettings<WorldSettings>([&](WorldSettings& settings) noexcept {
        disabled = settings.forceNoPrecomputedLighting;
        forceVolumeLightmapsOnly_ = settings.forceVolumeLightmapsOnly;
    });
    if (!read || disabled || registry == nullptr) {
        Clear();
        // 설정이나 등록부가 바뀌면 Update가 알아본다. 셸을 깨워 둘 까닭이 없다.
        isWaiting_ = true;
        return;
    }

    const Seen seen = ReadSeen(world, provider, *registry);
    if (!(seen == seen_)) {
        seen_ = seen;
        requested_ = true;
    }

    isWaiting_ = MustWait(provider, *registry);
    if (!isSweeping_ && (!requested_ || isWaiting_ || !Begin(world))) {
        return;
    }

    const bake_validity::UnbuiltQuery query{world, provider, *registry, forceVolumeLightmapsOnly_};
    for (uint32 step = 0; step < actors && cursor_ < actors_.Size(); ++step) {
        const ObjectHandle actor = actors_[cursor_];
        if (!bake_validity::ListLiveComponents(world, actor, components_)) {
            // 다음 Update에 이 Actor부터 다시 한다.
            return;
        }

        ++cursor_;
        for (const ObjectHandle component : components_) {
            const bake_validity::UnbuiltKind kind =
                bake_validity::ClassifyUnbuilt(query, actor, component);
            sweeping_.primitives += kind == bake_validity::UnbuiltKind::Primitive ? 1 : 0;
            sweeping_.lights += kind == bake_validity::UnbuiltKind::Light ? 1 : 0;
        }
    }

    if (cursor_ < actors_.Size()) {
        return;
    }

    isSweeping_ = false;
    actors_.Clear();
    // 돌다가 모르는 메시를 만났거나 자료가 다시 내려갔다. 다 읽은 뒤 다시 센다.
    isWaiting_ = MustWait(provider, *registry);
    if (isWaiting_) {
        requested_ = true;
        return;
    }

    count_ = sweeping_;
    ++sweepCount_;
}

UnbuiltLightingCounter::Seen
UnbuiltLightingCounter::ReadSeen(World& world, const IgnisValidityProvider& provider,
                                 const LevelLightingRegistry& registry) noexcept {
    const LevelLightingRegistryStats stats = registry.Stats();
    Seen seen;
    seen.providerRevision = provider.Revision();
    seen.lightRevision = world.LightRevision();
    seen.registrations = stats.registrations;
    seen.registered = stats.registered;
    world.ForEachLevel([&seen](ObjectHandle) noexcept { ++seen.levels; });
    return seen;
}

bool UnbuiltLightingCounter::MustWait(const IgnisValidityProvider& provider,
                                      const LevelLightingRegistry& registry) noexcept {
    // 지난 자료의 물체는 새 판이 올 때까지 굽지 않은 것으로 답하므로 세지 않고 기다린다.
    const LevelLightingRegistryStats stats = registry.Stats();
    return provider.PendingCount() > 0 ||
           (registry.Manager() != nullptr && stats.pending + stats.outdated > 0);
}

bool UnbuiltLightingCounter::Begin(World& world) noexcept {
    actors_.Clear();
    bool listed = true;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        auto level = world.GetActorLevel(actor);
        // 영구 Level의 것은 굽지 않는다.
        if (listed && level && level.Value() != world.PersistentLevel()) {
            listed = actors_.TryPushBack(actor).IsOk();
        }
    });
    if (!listed) {
        return false;
    }

    cursor_ = 0;
    sweeping_ = UnbuiltLighting();
    requested_ = false;
    isSweeping_ = true;
    return true;
}

} // namespace rocks
