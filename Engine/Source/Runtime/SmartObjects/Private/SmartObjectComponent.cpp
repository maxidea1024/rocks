#include "SmartObjectTemplateLoad.h"
#include "SmartObjectsLog.h"

#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Meta/GeneratedType.h>
#include <Platform/Atomics.h>
#include <SmartObjects/SmartObjectActorUser.generated.h>
#include <SmartObjects/SmartObjectActorUser.h>
#include <SmartObjects/SmartObjectComponent.generated.h>
#include <SmartObjects/SmartObjectComponent.h>
#include <SmartObjects/SmartObjectDefinition.generated.h>
#include <SmartObjects/SmartObjectDefinition.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// Actor를 Smart Object로 만드는 컴포넌트다(Docs/Design/SmartObject 4.9절).
namespace rocks {

SmartObjectComponent::SmartObjectComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), onSmartObjectEvent(allocator), definitionAsset_(allocator),
      definitionParameters_(allocator) {
}

SmartObjectComponent::~SmartObjectComponent() noexcept = default;

SmartObjectSubsystem* SmartObjectComponent::Subsystem() const noexcept {
    return HasWorld() ? GetWorld().GetSubsystem<SmartObjectSubsystem>() : nullptr;
}

// --- 정의 ---

bool SmartObjectComponent::CanChangeDefinition() const noexcept {
    if (!object_.IsSet()) {
        return true;
    }

    Log::Warning(LogSmartObjects,
                 "The smart object settings of actor {Owner} can't change while it is registered",
                 GetWorld().GetEntityId(GetOwner()));
    return false;
}

