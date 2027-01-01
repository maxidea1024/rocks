#include <Core/Diagnostics/Log.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <Prefab/PrefabSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PrefabSubsystem)

// World의 prefab 상태다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e3).
namespace rocks {

namespace prefab_subsystem {

constexpr LogCategory LogPrefabSubsystem{"Prefab"};

// Tryout World는 아직 만들지 않는다.
bool WantsPrefabs(const void* owner) noexcept {
    const WorldKind kind = static_cast<const World*>(owner)->Kind();
    return kind == WorldKind::Game || kind == WorldKind::Editor;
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
    // 편집기의 AssetManager에는 쿠킹한 prefab이 있고, 편집 World는 편집 중인 prefab을 펼친다.
    if (world.Kind() == WorldKind::Editor) {
        return Result<void>::Success();
    }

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

    if (prefabs_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto attached = cache_.AttachDiscardObserver(manager); !attached) {
        return attached;
    }

    PrefabWorldDesc desc;
    desc.world = world_;
    desc.cache = &cache_;
    desc.assets = &manager;
    desc.configuration = ClassDefaultsConfiguration::Cooked;
    if (auto made = Attach(desc, nullptr); !made) {
        cache_.DetachDiscardObserver();
        return made;
    }

    manager_ = &manager;
    return Result<void>::Success();
}

Result<void> PrefabSubsystem::UseSupply(UniquePtr<PrefabPlacementSupply> supply) noexcept {
    if (closed_ || world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (supply == nullptr ||
        (prefabs_ != nullptr && supply->Configuration() != prefabs_->Configuration())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = world_->Objects();
    if (auto bound = supply->Bind(cache_, registry.Types(), registry.Names()); !bound) {
        return bound;
    }

    const PrefabPlacementArchetypes archetypes = supply->Archetypes();
    if (prefabs_ != nullptr) {
        if (auto replaced = placements_->ReplaceArchetypes(archetypes); !replaced) {
            return replaced;
        }
    } else {
        PrefabWorldDesc desc;
        desc.world = world_;
        desc.cache = &cache_;
        desc.configuration = supply->Configuration();
        if (auto made = Attach(desc, &archetypes); !made) {
            return made;
        }
    }

    supply_ = Move(supply);
    return Result<void>::Success();
}

Result<void> PrefabSubsystem::Attach(const PrefabWorldDesc& desc,
                                     const PrefabPlacementArchetypes* archetypes) noexcept {
    auto prefabs = PrefabWorld::Create(allocator_, desc);
    if (!prefabs) {
        Log::Error(prefab_subsystem::LogPrefabSubsystem,
                   "Prefab subsystem could not create the prefab world ({Error})",
                   ErrorCodeName(prefabs.Error()));
        return Result<void>::Failure(prefabs.Error());
    }

    auto placements = PrefabLevelPlacements::Create(
        allocator_, *prefabs.Value(),
        archetypes != nullptr ? *archetypes : MakeResidentPrefabArchetypes(*prefabs.Value()));
    if (!placements) {
        Log::Error(prefab_subsystem::LogPrefabSubsystem,
                   "Prefab subsystem could not bind level placements ({Error})",
                   ErrorCodeName(placements.Error()));
        return Result<void>::Failure(placements.Error());
    }

    prefabs_ = Move(prefabs.Value());
    placements_ = Move(placements.Value());
    return Result<void>::Success();
}

void PrefabSubsystem::Detach() noexcept {
    placements_.Reset();
    supply_.Reset();
    prefabs_.Reset();
    cache_.Clear();
    cache_.DetachDiscardObserver();
    manager_ = nullptr;
}

} // namespace rocks
