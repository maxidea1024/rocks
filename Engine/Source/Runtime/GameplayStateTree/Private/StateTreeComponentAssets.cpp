#include "GameplayStateTreeLog.h"
#include "StateTreeTemplateLoad.h"

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <GameplayStateTree/StateTreeComponent.generated.h>
#include <GameplayStateTree/StateTreeComponent.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Atomics.h>
#include <StateTree/Execution/StateTreeLinkedOverride.h>
#include <StateTree/StateTree.generated.h>
#include <StateTree/StateTree.h>
#include <StateTree/StateTreeGlobalParameters.h>
#include <World/World.h>

// StateTree 컴포넌트가 에셋을 로드하는 몫이다(UE StateTreeRef·LinkedStateTreeOverrides — Docs/
// Design/StateTree 12.7절).
namespace rocks {

namespace {

// 대입은 원본의 할당기까지 옮기므로 컴포넌트의 할당기로 사본을 만든다.
Result<void> CopyReference(const StateTreeSoftReference& source,
                           StateTreeSoftReference& destination, Allocator& allocator) noexcept {
    if (auto copied = destination.asset.TryAssign(source.asset); !copied) {
        return copied;
    }

    auto parameters = source.parameters.TryClone(allocator);
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    destination.parameters = Move(parameters.Value());
    return destination.parameterOverrides.TryAppend(source.parameterOverrides);
}

Result<void> CopyOverride(tags::Tag stateTag, const StateTreeSoftReference& reference,
                          Array<StateTreeSoftReferenceOverride>& list) noexcept {
    StateTreeSoftReferenceOverride item(list.GetAllocator());
    item.stateTag = stateTag;
    if (auto copied = CopyReference(reference, item.reference, list.GetAllocator()); !copied) {
        return copied;
    }

    return list.TryPushBack(Move(item));
}

// root와 linked가 부르는 에셋이 모두 그 안에 있는지다. 없는 에셋의 상태는 고를 수 없다.
bool HasEveryLinkedTree(const StateTreeTemplate& root,
                        Span<const SharedPtr<const StateTreeTemplate>> linked) noexcept {
    const auto calls = [&](const StateTreeTemplate& caller) noexcept {
        for (const ObjectHandle asset : caller.LinkedAssets()) {
            bool found = root.Asset() == asset;
            for (usize index = 0; !found && index < linked.Size(); ++index) {
                found = linked[index]->Asset() == asset;
            }

            if (!found) {
                return false;
            }
        }

        return true;
    };

    if (!calls(root)) {
        return false;
    }

    for (const SharedPtr<const StateTreeTemplate>& item : linked) {
        if (!calls(*item)) {
            return false;
        }
    }

    return true;
}

uint32 OverrideSlot(usize index) noexcept {
    return ComponentStateTreeOverrideSlotFirst + static_cast<uint32>(index);
}

bool SameAsset(const SoftObjectRef<StateTree>& left,
               const SoftObjectRef<StateTree>& right) noexcept {
    return left.asset == right.asset && left.objectPath.View() == right.objectPath.View();
}

} // namespace

// --- 바꾸기 ---

Result<void>
StateTreeComponent::SetStateTreeReference(const StateTreeSoftReference& reference) noexcept {
    if (writingTree_ || !CanChangeTree()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto written = WriteStateTree(reference); !written) {
        return written;
    }

    // 통지를 들은 쪽이 다시 편집했어도 지금 필드를 읽으므로 그 편집까지 끝난다.
    treeEdited_ = false;
    ReloadTree();
    StartIfWaiting();
    return Result<void>::Success();
}

Result<void> StateTreeComponent::WriteStateTree(const StateTreeSoftReference& reference) noexcept {
    // 앞의 편집은 새 값이 대신한다. 통지 안에서 한 편집은 treeEdited_를 다시 켜고 flush나 다음
    // 시작이 다시 로드한다.
    const bool pending = treeEdited_;
    const bool reloadWaited = treeReloadWaits_;
    treeEdited_ = false;
    treeReloadWaits_ = false;
    treeWritten_ = false;
    writingTree_ = true;
    HoldEditEffect(EditEffect::Rebuild);
    Result<void> assigned = AssignStateTree(reference);
    ReleaseEditEffect(EditEffect::Rebuild);

    writingTree_ = false;
    if (!assigned) {
        if (!treeWritten_) {
            treeEdited_ = pending;
            treeReloadWaits_ = reloadWaited;
            return assigned;
        }

        WarnFieldNotify(assigned.Error());
    }

    // 부른 쪽이 tree를 바꾼다.
    return Result<void>::Success();
}

Result<void> StateTreeComponent::SetLinkedStateTreeOverrides(
    Span<const StateTreeSoftReferenceOverride> overrides) noexcept {
    Array<StateTreeSoftReferenceOverride> list(linkedTrees_.GetAllocator());
    for (const StateTreeSoftReferenceOverride& item : overrides) {
        if (auto copied = CopyOverride(item.stateTag, item.reference, list); !copied) {
            return copied;
        }
    }

    return ReplaceOverrides(list);
}

Result<void>
StateTreeComponent::AddLinkedStateTreeOverride(tags::Tag stateTag,
                                               const StateTreeSoftReference& reference) noexcept {
    Array<StateTreeSoftReferenceOverride> list(linkedTrees_.GetAllocator());
    bool replaced = false;
    for (const StateTreeSoftReferenceOverride& item : linkedStateTreeOverrides_) {
        const bool same = item.stateTag == stateTag && !replaced;
        replaced = replaced || same;
        if (auto copied = CopyOverride(item.stateTag, same ? reference : item.reference, list);
            !copied) {
            return copied;
        }
    }

    if (!replaced) {
        if (auto copied = CopyOverride(stateTag, reference, list); !copied) {
            return copied;
        }
    }

    return ReplaceOverrides(list);
}

Result<bool> StateTreeComponent::RemoveLinkedStateTreeOverride(tags::Tag stateTag) noexcept {
    Array<StateTreeSoftReferenceOverride> list(linkedTrees_.GetAllocator());
    bool removed = false;
    for (const StateTreeSoftReferenceOverride& item : linkedStateTreeOverrides_) {
        if (item.stateTag == stateTag && !removed) {
            removed = true;
            continue;
        }

        if (auto copied = CopyOverride(item.stateTag, item.reference, list); !copied) {
            return Result<bool>::Failure(copied.Error());
        }
    }

    if (removed) {
        if (auto replaced = ReplaceOverrides(list); !replaced) {
            return Result<bool>::Failure(replaced.Error());
        }
    }

    return Result<bool>::Success(removed);
}

Result<void> StateTreeComponent::ReplaceOverrides(
    const Array<StateTreeSoftReferenceOverride>& overrides) noexcept {
    if (overrides.Size() > ComponentStateTreeOverrideSlotCount) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 같은 자리에 같은 에셋이 남으면 로드한 것을 이어 쓴다. 다시 로드하지 않은 편집이 있으면 지금
    // 표는 로드한 것과 다르다.
    const bool pending = overridesEdited_;
    bool same[ComponentStateTreeOverrideSlotCount] = {};
    for (usize index = 0; !pending && index < overrideTrees_.Size(); ++index) {
        same[index] = index < overrides.Size() && index < linkedStateTreeOverrides_.Size() &&
                      SameAsset(overrides[index].reference.asset,
                                linkedStateTreeOverrides_[index].reference.asset);
    }

    overridesEdited_ = false;
    overridesWritten_ = false;
    HoldEditEffect(EditEffect::Rebuild);
    Result<void> assigned = AssignLinkedStateTreeOverrides(overrides);
    ReleaseEditEffect(EditEffect::Rebuild);

    if (!assigned) {
        if (!overridesWritten_) {
            overridesEdited_ = pending;
            return assigned;
        }

        WarnFieldNotify(assigned.Error());
    }

    // 통지 안에서 다시 편집했으면 same이 지금 표와 맞지 않는다. 모두 다시 로드한다.
    if (overridesEdited_) {
        overridesApplied_ = false;
        ReloadEditedOverrides();
        StartIfWaiting();
        return Result<void>::Success();
    }

    for (usize index = 0; index < overrideTrees_.Size(); ++index) {
        if (!same[index]) {
            ReleaseSlot(OverrideSlot(index));
            overrideTrees_[index].Empty();
        }
    }

    overridesApplied_ = false;
    if (IsRegistered()) {
        RequestOverrides();
        ApplyLoadedOverrides();
        StartIfWaiting();
    }

    return Result<void>::Success();
}

// --- 로드 ---

bool StateTreeComponent::IsLoadPending() const noexcept {
    return IsSlotPending(ComponentStateTreeAssetSlot) || AreOverridesPending();
}

bool StateTreeComponent::WillLoad() const noexcept {
    return !IsRegistered() && (!stateTree_.asset.IsNull() || !linkedStateTreeOverrides_.IsEmpty());
}

bool StateTreeComponent::IsSlotPending(uint32 slot) const noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return false;
    }

    const auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr && loader->IsPending(Handle(), slot);
}

