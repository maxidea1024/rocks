#include <Core/Diagnostics/Log.h>
#include <PrefabEditor/EditorLevelWorld.h>

namespace rocks {

namespace {

constexpr LogCategory LogEditorLevelWorld{"Prefab"};

} // namespace

EditorLevelWorld::EditorLevelWorld(Allocator& allocator) noexcept
    : allocator_(allocator), archetypes_(allocator) {
}

EditorLevelWorld::~EditorLevelWorld() {
    placements_.Reset();
    prefabs_.Reset();
    if (world_.Get() != nullptr) {
        if (auto closed = world_->Shutdown(); !closed.IsOk()) {
            Log::Warning(LogEditorLevelWorld, "World {World} could not be shut down cleanly",
                         world_->Name());
        }
    }
}

Result<void> EditorLevelWorld::Open(const EditorLevelWorldDesc& desc) noexcept {
    if (desc.packages == nullptr || desc.types == nullptr || desc.names == nullptr ||
        world_.Get() != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    packages_ = desc.packages;
    WorldDesc world;
    world.name = desc.name;
    world.kind = WorldKind::Editor;
    world.context = desc.context;
    world.objects.names = desc.names;
    world.settings = desc.settings;
    world.worldSettingsType = desc.worldSettingsType;
    auto made = UniquePtr<World>::TryMake(allocator_, allocator_, *desc.types, world);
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
    archetypeSource_ = {packages_, &archetypes_, desc.types, &allocator_};
    auto placements = PrefabLevelPlacements::Create(
        allocator_, *prefabs_, MakePrefabPlacementArchetypes(archetypeSource_));
    if (!placements) {
        return Result<void>::Failure(placements.Error());
    }

    placements_ = Move(placements.Value());
    return Result<void>::Success();
}

Result<LevelOpenResult> EditorLevelWorld::OpenLevel(AssetId level, bool isMain,
                                                    AssetDiagnostic* failure) noexcept {
    return Settled(rocks::OpenLevel(allocator_, *packages_, *world_, level, failure, isMain));
}

Result<LevelOpenResult> EditorLevelWorld::OpenLevelInstance(AssetId level,
                                                            const LevelInstanceOpen& instance,
                                                            AssetDiagnostic* failure) noexcept {
    return Settled(
        rocks::OpenLevelInstance(allocator_, *packages_, *world_, level, instance, failure));
}

Result<LevelOpenResult> EditorLevelWorld::OpenLevelDetached(AssetId level,
                                                            AssetDiagnostic* failure) noexcept {
    return Settled(rocks::OpenLevelDetached(allocator_, *packages_, *world_, level, failure));
}

Result<LevelOpenResult> EditorLevelWorld::Settled(Result<LevelOpenResult> opened) noexcept {
    if (!opened || world_->IsSettled()) {
        return opened;
    }

    auto settled = world_->Settle();
    return settled ? Move(opened) : Result<LevelOpenResult>::Failure(settled.Error());
}

} // namespace rocks