Result<void> SmartObjectComponent::SetDefinitionAsset(
    const SoftObjectRef<SmartObjectDefinition>& asset) noexcept {
    if (!CanChangeDefinition()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // Apply가 definitionEdited_를 켰으면 값은 바뀌었다. 다시 로드는 미루지 않고 여기서 한다.
    const bool pending = definitionEdited_;
    definitionEdited_ = false;
    HoldEditEffect(EditEffect::Rebuild);
    auto assigned = AssignDefinitionAsset(asset);
    ReleaseEditEffect(EditEffect::Rebuild);

    if (!assigned) {
        if (!definitionEdited_) {
            definitionEdited_ = pending;
            return assigned;
        }

        WarnFieldNotify(assigned.Error());
    }

    ReloadDefinition();
    return Result<void>::Success();
}

Result<void> SmartObjectComponent::SetDefinitionParameters(
    const SmartObjectDefinitionParameters& parameters) noexcept {
    if (!CanChangeDefinition()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    parametersAssigned_ = false;
    HoldEditEffect(EditEffect::Rebuild);
    auto assigned = AssignDefinitionParameters(parameters);
    ReleaseEditEffect(EditEffect::Rebuild);

    if (!assigned) {
        if (!parametersAssigned_) {
            return assigned;
        }

        WarnFieldNotify(assigned.Error());
    }

    // 코드가 둔 정의에는 매개변수가 없다.
    if (!definitionAsset_.IsNull()) {
        ReloadDefinition();
    }

    return Result<void>::Success();
}

Result<void> SmartObjectComponent::SetCanBePartOfCollection(bool collected) noexcept {
    if (!CanChangeDefinition()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    ChangeField(&SmartObjectComponent::AssignCanBePartOfCollection, collected);
    return Result<void>::Success();
}

Result<void>
SmartObjectComponent::SetDefinition(SharedPtr<const SmartObjectTemplate> definition) noexcept {
    if (auto cleared = SetDefinitionAsset(
            SoftObjectRef<SmartObjectDefinition>(definitionAsset_.objectPath.GetAllocator()));
        !cleared) {
        return cleared;
    }

    // 비우는 통지를 들은 쪽이 에셋을 골랐다. 나중에 쓴 필드를 따른다.
    if (!definitionAsset_.IsNull()) {
        return Result<void>::Success();
    }

    definition_ = Move(definition);
    if (active_) {
        RegisterSmartObject();
    }

    return Result<void>::Success();
}

void SmartObjectComponent::OnDefinitionAssigned() noexcept {
    definitionEdited_ = true;
    DeferEditEffect(EditEffect::Rebuild);
}

void SmartObjectComponent::OnParametersAssigned() noexcept {
    parametersAssigned_ = true;
    if (!definitionAsset_.IsNull()) {
        OnDefinitionAssigned();
    } else {
        // 할 일이 없다. 통지 안에서 정의를 고르는 편집이 이 붙듦을 가져가지 않게 푼다.
        ReleaseEditEffect(EditEffect::Rebuild);
    }
}

void SmartObjectComponent::ReloadDefinition() noexcept {
    definitionEdited_ = false;
    // 시작을 기다리는 등록도 푼다.
    if (SmartObjectSubsystem* const objects = Subsystem()) {
        (void)objects->Unregister(*this);
    }

    ReleaseDefinition();
    definition_ = SharedPtr<const SmartObjectTemplate>();
    nextDefinition_ = SharedPtr<const SmartObjectTemplate>();
    if (active_) {
        RequestDefinition();
    }
}

void SmartObjectComponent::ApplyEditEffects(uint16 effects) noexcept {
    SceneComponent::ApplyEditEffects(effects);
    // 등록한 동안 undo로 바뀐 값은 다음 등록부터 쓴다.
    if ((effects & EditEffectBit(EditEffect::Rebuild)) != 0 && definitionEdited_ &&
        CanChangeDefinition()) {
        ReloadDefinition();
    }
}

#if ROCKS_WITH_EDITOR_DATA
bool SmartObjectComponent::CanEditField(const EditQuery& query) const noexcept {
    using Type = GeneratedType<SmartObjectComponent>;
    if (object_.IsSet() &&
        (query.memberField == Type::NotifyId<&SmartObjectComponent::definitionAsset_>() ||
         query.memberField == Type::NotifyId<&SmartObjectComponent::definitionParameters_>() ||
         query.memberField == Type::NotifyId<&SmartObjectComponent::canBePartOfCollection_>())) {
        return false;
    }

    return SceneComponent::CanEditField(query);
}
#endif

// --- 로드 ---

bool SmartObjectComponent::IsLoadPending() const noexcept {
    if (!HasWorld() || !active_) {
        return false;
    }

    const auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr && loader->IsPending(Handle(), ComponentSmartObjectAssetSlot);
}

void SmartObjectComponent::RequestDefinition() noexcept {
    // 정의를 쓸 subsystem이 없는 World다(미리보기).
    if (definitionAsset_.IsNull() || Subsystem() == nullptr) {
        return;
    }

    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(EngineRuntime 33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogSmartObjects,
                         "Smart object definition {Asset} is not loaded: the world has no "
                         "ComponentAssetLoader bound to an AssetManager",
                         definitionAsset_.asset);
        }

        return;
    }

    if (definitionAsset_.objectPath.ByteCount() != 0) {
        Log::Warning(LogSmartObjects,
                     "Smart object definition {Asset} is not loaded: sub-object paths are not "
                     "supported",
                     definitionAsset_.asset);
        return;
    }

    auto requested =
        loader->Request(Handle(), ComponentSmartObjectAssetSlot, definitionAsset_.asset,
                        GeneratedType<SmartObjectDefinition>::Id(), &OnDefinitionReady);
    if (!requested) {
        Log::Warning(LogSmartObjects,
                     "Smart object definition {Asset} could not be requested: {Error}",
                     definitionAsset_.asset, ErrorCodeName(requested.Error()));
    }
}

void SmartObjectComponent::ReleaseDefinition() noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), ComponentSmartObjectAssetSlot);
    }
}