bool StateTreeComponent::AreOverridesPending() const noexcept {
    for (usize index = 0; index < overrideTrees_.Size(); ++index) {
        if (IsSlotPending(OverrideSlot(index))) {
            return true;
        }
    }

    return false;
}

void StateTreeComponent::RequestAsset(uint32 slot, const SoftObjectRef<StateTree>& asset) noexcept {
    if (asset.IsNull()) {
        return;
    }

    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(EngineRuntime 33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogGameplayStateTree,
                         "State Tree {Asset} is not loaded: the world has no ComponentAssetLoader "
                         "bound to an AssetManager",
                         asset.asset);
        }

        return;
    }

    if (asset.objectPath.ByteCount() != 0) {
        Log::Warning(LogGameplayStateTree,
                     "State Tree {Asset} is not loaded: sub-object paths are not supported",
                     asset.asset);
        return;
    }

    auto requested =
        loader->Request(Handle(), slot, asset.asset, GeneratedType<StateTree>::Id(), &OnAssetReady);
    if (!requested) {
        Log::Warning(LogGameplayStateTree, "State Tree {Asset} could not be requested: {Error}",
                     asset.asset, ErrorCodeName(requested.Error()));
    }
}

void StateTreeComponent::RequestOverrides() noexcept {
    usize count = linkedStateTreeOverrides_.Size();
    if (count > ComponentStateTreeOverrideSlotCount) {
        // 저장한 값이 상한을 넘었다. 넘은 항목의 상태는 선택되지 않는다.
        Log::Error(LogGameplayStateTree,
                   "Actor {Owner} has {Count} linked state tree overrides; only the first {Limit} "
                   "are loaded",
                   GetWorld().GetEntityId(GetOwner()), count, ComponentStateTreeOverrideSlotCount);
        count = ComponentStateTreeOverrideSlotCount;
    }

    while (overrideTrees_.Size() > count) {
        static_cast<void>(overrideTrees_.TryPopBack());
    }

    while (overrideTrees_.Size() < count) {
        Array<SharedPtr<const StateTreeTemplate>> none(linkedTrees_.GetAllocator());
        if (auto added = overrideTrees_.TryPushBack(Move(none)); !added) {
            Log::Error(LogGameplayStateTree,
                       "Linked state tree overrides of actor {Owner} are not loaded: {Error}",
                       GetWorld().GetEntityId(GetOwner()), ErrorCodeName(added.Error()));
            break;
        }
    }

    for (usize index = 0; index < overrideTrees_.Size(); ++index) {
        if (overrideTrees_[index].IsEmpty() && !IsSlotPending(OverrideSlot(index))) {
            RequestAsset(OverrideSlot(index), linkedStateTreeOverrides_[index].reference.asset);
        }
    }
}

