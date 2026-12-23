#include "BakeLightingWorld.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::commandlet_host {

namespace BakeLightingWorld_cpp {

namespace {

constexpr LogCategory LogBakeLighting{"BakeLighting"};
constexpr ContextId WorldContext{0x42414b454c49544eull, 1};

} // namespace

} // namespace BakeLightingWorld_cpp

BakeLightingWorld::BakeLightingWorld(Allocator& allocator) noexcept
    : allocator_(allocator), archetypes_(allocator) {
}

BakeLightingWorld::~BakeLightingWorld() {
    using namespace BakeLightingWorld_cpp;
    placements_.Reset();
    prefabs_.Reset();
    if (world_.Get() != nullptr) {
        if (auto closed = world_->Shutdown(); !closed.IsOk()) {
            Log::Warning(LogBakeLighting, "The bake World could not be shut down cleanly");
        }
    }
}

Result<void> BakeLightingWorld::Open(EditSession& session, config::ConfigContext* settings,
                                     TypeId worldSettingsType) noexcept {
    packages_ = &session.service->Packages();
    TypeRegistry& types = session.types.Types();
    WorldDesc desc;
    desc.name = "BakeLighting";
    desc.kind = WorldKind::Editor;
    desc.context = BakeLightingWorld_cpp::WorldContext;
    desc.objects.names = &session.types.Names();
    desc.settings = settings;
    desc.worldSettingsType = worldSettingsType;
    auto made = UniquePtr<World>::TryMake(allocator_, allocator_, types, desc);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto initialized = made.Value()->Initialize(); !initialized) {
        return initialized;
    }

    world_ = Move(made.Value());
    PrefabWorldDesc prefabs;
    prefabs.world = world_.Get();
    prefabs.cache = &archetypes_;
    prefabs.configuration = ClassDefaultsConfiguration::Editor;
    auto prefabWorld = PrefabWorld::Create(allocator_, prefabs);
    if (!prefabWorld) {
        return Result<void>::Failure(prefabWorld.Error());
    }

    prefabs_ = Move(prefabWorld.Value());
    archetypeSource_ = {packages_, &archetypes_, &types, &allocator_};
    auto placements = PrefabLevelPlacements::Create(
        allocator_, *prefabs_, MakePrefabPlacementArchetypes(archetypeSource_));
    if (!placements) {
        return Result<void>::Failure(placements.Error());
    }

    placements_ = Move(placements.Value());
    return Result<void>::Success();
}

Result<LevelOpenResult> BakeLightingWorld::OpenLevel(AssetId level, bool isMain,
                                                     AssetDiagnostic& diagnostic) noexcept {
    auto opened = rocks::OpenLevel(allocator_, *packages_, *world_, level, &diagnostic, isMain);
    if (!opened || world_->IsSettled()) {
        return opened;
    }

    auto settled = world_->Settle();
    return settled ? Move(opened) : Result<LevelOpenResult>::Failure(settled.Error());
}

} // namespace rocks::commandlet_host
