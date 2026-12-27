#include <EnginePlume/EffectComponent.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/EffectWorldObject.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeObjectSpace.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeSimUserParameter.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <World/World.h>

#include "EnginePlumeLog.h"

// 효과 컴포넌트의 World 객체 User 매개변수다(Docs/Design/Plume/09-DataPorts/
// 09.15-Pu8f4ExportPort.ko.md 9.15.4절 개정 166 — UE SetVariableObject의 살아 있는 객체 판).
// worldObjects_는 실행 전용 목록이고, 인스턴스에는 에셋 값(기본 객체·에셋 override)보다 뒤에
// PlumeObjectSpace::World로 넣는다.
namespace rocks {

namespace {

// World 값 handle 검사다: 빈 handle은 객체 없음, 다른 Registry handle은 InvalidArgument, 같은
// Registry에서 살아 있지 않으면 StaleHandle(생존은 Export 전달과 같이 타입 lease로 본다 — 지운
// 객체는 바로 실패한다).
ErrorCode CheckWorldHandle(World& world, ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return ErrorCode::None;
    }

    ObjectRegistry& objects = world.Objects();
    if (object.registry != objects.HandleDomain()) {
        return ErrorCode::InvalidArgument;
    }

    auto type = objects.AcquireType(world.Access(), object);
    if (type) {
        return ErrorCode::None;
    }

    const ErrorCode error = type.Error();
    return error == ErrorCode::Destroyed ? ErrorCode::StaleHandle : error;
}

} // namespace

Result<void> EffectComponent::SetWorldObject(StringView name, ObjectHandle object) noexcept {
    auto fail = [name](ErrorCode error) noexcept {
        Log::Warning(LogEnginePlume, "Effect parameter {Name} World object was not set ({Error})",
                     name, ErrorCodeName(error));
        return Result<void>::Failure(error);
    };

    if (!HasWorld()) {
        return fail(ErrorCode::WrongContext);
    }

    World& world = GetWorld();
    // 출처·생존은 준비 전에도 본다. 이름·타입은 선언을 아는 동안만 본다(준비 전 값은 활성 때).
    if (const ErrorCode handleError = CheckWorldHandle(world, object);
        handleError != ErrorCode::None) {
        return fail(handleError);
    }

    const PlumeSimUserParameter* declared = FindDeclared(name);
    if (data_ && declared == nullptr) {
        return fail(ErrorCode::NotFound);
    }

    if (declared != nullptr && declared->type != PlumeTypes::Object) {
        return fail(ErrorCode::TypeMismatch);
    }

    const StringView storedName = declared != nullptr ? declared->name : name;
    if (const usize found = FindWorldObject(storedName); found != IndexNone) {
        worldObjects_[found].object = object;
    } else {
        NamePool* names = world.Objects().Names();
        if (names == nullptr) {
            return fail(ErrorCode::WrongContext);
        }

        auto interned = names->TryIntern(storedName);
        if (!interned) {
            return fail(interned.Error());
        }

        if (auto added = worldObjects_.TryPushBack(EffectWorldObject{interned.Value(), object});
            !added) {
            return fail(added.Error());
        }
    }

    // 돌고 있는 인스턴스에는 바로 넣는다(다음 앞 tick부터 읽힌다).
    if (PlumeSystemInstance* instance = CurrentInstance();
        instance != nullptr && declared != nullptr) {
        if (auto set = instance->Users().SetObject(declared->name, object, PlumeObjectSpace::World);
            !set) {
            Log::Warning(LogEnginePlume,
                         "Effect parameter {Name} World object was not applied ({Error})",
                         declared->name, ErrorCodeName(set.Error()));
        }
    }

    return Result<void>::Success();
}

