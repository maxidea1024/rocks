#include "SmartObjectDrawSource.h"
#include "SmartObjectTemplateLoad.h"
#include "SmartObjectsLog.h"

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <SmartObjects/SmartObjectCollectionComponent.generated.h>
#include <SmartObjects/SmartObjectCollectionComponent.h>
#include <SmartObjects/SmartObjectDefinition.generated.h>
#include <SmartObjects/SmartObjectDefinition.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <World/World.h>

// 모음의 목록을 로드해 등록하는 컴포넌트다(Docs/Design/SmartObject 7.4절). 목록을 모으는 쪽은
// SmartObjectCollectionGather.cpp에 있다.
namespace rocks {

SmartObjectCollectionComponent::SmartObjectCollectionComponent(Allocator& allocator) noexcept
    : Component(allocator), entries_(allocator), definitions_(allocator), waiting_(allocator) {
}

SmartObjectCollectionComponent::~SmartObjectCollectionComponent() noexcept = default;

SmartObjectSubsystem* SmartObjectCollectionComponent::Subsystem() const noexcept {
    return HasWorld() ? GetWorld().GetSubsystem<SmartObjectSubsystem>() : nullptr;
}

Result<void> SmartObjectCollectionComponent::OnRegister() noexcept {
    if (auto registered = Component::OnRegister(); !registered) {
        return registered;
    }

    if (GetWorld().Kind() == WorldKind::Editor) {
        auto attached = detail::SmartObjectDrawSource::Attach(
            GetWorld(), Handle(), &SmartObjectCollectionComponent::DrawArrows,
            GetWorld().Objects().ObjectAllocator());
        if (!attached) {
            return Result<void>::Failure(attached.Error());
        }

        drawSource_ = Move(attached.Value());
    }

    if (Subsystem() == nullptr) {
        return Result<void>::Success();
    }

    active_ = true;
    auto loading = LoadEntries();
    if (!loading) {
        active_ = false;
    }

    return loading;
}

void SmartObjectCollectionComponent::OnUnregister() noexcept {
    // 아래 event를 받은 쪽이 다시 등록하지 못하게 먼저 내린다.
    active_ = false;
    ReleaseEntries();
    drawSource_.Reset();
    Component::OnUnregister();
}

Result<void> SmartObjectCollectionComponent::LoadEntries() noexcept {
    if (auto sized = definitions_.TryResize(entries_.Size()); !sized) {
        return sized;
    }

    RequestDefinitions();
    if (!IsLoadPending()) {
        RegisterCollection();
    }

    return Result<void>::Success();
}

void SmartObjectCollectionComponent::ReleaseEntries() noexcept {
    if (SmartObjectSubsystem* const objects = Subsystem()) {
        (void)objects->Unregister(*this);
    }

    if (HasWorld()) {
        if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
            loader->ReleaseAll(Handle());
        }
    }

    waiting_.Clear();
    definitions_.Clear();
}

void SmartObjectCollectionComponent::RequestDefinitions() noexcept {
    if (entries_.IsEmpty()) {
        return;
    }

    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        Log::Warning(LogSmartObjects,
                     "The smart object collection of actor {Owner} is not loaded: the world has no "
                     "ComponentAssetLoader bound to an AssetManager",
                     GetWorld().GetEntityId(GetOwner()));
        return;
    }

    HashSet<Guid> requested(GetWorld().Objects().ObjectAllocator());
    for (usize index = 0; index < entries_.Size(); ++index) {
        const AssetId asset = entries_[index].definitionAsset.asset;
        const auto added = requested.Add(asset.value);
        if (added && added.Value() == InsertOutcome::AlreadyPresent) {
            continue;
        }

        const auto listed = waiting_.Add(asset.value);
        ErrorCode error = added ? ErrorCode::None : added.Error();
        if (error == ErrorCode::None && !listed) {
            error = listed.Error();
        }

        if (error == ErrorCode::None) {
            auto sent =
                loader->Request(Handle(), static_cast<uint32>(index), asset,
                                GeneratedType<SmartObjectDefinition>::Id(), &OnDefinitionReady);
            if (sent) {
                continue;
            }

            error = sent.Error();
        }

        (void)waiting_.Erase(asset.value);
        Log::Warning(LogSmartObjects,
                     "Smart object definition {Asset} of a collection could not be requested: "
                     "{Error}",
                     asset, ErrorCodeName(error));
    }
}