void StateTreeComponent::ReleaseSlot(uint32 slot) noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), slot);
    }
}

void StateTreeComponent::ReleaseOverrides() noexcept {
    for (usize index = 0; index < overrideTrees_.Size(); ++index) {
        ReleaseSlot(OverrideSlot(index));
    }

    overrideTrees_.Empty();
    overridesApplied_ = false;
}

void StateTreeComponent::OnAssetReady(const ComponentAssetReady& ready) noexcept {
    // 1) 에셋 범위에서 공유 묶음을 찾거나 만든다(EngineRuntime 33.4·33.5절).
    ErrorCode error = ready.error;
    SharedPtr<const StateTreeTemplateSetShared> loaded;
    if (error == ErrorCode::None) {
        auto read = ReadStateTreeTemplates(ready);
        if (read) {
            loaded = Move(read.Value());
        } else {
            error = read.Error();
        }
    }

    if (ready.refreshed) {
        if (error == ErrorCode::None) {
            (void)ready.world->With<StateTreeComponent>(
                ready.component, [&](StateTreeComponent& component) noexcept {
                    const auto applied =
                        component.ApplyRefreshed(ready.slot, ready.asset, loaded->templates.View());
                    error = applied ? ErrorCode::None : applied.Error();
                });
        }

        if (error != ErrorCode::None) {
            // 새 판을 쓸 수 없다. 옛 것을 그대로 쓴다.
            ready.loader->KeepCurrentVersion(ready, error);
        }

        return;
    }

    if (error != ErrorCode::None) {
        Log::Warning(LogGameplayStateTree, "State Tree {Asset} failed to load: {Error}",
                     ready.asset, ErrorCodeName(error));
    }

    // 2) 범위를 나와 World 범위에서 넣는다. 컴포넌트가 이미 사라졌으면 할 일이 없다.
    static_cast<void>(ready.world->With<StateTreeComponent>(
        ready.component, [&](StateTreeComponent& component) noexcept {
            component.ApplyLoaded(ready.slot, ready.asset,
                                  loaded ? loaded->templates.View()
                                         : Span<const SharedPtr<const StateTreeTemplate>>());
        }));
}