void SmartObjectComponent::OnDefinitionReady(const ComponentAssetReady& ready) noexcept {
    ErrorCode error = ready.error;
    SharedPtr<const SmartObjectTemplate> definition;
    const auto* objects = ready.world->GetSubsystem<SmartObjectSubsystem>();
    // World를 빌린 동안에는 에셋 Registry에 닿지 못하므로 바꿀 값을 먼저 꺼낸다.
    SmartObjectDefinitionParameters changes(*ready.allocator);
    if (error == ErrorCode::None) {
        bool found = false;
        auto copied = ready.world->With<SmartObjectComponent>(
            ready.component, [&](SmartObjectComponent& component) noexcept {
                found = true;
                return changes.TryAssign(component.definitionParameters_, *ready.allocator);
            });
        if (!found) {
            return;
        }

        error = copied ? ErrorCode::None : copied.Error();
    }

    if (error == ErrorCode::None && objects != nullptr) {
        auto read = ReadSharedSmartObjectTemplate(ready, changes, objects->Dictionary());
        if (read) {
            definition = Move(read.Value());
        } else {
            error = read.Error();
        }
    }

    if (error != ErrorCode::None && ready.refreshed) {
        // 새 판을 읽지 못했다. 옛 정의를 그대로 쓴다.
        ready.loader->KeepCurrentVersion(ready, error);
        return;
    }

    if (error != ErrorCode::None) {
        Log::Warning(LogSmartObjects, "Smart object definition {Asset} failed to load: {Error}",
                     ready.asset, ErrorCodeName(error));
    }

    // 에셋 범위를 나와 World 범위에서 넣는다. 컴포넌트가 이미 없으면 With가 실패한다.
    (void)ready.world->With<SmartObjectComponent>(
        ready.component, [&](SmartObjectComponent& component) noexcept {
            if (ready.refreshed) {
                component.ApplyRefreshedDefinition(ready.asset, Move(definition));
            } else {
                component.ApplyLoadedDefinition(ready.asset, Move(definition));
            }
        });
}

void SmartObjectComponent::ApplyLoadedDefinition(
    const AssetId& asset, SharedPtr<const SmartObjectTemplate> definition) noexcept {
    // 늦게 끝난 옛 요청이 바뀐 에셋 자리에 들어가지 않게 대조한다(ERD64).
    if (definitionAsset_.asset != asset || object_.IsSet()) {
        return;
    }

    // 통지가 지금 값을 읽었으므로 미룬 다시 로드는 할 일이 없다.
    definitionEdited_ = false;
    definition_ = Move(definition);
    RegisterSmartObject();
}

void SmartObjectComponent::ApplyRefreshedDefinition(
    const AssetId& asset, SharedPtr<const SmartObjectTemplate> definition) noexcept {
    if (definitionAsset_.asset != asset || !definition) {
        return;
    }

    if (object_.IsSet()) {
        nextDefinition_ = Move(definition);
        return;
    }

    if (!definition_) {
        // 앞의 판을 읽지 못해 등록하지 않았다.
        ApplyLoadedDefinition(asset, Move(definition));
        return;
    }

    // 시작을 기다리거나 게임이 등록을 풀었다. 다음 등록이 쓴다. 등록한 동안 받은 앞의 판은 버린다.
    definitionEdited_ = false;
    definition_ = Move(definition);
    nextDefinition_ = SharedPtr<const SmartObjectTemplate>();
}

void SmartObjectComponent::UseNextDefinition() noexcept {
    if (nextDefinition_) {
        definition_ = Move(nextDefinition_);
        nextDefinition_ = SharedPtr<const SmartObjectTemplate>();
    }
}

void SmartObjectComponent::UseEditedDefinition() noexcept {
    if (definitionEdited_) {
        ReloadDefinition();
        return;
    }

    UseNextDefinition();
}

// --- 등록 ---

Transform SmartObjectComponent::SmartObjectTransform() const noexcept {
    // UE FTransform과 같이 성분별로 읽는다.
    return Transform(WorldQuaternion(), WorldLocation(), WorldScale3D());
}

void SmartObjectComponent::RegisterSmartObject() noexcept {
    SmartObjectSubsystem* const objects = Subsystem();
    if (!definition_ || objects == nullptr) {
        return;
    }

    const auto registered = objects->Register(*this);
    // CVar로 끈 World와 끝나는 World에서는 등록하지 않는 것이 맞다.
    if (!registered && registered.Error() != ErrorCode::NotReady &&
        registered.Error() != ErrorCode::ShuttingDown) {
        Log::Warning(LogSmartObjects,
                     "The smart object of actor {Owner} is not registered: {Error}",
                     GetWorld().GetEntityId(GetOwner()), ErrorCodeName(registered.Error()));
    }
}

