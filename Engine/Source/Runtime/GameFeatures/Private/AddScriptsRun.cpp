#include "AddScriptsRun.h"
#include "GameFeatureSides.h"
#include "GameFeaturesLog.h"

#include <Core/Error.h>
#include <GameFeatures/GameFeatureInstance.h>
#include <GameFeatures/Script/GameFeatureScript.generated.h>
#include <Object/NativeClass.h>
#include <Object/TypeRegistry.h>
#include <World/ScriptObjectHost.h>
#include <World/World.h>

namespace rocks::detail {

Result<void> AddScriptsRun::Prepare(StringView feature,
                                    Span<const GameFeatureScriptEntry> entries) noexcept {
    if (auto named = feature_.TryAssign(feature); !named) {
        return named;
    }

    return entries_.TryAppend(entries);
}

Result<RootRef<Object>> AddScriptsRun::Create(World& world, TypeId scriptClass) noexcept {
    // 스크립트는 다시 읽힐 수 있어 에셋을 읽을 때와 다를 수 있다.
    auto type = world.Objects().Types().AcquireDerivedClass(scriptClass,
                                                            ObjectTypeIdOf<GameFeatureScript>());
    if (!type) {
        return Result<RootRef<Object>>::Failure(type.Error());
    }

    return world.CreateScriptObject(scriptClass, ObjectHandle{}, ScriptObjectPrepare{});
}

Result<void> AddScriptsRun::OnWorldAdded(GameFeatureInstance& instance, World& world) noexcept {
    // 만들고 나서 적지 못하는 일이 없게 자리를 먼저 잡는다.
    if (auto reserved = made_.TryReserve(made_.Size() + entries_.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        const GameFeatureScriptEntry& entry = entries_[index];
        if (!AppliesToNetMode(entry.onClient, entry.onServer, instance.GetNetMode())) {
            continue;
        }

        auto object = Create(world, entry.scriptClass.Id());
        if (!object) {
            Log::Error(LogGameFeatures,
                       "{Feature}: the object of script entry {Entry} could not be created "
                       "({Error})",
                       feature_.View(), index, ErrorCodeName(object.Error()));
            DestroyIn(world);
            return Result<void>::Failure(object.Error());
        }

        (void)made_.TryPushBack(Made{&world, Move(object.Value())});
    }

    return Result<void>::Success();
}

void AddScriptsRun::OnWorldRemoved(GameFeatureInstance&, World& world) noexcept {
    DestroyIn(world);
}

void AddScriptsRun::DestroyIn(World& world) noexcept {
    for (usize index = made_.Size(); index-- > 0;) {
        if (made_[index].world != &world) {
            continue;
        }

        // hook이 이 목록을 보지 않게 먼저 뺀다.
        const Made made = Move(made_[index]);
        (void)made_.TryRemoveAt(index);
        // 끝난 World에서는 ScriptWorld가 hook까지 끝냈다. 쥔 것을 놓기만 한다.
        if (world.ScriptObjects() != nullptr) {
            world.DestroyScriptObject(made.object.Handle());
        }
    }
}

} // namespace rocks::detail
