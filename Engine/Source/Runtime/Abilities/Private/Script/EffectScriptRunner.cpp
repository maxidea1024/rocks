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

} // namespace

void EffectScriptRunner::Report(const EffectScriptScope& scope, const Question& question,
                                ErrorCode error) noexcept {
    Log::Warning(LogAbilities,
                 "'{Function}' of {Class} in Ability Effect ({Asset}) did not answer ({Error}); "
                 "{Consequence}. More failures of it are not reported",
                 question.function, scope.setup.className.View(), scope.effect.Data().name,
                 ErrorCodeName(error), question.consequence);
}

Result<void> EffectScriptRunner::Prepare(const EffectScriptSetup& setup,
                                         StringView function) noexcept {
    const auto type = world_.Objects().Types().AcquireDerivedClass(setup.script, setup.base);
    const uint32 revision = type ? type.Value().Revision() : 0;
    if (tried_ && revision == revision_) {
        return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
    }

    Release();
    auto made = type ? Create(setup, type.Value(), function) : Result<void>::Failure(type.Error());
    error_ = made.Error();
    revision_ = revision;
    reported_ = false;
    // 메모리가 모자란 것은 다음에 다시 해 본다.
    tried_ = error_ != ErrorCode::OutOfMemory;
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
