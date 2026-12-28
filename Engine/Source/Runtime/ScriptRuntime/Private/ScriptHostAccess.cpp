#include <ScriptRuntime/ScriptHost.h>

#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/TypeSchema.h>
#include <Object/FunctionCall.h>
#include <Object/TypeRegistry.h>
#include <SparksVm/VmHost.h>
#include "ScriptOverrideFlags.h"

// 외부 모듈의 권한 판정이다(Docs/Design/SparksRelease.ko.md 7.3절, SR-D15): 링크하기 전에 모듈의
// 참조 표와 선언 표만 본다. 표에 없는 기능은 bytecode가 부를 방법이 없으므로(verifier가 참조
// 번호를 검사한다) 실행 중에 다시 보지 않는다.
namespace rocks {

namespace {

const char* PermissionName(ScriptAccess access) noexcept {
    switch (access) {
    case ScriptAccess::Storage:
        return "Storage";
    case ScriptAccess::Configuration:
        return "Configuration";
    case ScriptAccess::Network:
        return "Network";
    case ScriptAccess::Unspecified:
    case ScriptAccess::World:
        break;
    }

    return "";
}

// 권한이 모자라면 사유를 적고 PermissionDenied다.
Result<void> Require(ScriptPermissions permissions, ScriptAccess access, StringView what,
                     StringView name, StringBuilderBase& reason) noexcept {
    if (AllowsScriptAccess(permissions, access)) {
        return Result<void>::Success();
    }

    if (access == ScriptAccess::Unspecified) {
        reason.AppendFormat("{} '{}' is not open to restricted code", what, name);
    } else {
        reason.AppendFormat("{} '{}' needs the {} permission, which this code does not have", what,
                            name, PermissionName(access));
    }

    return Result<void>::Failure(ErrorCode::PermissionDenied);
}

// 필드 attribute 가운데 권한이 필요한 것을 본다.
Result<void> RequireField(const sparks::BytecodeModule& module,
                          const sparks::BytecodeTypeField& field, ScriptPermissions permissions,
                          StringBuilderBase& reason) noexcept {
    struct AttributeAccess {
        uint32 attribute;
        ScriptAccess access;
        StringView what;
    };
    constexpr AttributeAccess Attributes[] = {
        {sparks::BytecodeFieldSave, ScriptAccess::Storage, "the @save field"},
        {sparks::BytecodeFieldNet, ScriptAccess::Network, "the @net field"},
        {sparks::BytecodeFieldCVar, ScriptAccess::Configuration, "the @cvar field"}};
    for (const AttributeAccess& entry : Attributes) {
        if ((field.attributes & entry.attribute) == 0) {
            continue;
        }

        if (auto allowed =
                Require(permissions, entry.access, entry.what, module.String(field.name), reason);
            !allowed) {
            return allowed;
        }
    }

    return Result<void>::Success();
}

} // namespace

ScriptAccess ScriptAccessOfFunction(uint32 functionFlags) noexcept {
    const auto has = [functionFlags](FunctionFlags flag) noexcept {
        return (functionFlags & static_cast<uint32>(flag)) != 0;
    };

    if (has(FunctionFlags::Cheat) || has(FunctionFlags::EditorOnly)) {
        return ScriptAccess::Unspecified;
    }

    return has(FunctionFlags::ScriptIo) ? ScriptAccess::Storage : ScriptAccess::World;
}

Result<void> ScriptHost::CheckModuleAccess(const sparks::BytecodeModule& module,
                                           ScriptPermissions permissions,
                                           StringBuilderBase& reason) noexcept {
    if (registry_ == nullptr) {
        reason.Append("the script host is not bound to a World");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    for (const sparks::BytecodeRef& ref : module.refs) {
        const StringView name = module.String(ref.name);
        ScriptAccess access = ScriptAccess::World;
        StringView what;
        switch (ref.kind) {
        case sparks::BytecodeRefKind::LanguageFunction:
            // VM이 스스로 맡는 함수(`Math`·`Log` 등)는 host에 닿지 않는다.
            if (!sparks::IsHostLanguageFunction(name)) {
                continue;
            }

            what = "the function";
            access = LanguageFunctionAccess(name);
            break;
        case sparks::BytecodeRefKind::NativeFunction:
        case sparks::BytecodeRefKind::NativeBaseFunction: {
            what = "the engine function";
            auto found = EngineFunctionAccess(ref);
            if (!found) {
                reason.AppendFormat("the engine function '{}' does not exist in this build", name);
                return Result<void>::Failure(found.Error());
            }

            access = found.Value();
            break;
        }
        case sparks::BytecodeRefKind::Event:
            // 안정 ID나 주인이 없는 Event는 언어 이벤트이거나 Sparks 선언이다(링크와 같은 조건).
            // Sparks 선언은 등록 표에 없다.
            if ((!ref.id.IsZero() && !ref.owner.IsZero()) || !LanguageEventAccess(name, access)) {
                continue;
            }

            what = "the event";
            break;
        case sparks::BytecodeRefKind::RpcFunction:
            what = "the @rpc function";
            access = ScriptAccess::Network;
            break;
        default:
            continue;
        }

        if (auto allowed = Require(permissions, access, what, name, reason); !allowed) {
            return allowed;
        }
    }

    for (const sparks::BytecodeTypeField& field : module.classFields) {
        if (auto allowed = RequireField(module, field, permissions, reason); !allowed) {
            return allowed;
        }
    }

    // TYPE 표는 참조한 다른 모듈의 타입도 싣는다. 이 모듈이 선언한 타입만 본다.
    for (const sparks::BytecodeType& type : module.types) {
        if ((type.flags & sparks::BytecodeTypeDeclared) == 0) {
            continue;
        }

        for (uint32 at = 0; at < type.fieldCount; ++at) {
            if (auto allowed = RequireField(module, module.typeFields[type.firstField + at],
                                            permissions, reason);
                !allowed) {
                return allowed;
            }
        }
    }

    return Result<void>::Success();
}

Result<ScriptAccess> ScriptHost::EngineFunctionAccess(const sparks::BytecodeRef& ref) noexcept {
    const TypeId owner{ref.owner.high, ref.owner.low};
    const Guid id{ref.id.high, ref.id.low};
    // 링크와 같은 차례다: 기반 구현 호출이 아니면 host 정의 함수가 먼저다.
    if (ref.kind == sparks::BytecodeRefKind::NativeFunction) {
        for (const HostFunction& defined : hostFunctions_) {
            if (defined.owner == owner && defined.id == id) {
                return Result<ScriptAccess>::Success(defined.access);
            }
        }
    }

    TypeRegistry& types = registry_->Types();
    auto function = types.FindFunction(owner, id);
    if (!function) {
        return Result<ScriptAccess>::Failure(function.Error());
    }

    return Result<ScriptAccess>::Success(ScriptAccessOfFunction(
        function.Value().Schema().flags | ScriptOverrideFlags(types, owner, function.Value())));
}

} // namespace rocks
