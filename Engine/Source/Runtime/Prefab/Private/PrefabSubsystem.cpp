#include <Core/Diagnostics/Log.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <Prefab/PrefabSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PrefabSubsystem)

// 게임 World의 prefab 상태다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e3).
namespace rocks {

namespace prefab_subsystem {

constexpr LogCategory LogPrefabSubsystem{"Prefab"};

// Game World만 만든다(편집 World는 편집기가 묶고 Tryout은 PF5g다).
bool WantsPrefabs(const void* owner) noexcept {
    return static_cast<const World*>(owner)->Kind() == WorldKind::Game;
}

} // namespace prefab_subsystem

PrefabSubsystem::PrefabSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), cache_(allocator) {
}

PrefabSubsystem::~PrefabSubsystem() {
    Detach();
}

WorldSubsystemType PrefabSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<PrefabSubsystem>();
    type.name = "Prefab";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<PrefabSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &prefab_subsystem::WantsPrefabs;
    return type;
}

Result<void> PrefabSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    if (auto* assets = GetEngineSubsystem<EngineAssetsSubsystem>(world)) {
        return BindManager(assets->Manager());
    }

    return Result<void>::Success();
}

void PrefabSubsystem::Deinitialize(World& world) noexcept {
    (void)world;
    closed_ = true;
    Detach();
}

Result<void> PrefabSubsystem::BindManager(AssetManager& manager) noexcept {
    if (closed_ || world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (manager_ != nullptr) {
        return manager_ == &manager ? Result<void>::Success()
                                    : Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto attached = cache_.AttachDiscardObserver(manager); !attached) {
        return attached;
    }

    PrefabWorldDesc desc;
    desc.world = world_;
    desc.cache = &cache_;
    desc.assets = &manager;
    desc.configuration = ClassDefaultsConfiguration::Cooked;
    auto prefabs = PrefabWorld::Create(allocator_, desc);
    if (!prefabs) {
        Log::Error(prefab_subsystem::LogPrefabSubsystem,
                   "Prefab subsystem could not create the prefab world ({Error})",
                   ErrorCodeName(prefabs.Error()));
        cache_.DetachDiscardObserver();
        return Result<void>::Failure(prefabs.Error());
    }

    auto placements = PrefabLevelPlacements::Create(allocator_, *prefabs.Value(),
                                                    MakeResidentPrefabArchetypes(*prefabs.Value()));
    if (!placements) {
        Log::Error(prefab_subsystem::LogPrefabSubsystem,
                   "Prefab subsystem could not bind level placements ({Error})",
                   ErrorCodeName(placements.Error()));
        prefabs.Value().Reset();
        cache_.DetachDiscardObserver();
        return Result<void>::Failure(placements.Error());
    }

    prefabs_ = Move(prefabs.Value());
    placements_ = Move(placements.Value());
    manager_ = &manager;
    return Result<void>::Success();
}

void PrefabSubsystem::Detach() noexcept {
    placements_.Reset();
    prefabs_.Reset();
    cache_.Clear();
    cache_.DetachDiscardObserver();
    manager_ = nullptr;
}

} // namespace rocks