void StateTreeComponent::ApplyLoaded(
    uint32 slot, const AssetId& asset,
    Span<const SharedPtr<const StateTreeTemplate>> templates) noexcept {
    if (slot == ComponentStateTreeAssetSlot) {
        ApplyLoadedTree(asset, templates);
    } else {
        // 쓸 수 없는 것은 남긴 Error가 알린다.
        (void)ApplyLoadedOverride(slot - ComponentStateTreeOverrideSlotFirst, asset, templates);
    }

    StartIfWaiting();
}

Result<void> StateTreeComponent::ApplyRefreshed(
    uint32 slot, const AssetId& asset,
    Span<const SharedPtr<const StateTreeTemplate>> templates) noexcept {
    const bool complete = HasEveryLinkedTree(*templates[0], templates);
    if (slot != ComponentStateTreeAssetSlot) {
        const usize index = slot - ComponentStateTreeOverrideSlotFirst;
        if (!complete && index < overrideTrees_.Size() && !overrideTrees_[index].IsEmpty() &&
            HasEveryLinkedTree(*overrideTrees_[index][0], overrideTrees_[index].View())) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        return ApplyLoadedOverride(index, asset, templates);
    }

    // 도는 중의 undo로 바뀐 에셋은 다음 시작이 로드한다.
    if (stateTree_.asset.asset != asset) {
        return Result<void>::Success();
    }

    const bool waiting = static_cast<bool>(nextTree_);
    const SharedPtr<const StateTreeTemplate>& held = waiting ? nextTree_ : tree_;
    if (!complete && held &&
        HasEveryLinkedTree(*held, (waiting ? nextLinkedTrees_ : linkedTrees_).View())) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    if (auto kept = KeepTemplates(templates, 1, nextLinkedTrees_); !kept) {
        return kept;
    }

    nextTree_ = templates[0];
    return Result<void>::Success();
}

Result<void>
StateTreeComponent::KeepTemplates(Span<const SharedPtr<const StateTreeTemplate>> templates,
                                  usize first,
                                  Array<SharedPtr<const StateTreeTemplate>>& list) const noexcept {
    if (!CheckSchema(*templates[0])) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<SharedPtr<const StateTreeTemplate>> kept(list.GetAllocator());
    for (usize index = first; index < templates.Size(); ++index) {
        if (auto pushed = kept.TryPushBack(templates[index]); !pushed) {
            Log::Error(LogGameplayStateTree, "State Tree ({Asset}) can't be used: {Error}",
                       templates[0]->AssetName(), ErrorCodeName(pushed.Error()));
            return pushed;
        }
    }

    list = Move(kept);
    return Result<void>::Success();
}