Result<void> SmartObjectComponent::OnRegister() noexcept {
    if (auto registered = SceneComponent::OnRegister(); !registered) {
        return registered;
    }

    active_ = true;
    if (definitionEdited_) {
        // 앞서 등록한 동안 undo로 바뀐 에셋이다. 지금 것을 바로 로드한다.
        definitionEdited_ = false;
        definition_ = SharedPtr<const SmartObjectTemplate>();
    }

    RequestDefinition();
    RegisterSmartObject();
    return Result<void>::Success();
}

void SmartObjectComponent::OnUnregister() noexcept {
    // 편집 World의 컴포넌트는 깨어나지 않아 OnDestroy가 오지 않는다.
    if (GetWorld().Kind() == WorldKind::Editor && GetWorld().IsPendingDestroy(Handle()) &&
        GetEndReason() == EndPlayReason::Destroyed) {
        DestroySmartObject();
    }

    // 아래 event를 받은 쪽이 다시 등록하지 못하게 먼저 내린다.
    active_ = false;
    if (SmartObjectSubsystem* const objects = Subsystem()) {
        (void)objects->Unregister(*this);
    }

    ReleaseDefinition();
    nextDefinition_ = SharedPtr<const SmartObjectTemplate>();
    if (!definitionAsset_.IsNull()) {
        // 다시 등록하면 다시 로드한다.
        definition_ = SharedPtr<const SmartObjectTemplate>();
    }

    SceneComponent::OnUnregister();
}

void SmartObjectComponent::OnDestroy(EndPlayReason reason) noexcept {
    // 레벨을 내리는 것은 OnUnregister가 푼다. 파괴한 것은 모음에 든 객체라도 없앤다(4.9절).
    if (reason == EndPlayReason::Destroyed) {
        DestroySmartObject();
    }

    SceneComponent::OnDestroy(reason);
}

void SmartObjectComponent::DestroySmartObject() noexcept {
    // 아래 event를 받은 쪽이 다시 등록하지 못하게 먼저 내린다.
    active_ = false;
    SmartObjectSubsystem* const objects = Subsystem();
    if (objects == nullptr) {
        return;
    }

    // 정의를 기다리다 파괴되면 아직 묶이지 않았다.
    const auto destroyed =
        object_.IsSet() ? objects->Destroy(object_) : objects->DestroyUnbound(*this);
    if (!destroyed && destroyed.Error() != ErrorCode::StaleHandle) {
        Log::Error(LogSmartObjects,
                   "The smart object of the destroyed actor {Owner} remains: {Error}",
                   GetWorld().GetEntityId(GetOwner()), ErrorCodeName(destroyed.Error()));
    }
}

void SmartObjectComponent::OnTransformUpdated() noexcept {
    SceneComponent::OnTransformUpdated();
    if (object_.IsSet()) {
        Subsystem()->MarkMoved(*this);
    }
}

// --- 켜기와 event ---

bool SmartObjectComponent::SetSmartObjectEnabled(bool enabled) noexcept {
    SmartObjectSubsystem* const objects = Subsystem();
    return objects != nullptr && objects->SetEnabled(object_, enabled).IsOk();
}

bool SmartObjectComponent::SetSmartObjectEnabledForReason(tags::Tag reason, bool enabled) noexcept {
    SmartObjectSubsystem* const objects = Subsystem();
    return objects != nullptr && objects->SetEnabledForReason(object_, reason, enabled).IsOk();
}

bool SmartObjectComponent::IsSmartObjectEnabled() const noexcept {
    const SmartObjectSubsystem* const objects = Subsystem();
    return objects != nullptr && objects->IsEnabled(object_);
}

void SmartObjectComponent::DeliverEvent(const SmartObjectEvent& event) noexcept {
    WeakObjectRef<Actor> interactor;
    if (event.payload != nullptr) {
        if (const auto* const user = event.payload->GetAs<SmartObjectActorUser>()) {
            interactor = user->userActor;
        }
    }

    World& world = GetWorld();
    onSmartObjectEvent.Broadcast({world.Objects(), world.Access(), Handle()}, event, interactor);
}

} // namespace rocks
