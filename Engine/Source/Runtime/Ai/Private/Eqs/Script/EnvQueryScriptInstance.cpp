#include "../../AiLog.h"
#include "../../ScriptNodeValues.h"
#include "EnvQueryScriptInstance.h"

#include <Object/ScriptProxy.h>
#include <Object/TypeRegistry.h>
#include <World/ScriptObjectPrepare.h>

// EnvQueryManager가 가진 EQS 스크립트 객체다(Docs/Design/AiRuntime 14.15절).
namespace rocks {

namespace {

using MadeInstance = Result<UniquePtr<EnvQueryScriptInstance>>;

// 객체 하나에 노드별 값을 쓰는 단계의 문맥이다.
struct EqsScriptValueStep {
    const PropertyBag* values = nullptr;
    StringView label;
};

Result<void> WriteEqsScriptValues(void* context, World& world, ObjectHandle object) noexcept {
    const EqsScriptValueStep& step = *static_cast<const EqsScriptValueStep*>(context);
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    auto type = registry.AcquireType(access, object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    WriteScriptNodeValues(registry, access, object, type.Value(), *step.values,
                          [&](const PropertyBagPropertyDesc& desc, ErrorCode error) noexcept {
                              Log::Error(LogEqs,
                                         "EQS script {Script} could not set {Member} ({Error})",
                                         step.label, desc.name.View(), ErrorCodeName(error));
                          });
    return Result<void>::Success();
}

} // namespace

MadeInstance EnvQueryScriptInstance::Make(World& world, Allocator& allocator, TypeId scriptClass,
                                          TypeId base, const PropertyBag* values,
                                          StringView label) noexcept {
    String name(allocator);
    if (auto named = name.TryAssign(label); !named) {
        return MadeInstance::Failure(named.Error());
    }

    // 클래스는 객체를 만들 때 World 타입으로 푼다(AID90).
    {
        auto lease = world.Objects().Types().AcquireDerivedClass(scriptClass, base);
        if (!lease) {
            return MadeInstance::Failure(lease.Error());
        }
    }

    EqsScriptValueStep step{values, label};
    ScriptObjectPrepare prepare;
    if (values != nullptr) {
        prepare.run = WriteEqsScriptValues;
        prepare.context = &step;
    }

    auto object = world.CreateScriptObject(scriptClass, ObjectHandle{}, prepare);
    if (!object) {
        return MadeInstance::Failure(object.Error());
    }

    const ObjectHandle handle = object.Value().Handle();
    auto made = UniquePtr<EnvQueryScriptInstance>::TryMake(allocator, world, Move(object.Value()),
                                                           Move(name));
    if (!made) {
        world.DestroyScriptObject(handle);
        return MadeInstance::Failure(made.Error());
    }

    auto bound =
        world.With<EnvQueryScriptObject>(handle, [&](EnvQueryScriptObject& script) noexcept {
            script.CallState().label = made.Value()->Label();
        });
    if (!bound) {
        return MadeInstance::Failure(bound.Error());
    }

    return made;
}

EnvQueryScriptInstance::EnvQueryScriptInstance(World& world, RootRef<Object> root,
                                               String label) noexcept
    : world_(world), root_(Move(root)), label_(Move(label)) {
}

EnvQueryScriptInstance::~EnvQueryScriptInstance() {
    // 끝내기가 미뤄지는 동안 객체가 이 instance의 이름을 보지 않게 먼저 비운다.
    const ObjectHandle handle = root_.Handle();
    static_cast<void>(
        world_.With<EnvQueryScriptObject>(handle, [](EnvQueryScriptObject& script) noexcept {
            script.CallState().label = StringView();
        }));
    world_.DestroyScriptObject(handle);
}

void EnvQueryScriptInstance::ReportLost(ErrorCode error) const noexcept {
    Log::Error(LogEqs, "EQS script {Script} object is not available ({Error})", label_.View(),
               ErrorCodeName(error));
}

bool EnvQueryScriptOverrides(EnvQueryScriptObject& script, const Guid& functionId,
                             StringView function) noexcept {
    const ScriptOverrideCheck check = QueryScriptOverride(script, functionId);
    EnvQueryScriptCallState& state = script.CallState();
    if (check == ScriptOverrideCheck::NotReady &&
        state.Once(EnvQueryScriptCallState::WarnedNotReady)) {
        Log::Warning(LogEqs,
                     "EQS script {Script} override check for {Function} is not ready; it is "
                     "treated as not implemented",
                     state.label, function);
    }

    return check == ScriptOverrideCheck::Overridden;
}

void WarnEnvQueryScriptCallFailed(EnvQueryScriptObject& script, StringView function,
                                  ErrorCode reason) noexcept {
    EnvQueryScriptCallState& state = script.CallState();
    if (state.Once(EnvQueryScriptCallState::WarnedCallFailed)) {
        Log::Warning(LogEqs,
                     "EQS script {Script} could not run {Function} ({Error}); it is treated as "
                     "not implemented",
                     state.label, function, ErrorCodeName(reason));
    }
}

} // namespace rocks
