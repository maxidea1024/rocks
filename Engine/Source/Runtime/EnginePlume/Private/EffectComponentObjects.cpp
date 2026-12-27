#include <EnginePlume/EffectComponent.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Atomics.h>
#include <Plume/PlumeObjectSpace.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <World/World.h>

#include "EnginePlumeLog.h"

// 효과 컴포넌트의 객체 User 매개변수 override다(Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.4절 PU7d3b — UE SetVariableObject·SetVariableStaticMesh·
// SetVariableMaterial·GetVariableObject). k번째 객체 override(parameterOverrides_ 안 Object 등급
// 항목의 차례)는 parameterOverrideObjects_[k] 참조이고 ComponentAssetLoader slot
// ComponentPlumeUserObjectSlotFirst + k로 연다.
namespace rocks {

namespace {

bool IsObjectClass(PlumeTypeId type) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    return layout != nullptr && layout->typeClass == PlumeTypeClass::Object;
}

// 로더 기대 타입이다(object는 검사 없음 — 빈 TypeId).
TypeId ObjectExpectedType(PlumeTypeId type) noexcept {
    if (type == PlumeTypes::StaticMesh) {
        return GeneratedType<StaticMesh>::Id();
    }

    if (type == PlumeTypes::Material) {
        return GeneratedType<MaterialBase>::Id();
    }

    if (type == PlumeTypes::Texture) {
        return GeneratedType<Texture>::Id();
    }

    return TypeId{};
}

// override 항목에 남긴 Plume 타입이다(이름을 풀지 못하면 무효 번호).
PlumeTypeId StoredTypeOf(NamePool& names, const PlumeStoredParameter& stored) noexcept {
    auto typeName = names.Acquire(stored.type);
    auto type = typeName ? PlumeTypeRegistry::Find(typeName.Value().View())
                         : Result<PlumeTypeId>::Failure(typeName.Error());
    return type ? type.Value() : PlumeTypeId{};
}

} // namespace

Result<void> EffectComponent::SetObject(StringView name,
                                        const SoftObjectRef<Object>& value) noexcept {
    return SetObjectParameter(name, value.asset, value.objectPath.View(), PlumeTypes::Object);
}

Result<void> EffectComponent::SetStaticMesh(StringView name,
                                            const SoftObjectRef<StaticMesh>& mesh) noexcept {
    return SetObjectParameter(name, mesh.asset, mesh.objectPath.View(), PlumeTypes::StaticMesh);
}

Result<void> EffectComponent::SetMaterial(StringView name,
                                          const SoftObjectRef<MaterialBase>& material) noexcept {
    return SetObjectParameter(name, material.asset, material.objectPath.View(),
                              PlumeTypes::Material);
}