void StateTreeComponent::ApplyLoadedTree(
    const AssetId& asset, Span<const SharedPtr<const StateTreeTemplate>> templates) noexcept {
    // 늦게 끝난 옛 요청이 바뀐 에셋 자리에 들어가지 않게 대조한다(ERD64).
    if (stateTree_.asset.asset != asset || templates.IsEmpty() ||
        !KeepTemplates(templates, 1, linkedTrees_)) {
        return;
    }

    tree_ = templates[0];
    treeFromAsset_ = true;
}

Result<void> StateTreeComponent::ApplyLoadedOverride(
    usize index, const AssetId& asset,
    Span<const SharedPtr<const StateTreeTemplate>> templates) noexcept {
    // 인스펙터가 로드하는 동안 표를 줄였을 수 있다.
    if (index >= overrideTrees_.Size() || index >= linkedStateTreeOverrides_.Size() ||
        linkedStateTreeOverrides_[index].reference.asset.asset != asset) {
        return Result<void>::Success();
    }

    Result<void> kept = Result<void>::Success();
    if (!templates.IsEmpty()) {
        kept = KeepTemplates(templates, 0, overrideTrees_[index]);
    }

    ApplyLoadedOverrides();
    return kept;
}

void StateTreeComponent::ApplyLoadedOverrides() noexcept {
    // 준비 전이면 PrepareData가 넣는다. 다 모일 때까지는 앞의 표를 쓴다.
    // 편집한 표는 다시 로드한 뒤에 넣는다.
    if (data_.Template() == nullptr || overridesEdited_ || AreOverridesPending()) {
        return;
    }

    static_cast<void>(ApplyOverrides());
}

// --- 실행 data ---

bool StateTreeComponent::ApplyOverrides() noexcept {
    const Result<void> filled = FillOverrides();
    if (!filled) {
        Log::Error(LogGameplayStateTree,
                   "Linked state tree overrides of actor {Owner} can't be changed: {Error}",
                   GetWorld().GetEntityId(GetOwner()), ErrorCodeName(filled.Error()));
    }

    return filled.IsOk();
}

Result<void> StateTreeComponent::FillOverrides() noexcept {
    Allocator& allocator = linkedTrees_.GetAllocator();
    Array<StateTreeLinkedOverride> items(allocator);
    Array<SharedPtr<const StateTreeTemplate>> templates(allocator);
    if (auto added = templates.TryAppend(linkedTrees_.View()); !added) {
        return added;
    }

    for (usize index = 0; index < linkedStateTreeOverrides_.Size(); ++index) {
        const StateTreeSoftReferenceOverride& source = linkedStateTreeOverrides_[index];
        StateTreeLinkedOverride item;
        item.stateTag = source.stateTag;
        // 로드하지 못한 항목은 빈 에셋이라 맞는 상태가 선택되지 않는다.
        if (index < overrideTrees_.Size() && !overrideTrees_[index].IsEmpty()) {
            if (auto added = templates.TryAppend(overrideTrees_[index].View()); !added) {
                return added;
            }

            item.asset = overrideTrees_[index][0]->Asset();
            item.parameters = &source.reference.parameters;
            item.parameterOverrides = source.reference.parameterOverrides.View();
        }

        if (auto added = items.TryPushBack(item); !added) {
            return added;
        }
    }

    if (auto set = data_.SetLinkedOverrides(GetWorld().Objects().Types(), items.View()); !set) {
        return set;
    }

    // 표를 자주 바꿔도 옛 template이 쌓이지 않는다.
    auto linked = data_.SetLinkedTemplates(templates.View());
    overridesApplied_ = linked.IsOk();
    return linked;
}