void SmartObjectCollectionComponent::OnDefinitionReady(const ComponentAssetReady& ready) noexcept {
    // World를 빌린 동안에는 에셋 Registry에 닿지 못하므로 바꿀 값을 먼저 꺼낸다.
    struct Wanted {
        explicit Wanted(Allocator& allocator) noexcept : changes(allocator) {
        }

        usize entry = 0;
        SmartObjectDefinitionParameters changes;
        SharedPtr<const SmartObjectTemplate> definition;
    };

    Array<Wanted> wanted(*ready.allocator);
    bool found = false;
    auto copied = ready.world->With<SmartObjectCollectionComponent>(
        ready.component, [&](SmartObjectCollectionComponent& owner) noexcept -> Result<void> {
            found = ready.refreshed || owner.waiting_.Contains(ready.asset.value);
            if (!found) {
                return Result<void>::Success();
            }

            for (usize index = 0; index < owner.entries_.Size(); ++index) {
                const SmartObjectCollectionEntry& entry = owner.entries_[index];
                if (entry.definitionAsset.asset != ready.asset) {
                    continue;
                }

                Wanted item(*ready.allocator);
                item.entry = index;
                if (auto assigned =
                        item.changes.TryAssign(entry.definitionParameters, *ready.allocator);
                    !assigned) {
                    return assigned;
                }

                if (auto pushed = wanted.TryPushBack(Move(item)); !pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        });
    if (!found) {
        return;
    }

    ErrorCode error = ready.error;
    if (error == ErrorCode::None && !copied) {
        error = copied.Error();
    }

    const auto* objects = ready.world->GetSubsystem<SmartObjectSubsystem>();
    if (error == ErrorCode::None && objects != nullptr) {
        for (Wanted& item : wanted) {
            auto read = ReadSharedSmartObjectTemplate(ready, item.changes, objects->Dictionary());
            if (read) {
                item.definition = Move(read.Value());
            } else {
                error = read.Error();
            }
        }
    }

    if (error != ErrorCode::None && ready.refreshed) {
        // 새 판을 읽지 못했다. 옛 정의를 그대로 쓴다.
        ready.loader->KeepCurrentVersion(ready, error);
        return;
    }

    if (error != ErrorCode::None) {
        Log::Warning(LogSmartObjects,
                     "Smart object definition {Asset} of a collection failed to load: {Error}",
                     ready.asset, ErrorCodeName(error));
    }

    (void)ready.world->With<SmartObjectCollectionComponent>(
        ready.component, [&](SmartObjectCollectionComponent& owner) noexcept {
            for (Wanted& item : wanted) {
                if (item.entry < owner.definitions_.Size()) {
                    owner.definitions_[item.entry] = Move(item.definition);
                }
            }

            // 이미 등록한 객체는 옛 정의로 남고, 다음 등록이 새 정의로 만든다.
            if (!ready.refreshed) {
                owner.FinishLoad(ready.asset);
            }
        });
}

void SmartObjectCollectionComponent::FinishLoad(const AssetId& asset) noexcept {
    if (waiting_.Erase(asset.value) && waiting_.IsEmpty() && active_) {
        RegisterCollection();
    }
}

void SmartObjectCollectionComponent::RegisterCollection() noexcept {
    SmartObjectSubsystem* const objects = Subsystem();
    if (objects == nullptr) {
        return;
    }

    const auto registered = objects->Register(*this);
    // CVar로 끈 World와 끝나는 World에서는 등록하지 않는 것이 맞다.
    if (!registered && registered.Error() != ErrorCode::NotReady &&
        registered.Error() != ErrorCode::ShuttingDown) {
        Log::Warning(LogSmartObjects,
                     "The smart object collection of actor {Owner} is not registered: {Error}",
                     GetWorld().GetEntityId(GetOwner()), ErrorCodeName(registered.Error()));
    }
}

} // namespace rocks