Result<void> EffectComponent::SetObjectParameter(StringView name, AssetId asset,
                                                 StringView objectPath, PlumeTypeId type) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // 선언을 아는 동안(공유 값 있음) 이름·등급·타입을 본다(조용히 버리지 않는다 — 10.17.4절).
    const PlumeSimUserParameter* declared = FindDeclared(name);
    ErrorCode error = ErrorCode::None;
    if (objectPath.ByteCount() != 0) {
        error = ErrorCode::InvalidArgument;
    } else if (data_ && declared == nullptr) {
        error = ErrorCode::NotFound;
    } else if (declared != nullptr && !IsObjectClass(declared->type)) {
        error = ErrorCode::TypeMismatch;
    } else if (declared != nullptr && !ObjectOverrideFits(type, *declared, !asset.IsNull())) {
        error = ErrorCode::TypeMismatch;
    }

    if (error != ErrorCode::None) {
        Log::Warning(LogEnginePlume, "Effect parameter {Name} was not set ({Error})", name,
                     ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    const StringView storedName = declared != nullptr ? declared->name : name;
    const PlumeTypeId storedType = declared != nullptr ? declared->type : type;
    if (auto stored = StoreObjectOverride(storedName, storedType, asset); !stored) {
        Log::Warning(LogEnginePlume, "Effect parameter {Name} override was not kept ({Error})",
                     name, ErrorCodeName(stored.Error()));
        return stored;
    }

    // 같은 이름의 World 값은 지운다(마지막 호출이 이긴다 — 9.15.4절 개정 166). slot 맞추기가 그
    // 이름을 건너뛰었으므로 지운 뒤 에셋 값을 다시 넣는다.
    DropWorldObject(storedName);
    return Result<void>::Success();
}

Result<ObjectHandle> EffectComponent::GetObject(StringView name) const noexcept {
    // 인스턴스 값 → 준비된 override → 시스템 기본 객체 차례다(경고 없음 — 조회 함수).
    const PlumeSimUserParameter* declared = FindDeclared(name);
    if (data_ && declared == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    if (declared != nullptr && !IsObjectClass(declared->type)) {
        return Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
    }

    // World 값(9.15.4절 개정 166)은 돌려주지 않는다 — 그 이름은 아래 에셋 차례다.
    if (const PlumeSystemInstance* instance = CurrentInstance();
        instance != nullptr && declared != nullptr) {
        auto space = instance->Users().GetObjectSpace(declared->name);
        if (!space || space.Value() == PlumeObjectSpace::Asset) {
            return instance->Users().GetObject(declared->name);
        }

        return Result<ObjectHandle>::Success(AssetObjectValue(*declared));
    }

    // 거절된 자리(선언과 맞지 않음)는 활성과 같이 기본 객체다.
    const usize found = FindOverride(name);
    if (found != IndexNone && IsObjectOverride(parameterOverrides_[found])) {
        const usize order = ObjectOrderOf(found);
        if (order < objectSlots_.Size() && objectSlots_[order].state == EffectObjectLoad::Ready &&
            !objectSlots_[order].rejected) {
            return Result<ObjectHandle>::Success(objectSlots_[order].handle);
        }
    }

    if (declared != nullptr) {
        return Result<ObjectHandle>::Success(declared->object);
    }

    return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
}

Result<void> EffectComponent::ApplyLoadedObject(uint32 index, AssetId requested,
                                                ObjectHandle object, ErrorCode error,
                                                bool refreshed) noexcept {
    // 늦은 통지(자리가 바뀌었거나 이미 끝난 요청)는 넣지 않는다(33.3절 3).
    const EffectObjectLoad state = ObjectLoadState(index);
    const bool isAwaited =
        state == EffectObjectLoad::Pending ||
        (refreshed && (state == EffectObjectLoad::Ready || state == EffectObjectLoad::Failed));
    if (!isAwaited || objectSlots_[index].asset != requested || requested.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    EffectObjectSlot& slot = objectSlots_[index];
    if (error != ErrorCode::None) {
        slot.state = EffectObjectLoad::Failed;
        auto name = ObjectOverrideName(index);
        Log::Warning(LogEnginePlume,
                     "Effect parameter {Name} object {Asset} failed to load ({Error})",
                     name ? name.Value().View() : StringView("?"), requested, ErrorCodeName(error));
        return Result<void>::Success();
    }

    slot.state = EffectObjectLoad::Ready;
    slot.handle = object;
    PushObjectOverride(index);
    return Result<void>::Success();
}

EffectObjectLoad EffectComponent::ObjectLoadState(uint32 index) const noexcept {
    return index < objectSlots_.Size() ? objectSlots_[index].state : EffectObjectLoad::Idle;
}

bool EffectComponent::IsObjectOverride(const PlumeStoredParameter& stored) const noexcept {
    NamePool* names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
    return names != nullptr && IsObjectClass(StoredTypeOf(*names, stored));
}

usize EffectComponent::ObjectOrderOf(usize overrideIndex) const noexcept {
    usize order = 0;
    for (usize index = 0; index < overrideIndex && index < parameterOverrides_.Size(); ++index) {
        order += IsObjectOverride(parameterOverrides_[index]) ? 1 : 0;
    }

    return order;
}

usize EffectComponent::OverrideOfObject(usize order) const noexcept {
    usize seen = 0;
    for (usize index = 0; index < parameterOverrides_.Size(); ++index) {
        if (!IsObjectOverride(parameterOverrides_[index])) {
            continue;
        }

        if (seen == order) {
            return index;
        }

        ++seen;
    }

    return IndexNone;
}

Result<NameLease> EffectComponent::ObjectOverrideName(usize order) const noexcept {
    const usize index = OverrideOfObject(order);
    NamePool* names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
    if (index == IndexNone || names == nullptr) {
        return Result<NameLease>::Failure(ErrorCode::NotFound);
    }

    return names->Acquire(parameterOverrides_[index].name);
}

const PlumeSimUserParameter* EffectComponent::ObjectOverrideDeclared(usize order) const noexcept {
    auto name = ObjectOverrideName(order);
    return name ? FindDeclared(name.Value().View()) : nullptr;
}

bool EffectComponent::ObjectOverrideFits(PlumeTypeId stored, const PlumeSimUserParameter& declared,
                                         bool hasAsset) noexcept {
    // DataPort 선언은 객체 override가 아니다(User 포트는 UserPortOverride — 9.10.7절).
    if (!IsObjectClass(declared.type)) {
        return false;
    }

    // object(SetObject)는 Object 등급 아무 선언이나, 그 밖은 선언 타입과 같아야 한다.
    if (stored != PlumeTypes::Object && stored != declared.type) {
        return false;
    }

    // renderTarget은 받을 에셋 타입이 아직 없어 빈 참조만 받는다.
    return declared.type != PlumeTypes::RenderTarget || !hasAsset;
}

Result<void> EffectComponent::StoreObjectOverride(StringView name, PlumeTypeId type,
                                                  AssetId asset) noexcept {
    NamePool* names = GetWorld().Objects().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    auto internedName = names->TryIntern(name);
    if (!internedName) {
        return Result<void>::Failure(internedName.Error());
    }

    auto internedType = names->TryIntern(PlumeTypeRegistry::Name(type));
    if (!internedType) {
        return Result<void>::Failure(internedType.Error());
    }

    SoftObjectRef<Object> reference(parameterOverrideObjects_.GetAllocator());
    if (auto assigned = reference.TryAssign(asset, StringView()); !assigned) {
        return assigned;
    }

    const usize found = FindOverride(name);
    if (found != IndexNone && IsObjectOverride(parameterOverrides_[found])) {
        // 같은 자리 바꾸기다. 참조를 먼저 바꾼 뒤 타입을 좁힌다(실패하면 둘 다 그대로). 같은
        // 참조면 slot 맞추기가 다시 열지 않는다.
        const usize order = ObjectOrderOf(found);
        if (auto padded = PadObjectReferences(order + 1); !padded) {
            return padded;
        }

        if (auto assigned = parameterOverrideObjects_[order].TryAssign(reference); !assigned) {
            return assigned;
        }

        parameterOverrides_[found].type = internedType.Value();
        SyncObjectLoads(IsRegistered());
        return Result<void>::Success();
    }

    PlumeStoredParameter replacement(parameterOverrides_.GetAllocator());
    replacement.name = internedName.Value();
    replacement.type = internedType.Value();
    // 값 override 자리를 객체로 바꾸면(준비 전에만 생긴다) 그 자리, 새 이름이면 끝이 객체 차례다.
    const usize order = ObjectOrderOf(found != IndexNone ? found : parameterOverrides_.Size());
    if (auto padded = PadObjectReferences(order); !padded) {
        return padded;
    }

    if (found == IndexNone) {
        if (auto reserved = parameterOverrides_.TryReserve(parameterOverrides_.Size() + 1);
            !reserved) {
            return reserved;
        }
    }

    if (auto inserted = parameterOverrideObjects_.TryInsert(Move(reference), order); !inserted) {
        return inserted;
    }

    if (found != IndexNone) {
        parameterOverrides_[found] = Move(replacement);
    } else {
        (void)parameterOverrides_.TryPushBack(Move(replacement));
    }

    // 밀린 뒤 자리는 slot 맞추기가 다시 연다.
    SyncObjectLoads(IsRegistered());
    return Result<void>::Success();
}

Result<void> EffectComponent::PadObjectReferences(usize count) noexcept {
    while (parameterOverrideObjects_.Size() < count) {
        if (auto added =
                parameterOverrideObjects_.TryEmplaceBack(parameterOverrideObjects_.GetAllocator());
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

void EffectComponent::DropObjectOverride(usize order) noexcept {
    if (order < parameterOverrideObjects_.Size()) {
        (void)parameterOverrideObjects_.TryRemoveAt(order);
    }

    SyncObjectLoads(IsRegistered());
}

void EffectComponent::ReleaseObjectLoads() noexcept {
    // lease를 놓기 전에 저장소를 기본 객체로 되돌린다(10.17.4절 수명). 로더는 실패 항목도 남기므로
    // 상태와 관계없이 놓는다(없는 항목이면 무동작). OnUnregister에서는 World가 이미 등록 표지를
    // 내렸으므로 World 연결로 판단한다(33.3절 4).
    ResetObjectUsers();
    ComponentAssetLoader* loader =
        HasWorld() ? GetWorld().GetSubsystem<ComponentAssetLoader>() : nullptr;
    if (loader != nullptr) {
        for (usize order = 0;
             order < objectSlots_.Size() && order < ComponentPlumeUserObjectSlotCount; ++order) {
            loader->Release(Handle(),
                            ComponentPlumeUserObjectSlotFirst + static_cast<uint32>(order));
        }
    }

    objectSlots_.Clear();
    objectCountWarned_ = false;
}

EffectObjectSlot EffectComponent::DesiredObjectSlot(usize overrideIndex,
                                                    usize order) const noexcept {
    const PlumeStoredParameter& stored = parameterOverrides_[overrideIndex];
    EffectObjectSlot slot;
    slot.name = stored.name;
    if (order < parameterOverrideObjects_.Size()) {
        slot.asset = parameterOverrideObjects_[order].asset;
        slot.subObject = parameterOverrideObjects_[order].objectPath.ByteCount() != 0;
    }

    NamePool* names = GetWorld().Objects().Names();
    slot.type = names != nullptr ? StoredTypeOf(*names, stored) : PlumeTypes::Object;
    if (!data_) {
        return slot;
    }

    // 선언을 알면 기대 타입은 선언 타입이고, 없는 이름·맞지 않는 override는 열지 않는다.
    auto name = names != nullptr ? names->Acquire(stored.name)
                                 : Result<NameLease>::Failure(ErrorCode::WrongContext);
    const PlumeSimUserParameter* declared = name ? FindDeclared(name.Value().View()) : nullptr;
    if (declared == nullptr || !ObjectOverrideFits(slot.type, *declared, !slot.asset.IsNull())) {
        slot.rejected = true;
        return slot;
    }

    slot.type = declared->type;
    return slot;
}

void EffectComponent::SyncObjectLoads(bool live) noexcept {
    if (!HasWorld()) {
        return;
    }

    // 1) 바라는 자리를 한 번 걸어 만든다.
    Array<EffectObjectSlot> desired(objectSlots_.GetAllocator());
    for (usize index = 0; index < parameterOverrides_.Size(); ++index) {
        if (!IsObjectOverride(parameterOverrides_[index])) {
            continue;
        }

        if (auto added = desired.TryPushBack(DesiredObjectSlot(index, desired.Size())); !added) {
            Log::Warning(LogEnginePlume,
                         "Effect parameter object overrides are not loaded ({Error})",
                         ErrorCodeName(added.Error()));
            ReleaseObjectLoads();
            return;
        }
    }

    // 2) 참조 수 어긋남은 새로 생길 때만 알린다.
    const usize count = desired.Size();
    const bool mismatch = count != parameterOverrideObjects_.Size();
    if (mismatch && !objectCountWarned_) {
        Log::Warning(LogEnginePlume,
                     "Effect parameter object overrides do not match: {Objects} references for "
                     "{Count} object overrides",
                     parameterOverrideObjects_.Size(), count);
    }

    objectCountWarned_ = mismatch;

    // 3) 같은 자리는 그대로 둔다(등록 중이면 아직 열지 않은 Idle 자리는 연다).
    auto keeps = [&](usize order) noexcept {
        if (order >= objectSlots_.Size() || order >= count) {
            return false;
        }

        const EffectObjectSlot& slot = objectSlots_[order];
        return SameEffectObjectSlot(slot, desired[order]) &&
               (slot.state != EffectObjectLoad::Idle || !live);
    };

    Array<bool> kept(objectSlots_.GetAllocator());
    if (auto sized = kept.TryResize(count); !sized) {
        Log::Warning(LogEnginePlume, "Effect parameter object overrides are not loaded ({Error})",
                     ErrorCodeName(sized.Error()));
        ReleaseObjectLoads();
        return;
    }

    bool changed = count != objectSlots_.Size();
    for (usize order = 0; order < count; ++order) {
        kept[order] = keeps(order);
        changed = changed || !kept[order];
    }

    if (!changed) {
        return;
    }

    // 4) 저장소를 기본 객체로 되돌린 뒤 바뀐 자리의 lease를 놓는다(옛 handle이 남지 않게).
    ResetObjectUsers();
    ComponentAssetLoader* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    for (usize order = 0; order < objectSlots_.Size() && order < ComponentPlumeUserObjectSlotCount;
         ++order) {
        if ((order >= count || !kept[order]) && loader != nullptr) {
            loader->Release(Handle(),
                            ComponentPlumeUserObjectSlotFirst + static_cast<uint32>(order));
        }
    }

    // 5) 남는 자리는 기록을 옮기고 준비면 다시 넣는다. 바뀐 자리는 연다.
    for (usize order = 0; order < objectSlots_.Size() && order < count; ++order) {
        if (kept[order]) {
            desired[order] = Move(objectSlots_[order]);
        }
    }

    objectSlots_ = Move(desired);
    for (usize order = 0; order < count; ++order) {
        if (!kept[order]) {
            RequestObjectLoad(order, live);
        } else if (objectSlots_[order].state == EffectObjectLoad::Ready) {
            PushObjectOverride(order);
        }
    }
}

void EffectComponent::RequestObjectLoad(usize order, bool live) noexcept {
    EffectObjectSlot& slot = objectSlots_[order];
    slot.state = EffectObjectLoad::Idle;
    slot.handle = ObjectHandle{};
    auto nameLease = ObjectOverrideName(order);
    const StringView name = nameLease ? nameLease.Value().View() : StringView("?");
    if (order >= ComponentPlumeUserObjectSlotCount) {
        slot.state = EffectObjectLoad::Skipped;
        Log::Warning(LogEnginePlume,
                     "Effect parameter {Name} object is not loaded: more than {Count} object "
                     "overrides",
                     name, ComponentPlumeUserObjectSlotCount);
        return;
    }

    // 선언과 맞지 않는 자리는 열지 않는다(Warning은 활성 때 항목마다).
    if (slot.rejected) {
        slot.state = EffectObjectLoad::Failed;
        return;
    }

    // 빈 참조는 로드 없이 객체 없음이다(UE nullptr).
    if (slot.asset.IsNull()) {
        slot.state = EffectObjectLoad::Ready;
        PushObjectOverride(order);
        return;
    }

    if (!live) {
        return;
    }

    if (slot.subObject) {
        slot.state = EffectObjectLoad::Failed;
        Log::Warning(LogEnginePlume,
                     "Effect parameter {Name} object {Asset} is not loaded: sub-object paths are "
                     "not supported",
                     name, slot.asset);
        return;
    }

    // 새 요청 동안은 기본 객체다(저장소는 slot 맞추기가 이미 되돌렸다).
    slot.state = EffectObjectLoad::Pending;
    ComponentAssetLoader* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(시스템 로드와 같다).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogEnginePlume,
                         "Effect parameter {Name} object {Asset} is not loaded: the world has no "
                         "ComponentAssetLoader bound to an AssetManager",
                         name, slot.asset);
        }

        return;
    }

    const AssetId asset = slot.asset;
    const uint32 loaderSlot = ComponentPlumeUserObjectSlotFirst + static_cast<uint32>(order);
    if (auto requested = loader->Request(Handle(), loaderSlot, asset, ObjectExpectedType(slot.type),
                                         &EffectComponent::OnObjectReady);
        !requested) {
        slot.state = EffectObjectLoad::Failed;
        Log::Warning(LogEnginePlume,
                     "Effect parameter {Name} object {Asset} could not be requested: {Error}", name,
                     asset, ErrorCodeName(requested.Error()));
    }
}

void EffectComponent::RestartObjectLoads() noexcept {
    // 리플렉션 쓰기·undo다: 바뀐 자리만 놓고 다시 연다.
    SyncObjectLoads(IsRegistered());
}

void EffectComponent::ResetObjectUsers() noexcept {
    PlumeSystemInstance* instance = CurrentInstance();
    if (instance == nullptr) {
        return;
    }

    for (const PlumeSimUserParameter& user : data_->userParameters) {
        // World 값이 있는 이름은 덮지 않는다(9.15.4절 개정 166).
        if (!IsObjectClass(user.type) || HasWorldObject(user.name)) {
            continue;
        }

        if (auto set = instance->Users().SetObject(user.name, user.object); !set) {
            Log::Warning(LogEnginePlume, "Effect parameter {Name} object was not applied ({Error})",
                         user.name, ErrorCodeName(set.Error()));
        }
    }
}

void EffectComponent::PushObjectOverride(usize order) noexcept {
    PlumeSystemInstance* instance = CurrentInstance();
    if (instance == nullptr || order >= objectSlots_.Size()) {
        return;
    }

    const PlumeSimUserParameter* declared = ObjectOverrideDeclared(order);
    // World 값이 있는 이름은 덮지 않는다(로드 준비·refreshed 통지 포함 — 9.15.4절 개정 166).
    if (declared == nullptr || HasWorldObject(declared->name)) {
        return;
    }

    // 준비된 override만 그 handle이고, 그 밖과 거절된 자리는 기본 객체다.
    const EffectObjectSlot& slot = objectSlots_[order];
    const ObjectHandle value =
        slot.state == EffectObjectLoad::Ready && !slot.rejected ? slot.handle : declared->object;
    if (auto set = instance->Users().SetObject(declared->name, value); !set) {
        Log::Warning(LogEnginePlume, "Effect parameter {Name} object was not applied ({Error})",
                     declared->name, ErrorCodeName(set.Error()));
    }
}

void EffectComponent::OnObjectReady(const ComponentAssetReady& ready) noexcept {
    if (ready.refreshed && ready.error != ErrorCode::None) {
        // 새 판을 읽지 못했다. 옛 객체를 그대로 쓴다.
        ready.loader->KeepCurrentVersion(ready, ready.error);
        return;
    }

    // World 범위에서 넣는다. 컴포넌트가 사라졌으면 With가 실패한다(무동작). 늦은 통지는 버린다.
    (void)ready.world->With<EffectComponent>(
        ready.component, [&](EffectComponent& component) noexcept {
            const uint32 index = ready.slot - ComponentPlumeUserObjectSlotFirst;
            (void)component.ApplyLoadedObject(index, ready.asset, ready.object, ready.error,
                                              ready.refreshed);
            return Result<void>::Success();
        });
}

} // namespace rocks