Result<void> StateTreeComponent::MakeParameters() noexcept {
    parameters_ = PropertyBag();
    if (stateTree_.asset.IsNull()) {
        return Result<void>::Success();
    }

    auto made = MakeStateTreeGlobalParameters(
        GetWorld().Objects().Types(), *tree_, stateTree_.parameters,
        stateTree_.parameterOverrides.View(), linkedTrees_.GetAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    parameters_ = Move(made.Value());
    return Result<void>::Success();
}

void StateTreeComponent::ClearTree() noexcept {
    data_.Reset();
    tree_ = SharedPtr<const StateTreeTemplate>();
    treeFromAsset_ = false;
    linkedTrees_.Empty();
    parameters_ = PropertyBag();
    ClearNextTree();
}

void StateTreeComponent::ClearNextTree() noexcept {
    nextTree_ = SharedPtr<const StateTreeTemplate>();
    nextLinkedTrees_.Empty();
}

void StateTreeComponent::UseNextTree() noexcept {
    if (!nextTree_) {
        return;
    }

    data_.Reset();
    tree_ = Move(nextTree_);
    treeFromAsset_ = true;
    linkedTrees_ = Move(nextLinkedTrees_);
    parameters_ = PropertyBag();
    ClearNextTree();
}

void StateTreeComponent::StartIfWaiting() noexcept {
    if (startWaitsForLoad_ && !IsLoadPending()) {
        StartTree();
    }
}

// --- 필드 편집(12.11절) ---

void StateTreeComponent::OnTreeFieldAssigned() noexcept {
    treeWritten_ = true;
    if (DeferEditEffect(EditEffect::Rebuild)) {
        treeEdited_ = true;
        treeReloadWaits_ = false;
    }
}

void StateTreeComponent::OnOverridesFieldAssigned() noexcept {
    overridesWritten_ = true;
    if (DeferEditEffect(EditEffect::Rebuild)) {
        overridesEdited_ = true;
    }
}

void StateTreeComponent::ReloadTree() noexcept {
    ReleaseSlot(ComponentStateTreeAssetSlot);
    ClearTree();
    if (IsRegistered()) {
        RequestAsset(ComponentStateTreeAssetSlot, stateTree_.asset);
    }
}

void StateTreeComponent::ReloadEditedTree() noexcept {
    // 편집은 CanEditField가 막지만 undo는 도는 중에도 온다.
    if (!CanChangeTree()) {
        treeReloadWaits_ = true;
        return;
    }

    treeEdited_ = false;
    treeReloadWaits_ = false;
    // 에셋이 없는 채로 매개변수만 바뀌었으면 코드가 둔 tree를 남긴다.
    if (stateTree_.asset.IsNull() && !treeFromAsset_) {
        ReleaseSlot(ComponentStateTreeAssetSlot);
        ClearNextTree();
        return;
    }

    ReloadTree();
}

void StateTreeComponent::ReloadEditedOverrides() noexcept {
    ReleaseOverrides();
    overridesEdited_ = false;
    if (IsRegistered()) {
        RequestOverrides();
        ApplyLoadedOverrides();
    }
}

void StateTreeComponent::ApplyEditEffects(uint16 effects) noexcept {
    BrainComponent::ApplyEditEffects(effects);
    if ((effects & EditEffectBit(EditEffect::Rebuild)) == 0) {
        return;
    }

    // 도는 중이라 미뤘으면 다음 시작이 한다.
    if (treeEdited_ && !treeReloadWaits_) {
        ReloadEditedTree();
    }

    if (overridesEdited_) {
        ReloadEditedOverrides();
    }

    StartIfWaiting();
}

#if ROCKS_WITH_EDITOR_DATA
bool StateTreeComponent::CanEditField(const EditQuery& query) const noexcept {
    using Type = GeneratedType<StateTreeComponent>;
    if (query.memberField == Type::NotifyId<&StateTreeComponent::stateTree_>() &&
        (RunStatus() == StateTreeRunStatus::Running || IsUpdating())) {
        return false;
    }

    return BrainComponent::CanEditField(query);
}

Result<void> StateTreeComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<StateTreeComponent>;
    if (field == Type::NotifyId<&StateTreeComponent::linkedStateTreeOverrides_>() &&
        linkedStateTreeOverrides_.Size() > ComponentStateTreeOverrideSlotCount) {
        // 로드할 수 있는 수까지만 남긴다.
        Array<StateTreeSoftReferenceOverride> kept(linkedTrees_.GetAllocator());
        for (usize index = 0; index < ComponentStateTreeOverrideSlotCount; ++index) {
            const StateTreeSoftReferenceOverride& item = linkedStateTreeOverrides_[index];
            if (auto copied = CopyOverride(item.stateTag, item.reference, kept); !copied) {
                return copied;
            }
        }

        return AssignLinkedStateTreeOverrides(kept);
    }

    return BrainComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