Result<void> EffectComponent::ClearWorldObject(StringView name) noexcept {
    if (!HasWorld()) {
        Log::Warning(LogEnginePlume,
                     "Effect parameter {Name} World object was not cleared ({Error})", name,
                     ErrorCodeName(ErrorCode::WrongContext));
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    DropWorldObject(name);
    return Result<void>::Success();
}

Result<ObjectHandle> EffectComponent::GetWorldObject(StringView name) const noexcept {
    // 오류 규칙은 GetObject와 같다(경고 없음 — 조회 함수).
    const PlumeSimUserParameter* declared = FindDeclared(name);
    if (data_ && declared == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    const PlumeTypeLayout* layout =
        declared != nullptr ? PlumeTypeRegistry::Layout(declared->type) : nullptr;
    if (declared != nullptr && (layout == nullptr || layout->typeClass != PlumeTypeClass::Object)) {
        return Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
    }

    const usize found = FindWorldObject(declared != nullptr ? declared->name : name);
    if (found == IndexNone) {
        if (declared == nullptr) {
            return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        }

        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    return Result<ObjectHandle>::Success(worldObjects_[found].object);
}

bool EffectComponent::HasWorldObject(StringView name) const noexcept {
    // ResolveWorldObjects가 넣는 항목만 센다(선언이 있고 object 타입). 거절되는 항목까지 세면 같은
    // 이름의 에셋 override가 World 값도 에셋 값도 없이 빠진다.
    if (worldObjects_.IsEmpty() || FindWorldObject(name) == IndexNone) {
        return false;
    }

    const PlumeSimUserParameter* declared = FindDeclared(name);
    return declared != nullptr && declared->type == PlumeTypes::Object;
}

void EffectComponent::ResolveWorldObjects(Array<PlumeSimUserParameter>& resolved) const noexcept {
    NamePool* names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
    for (const EffectWorldObject& entry : worldObjects_) {
        auto name = names != nullptr ? names->Acquire(entry.name)
                                     : Result<NameLease>::Failure(ErrorCode::WrongContext);
        ErrorCode error = ErrorCode::None;
        const PlumeSimUserParameter* declared = nullptr;
        if (!name) {
            error = name.Error();
        } else if (declared = FindDeclared(name.Value().View()); declared == nullptr) {
            error = ErrorCode::NotFound;
        } else if (declared->type != PlumeTypes::Object) {
            // 준비 전 Set이거나 SetSystem(resetOverrides=false)로 바뀐 시스템의 선언이다.
            error = ErrorCode::TypeMismatch;
        } else if (auto added = resolved.TryPushBack(PlumeSimUserParameter{
                       declared->name, declared->type, {}, entry.object, PlumeObjectSpace::World});
                   !added) {
            error = added.Error();
        }

        if (error != ErrorCode::None) {
            Log::Warning(LogEnginePlume,
                         "Effect parameter {Name} World object was not applied ({Error})",
                         name ? name.Value().View() : StringView("?"), ErrorCodeName(error));
        }
    }
}

ObjectHandle
EffectComponent::AssetObjectValue(const PlumeSimUserParameter& declared) const noexcept {
    // 준비된 override만 그 handle이고, 그 밖과 거절된 자리는 기본 객체다(PushObjectOverride와
    // 같다).
    const usize found = FindOverride(declared.name);
    if (found != IndexNone && IsObjectOverride(parameterOverrides_[found])) {
        const usize order = ObjectOrderOf(found);
        if (order < objectSlots_.Size() && objectSlots_[order].state == EffectObjectLoad::Ready &&
            !objectSlots_[order].rejected) {
            return objectSlots_[order].handle;
        }
    }

    return declared.object;
}

void EffectComponent::PushAssetObject(const PlumeSimUserParameter& declared) noexcept {
    PlumeSystemInstance* instance = CurrentInstance();
    if (instance == nullptr) {
        return;
    }

    if (auto set = instance->Users().SetObject(declared.name, AssetObjectValue(declared)); !set) {
        Log::Warning(LogEnginePlume, "Effect parameter {Name} object was not applied ({Error})",
                     declared.name, ErrorCodeName(set.Error()));
    }
}

void EffectComponent::DropWorldObject(StringView name) noexcept {
    const usize found = FindWorldObject(name);
    if (found == IndexNone) {
        return;
    }

    // 지우기는 할당하지 않는다(뒤 항목을 당긴다 — 실패가 없다).
    (void)worldObjects_.TryRemoveAt(found);
    const PlumeSimUserParameter* declared = FindDeclared(name);
    if (declared != nullptr && declared->type == PlumeTypes::Object) {
        PushAssetObject(*declared);
    }
}

} // namespace rocks
