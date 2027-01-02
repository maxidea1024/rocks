#include <EnginePlume/Script/PlumeCollectionSystem.h>

#include "../EnginePlumeLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EnginePlume/PlumeCollectionSubsystem.h>
#include <World/World.h>

namespace rocks {

namespace {

// 참조 검사와 subsystem 찾기다. 안 되면 Warning 뒤 null이다.
PlumeCollectionSubsystem* Usable(const PlumeCollectionSystem& system, AssetId asset,
                                 StringView objectPath, StringView function) noexcept {
    if (asset.IsNull()) {
        Log::Warning(LogEnginePlume, "Sparks '{Function}' got an empty asset reference", function);
        return nullptr;
    }

    if (!objectPath.IsEmpty()) {
        Log::Warning(LogEnginePlume,
                     "Sparks '{Function}' takes the asset itself; {Asset} names object {Path}",
                     function, asset, objectPath);
        return nullptr;
    }

    World* const world = system.BoundWorld();
    PlumeCollectionSubsystem* const collections =
        world != nullptr ? world->GetSubsystem<PlumeCollectionSubsystem>() : nullptr;
    if (collections == nullptr) {
        Log::Warning(LogEnginePlume,
                     "Sparks '{Function}': the World has no PlumeCollections "
                     "subsystem",
                     function);
        return nullptr;
    }

    // 실리지 않은 자산은 스크립트 쪽 실수라 Warning 뒤 null이다(12.12.9절 — C++ 경로는 Error).
    const ComponentAssetLoader* loader = world->GetSubsystem<ComponentAssetLoader>();
    AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    if (manager == nullptr || !manager->FindLoadedObject(asset, StringView())) {
        Log::Warning(LogEnginePlume,
                     "Sparks '{Function}': asset {Asset} is not loaded in the World", function,
                     asset);
        return nullptr;
    }

    return collections;
}

} // namespace

PlumeCollectionSystem::PlumeCollectionSystem(Allocator& allocator) noexcept
    : ScriptWorldSystem(allocator) {
}

PlumeCollectionSystem::~PlumeCollectionSystem() noexcept = default;

WeakObjectRef<PlumeCollectionValues> PlumeCollectionSystem::Values(
    const SoftObjectRef<PlumeParameterCollection>& collection) const noexcept {
    constexpr StringView Function = "PlumeCollectionSystem.Values";
    PlumeCollectionSubsystem* const collections =
        Usable(*this, collection.asset, collection.objectPath.View(), Function);
    if (collections == nullptr) {
        return WeakObjectRef<PlumeCollectionValues>();
    }

    // 실리지 않음·잘못된 컬렉션은 subsystem이 Error 로그를 낸다.
    auto values = collections->WorldValues(collection.asset);
    return values ? values.Value() : WeakObjectRef<PlumeCollectionValues>();
}

WeakObjectRef<PlumeCollectionValues> PlumeCollectionSystem::InstanceValues(
    const SoftObjectRef<PlumeParameterCollectionInstance>& instance) const noexcept {
    constexpr StringView Function = "PlumeCollectionSystem.InstanceValues";
    PlumeCollectionSubsystem* const collections =
        Usable(*this, instance.asset, instance.objectPath.View(), Function);
    if (collections == nullptr) {
        return WeakObjectRef<PlumeCollectionValues>();
    }

    auto values = collections->InstanceValues(instance.asset);
    return values ? values.Value() : WeakObjectRef<PlumeCollectionValues>();
}

} // namespace rocks
