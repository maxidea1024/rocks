#include "EffectScriptRunner.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/EffectSpecView.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <PropertyBinding/PropertyBagObjectLink.h>
#include <World/ScriptObjectPrepare.h>

namespace rocks::detail {

namespace {

// 값 묶음을 새 객체에 쓰는 데 필요한 것이다.
struct EffectScriptValues {
    const PropertyBag& values;
    const TypeLease& type;
};

Result<void> WriteEffectScriptValues(void* context, World& world, ObjectHandle object) noexcept {
    const EffectScriptValues& source = *static_cast<const EffectScriptValues*>(context);
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    const ObjectAccessScope scope(access);
    for (const PropertyBagPropertyDesc& desc : source.values.Descs()) {
        const auto link =
            PropertyBagObjectLink::ToObject(registry, access, source.type, source.values, desc);
        if (!link) {
            return Result<void>::Failure(link.Error());
        }

        if (auto written = link.Value().Write(registry, access, object, source.values); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

// 스크립트를 고치지 않아도 다음에는 만들 수 있는지다. 메모리나 한 번에 만들 수 있는 수가 모자랐다.
bool IsPassing(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::CapacityExceeded;
}

} // namespace

void EffectScriptRunner::Report(const EffectScriptScope& scope, const Question& question,
                                ErrorCode error, bool isLast) noexcept {
    Log::Warning(LogAbilities,
                 "'{Function}' of {Class} in Ability Effect ({Asset}) did not answer ({Error}); "
                 "{Consequence}{Rest}",
                 question.function, scope.setup.className.View(), scope.effect.Data().name,
                 ErrorCodeName(error), question.consequence,
                 isLast ? ". More failures of it are not reported" : "");
}

Result<void> EffectScriptRunner::Prepare(const EffectScriptSetup& setup,
                                         StringView function) noexcept {
    if (isReplacing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const uint32 revision = world_.ScriptRevision();
    if (revision != revision_) {
        revision_ = revision;
        tried_ = false;
        reported_ = false;
    }

    // 격리된 객체는 모든 대상을 거절한다. 멈춘 까닭은 대상마다 다를 수 있다.
    if (tried_ && !world_.IsScriptObjectIsolated(object_.Handle())) {
        return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
    }

    isReplacing_ = true;
    Release();
    const auto type = world_.Objects().Types().AcquireDerivedClass(setup.script, setup.base);
    auto made = type ? Create(setup, type.Value(), function) : Result<void>::Failure(type.Error());
    error_ = made.Error();
    tried_ = !IsPassing(error_);
    isReplacing_ = false;
    return made;
}

Result<void> EffectScriptRunner::Create(const EffectScriptSetup& setup, const TypeLease& type,
                                        StringView function) noexcept {
    if (type.Ops().externalInstance.lifecycle == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const auto found = world_.Objects().Types().FindFunctionByName(setup.base, function);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    function_ = found.Value().Schema().id;
    // 필드의 초기값을 정한 뒤에 쓴다.
    EffectScriptValues values{setup.values, type};
    ScriptObjectPrepare prepare;
    prepare.run = &WriteEffectScriptValues;
    prepare.context = &values;
    auto object = world_.CreateScriptObject(setup.script, ObjectHandle{}, prepare);
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    object_ = Move(object.Value());
    return Result<void>::Success();
}

void EffectScriptRunner::Release() noexcept {
    const ObjectHandle object = object_.Handle();
    if (!object.IsNull()) {
        object_.Reset();
        world_.DestroyScriptObject(object);
    }
}

} // namespace rocks::detail
