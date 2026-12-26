#include "AddScriptsRun.h"
#include "GameFeatureSides.h"
#include "GameFeaturesLog.h"

#include <Core/Error.h>
#include <GameFeatures/GameFeatureInstance.h>
#include <GameFeatures/GameFeatureScriptSubsystem.h>
#include <World/World.h>

namespace rocks::detail {

Result<void> AddScriptsRun::Prepare(StringView feature,
                                    Span<const GameFeatureScriptEntry> entries) noexcept {
    if (auto named = feature_.TryAssign(feature); !named) {
        return named;
    }

    return entries_.TryAppend(entries);
}

Result<void> AddScriptsRun::OnWorldAdded(GameFeatureInstance& instance, World& world) noexcept {
    // 만들고 나서 적지 못하는 일이 없게 자리를 먼저 잡는다.
    if (auto reserved = made_.TryReserve(made_.Size() + entries_.Size()); !reserved) {
        return reserved;
    }

    auto* const scripts = world.GetSubsystem<GameFeatureScriptSubsystem>();
    for (usize index = 0; index < entries_.Size(); ++index) {
        const GameFeatureScriptEntry& entry = entries_[index];
        if (!AppliesToNetMode(entry.onClient, entry.onServer, instance.GetNetMode())) {
            continue;
        }

        const auto script = scripts != nullptr ? scripts->Add(world, entry.scriptClass.Id())
                                               : Result<ObjectHandle>::Failure(ErrorCode::NotReady);
        if (!script) {
            Log::Error(LogGameFeatures,
                       "{Feature}: the object of script entry {Entry} could not be created "
                       "({Error}){Hint}",
                       feature_.View(), index, ErrorCodeName(script.Error()),
                       scripts != nullptr
                           ? StringView()
                           : StringView("; the host does not list GameFeatureScriptSubsystem as a "
                                        "world subsystem"));
            RemoveFrom(world);
            return Result<void>::Failure(script.Error());
        }

        (void)made_.TryPushBack(Made{&world, script.Value()});
    }

    return Result<void>::Success();
}

void AddScriptsRun::OnWorldRemoved(GameFeatureInstance&, World& world) noexcept {
    RemoveFrom(world);
}

void AddScriptsRun::RemoveFrom(World& world) noexcept {
    // 끝난 World에서는 주인이 이미 끝냈고 주인도 없다.
    auto* const scripts = world.GetSubsystem<GameFeatureScriptSubsystem>();
    for (usize index = made_.Size(); index-- > 0;) {
        if (made_[index].world != &world) {
            continue;
        }

        // hook이 이 목록을 보지 않게 먼저 뺀다.
        const ObjectHandle script = made_[index].script;
        (void)made_.TryRemoveAt(index);
        if (scripts != nullptr) {
            scripts->Remove(world, script);
        }
    }
}

} // namespace rocks::detail
