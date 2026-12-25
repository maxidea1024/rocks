#include "PlumeSystemPorts.h"
#include "PlumeCompilerAllocator.h"

#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeUserNamespace.h>

namespace rocks::detail {

namespace {

// 시스템 스크립트의 이미터 번호다(이미터 문맥 없음).
constexpr int32 PortsNoEmitter = -1;

// 합성할 스크립트 하나와 그 자리다(시스템 단계면 emitter -1).
struct PortsScript {
    PlumeCompiledScript* script = nullptr;
    int32 emitter = PortsNoEmitter;
    Guid emitterId;
};

// 형식 스크립트 차례다(ParameterLayouts와 같다 — 비활성 이미터는 스크립트가 없다).
Result<void> PortsScripts(const PlumeSystemCompileRequest& request, PlumeCompiledSystem& result,
                          Array<PortsScript>& out) noexcept {
    if (!out.TryPushBack(PortsScript{&result.systemSpawn, PortsNoEmitter, Guid()}) ||
        !out.TryPushBack(PortsScript{&result.systemUpdate, PortsNoEmitter, Guid()})) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < result.emitters.Size(); ++index) {
        PlumeCompiledEmitter& emitter = result.emitters[index];
        if (!emitter.enabled) {
            continue;
        }

        const int32 slot = static_cast<int32>(index);
        const Guid id = request.emitters[index].id;
        if (!out.TryPushBack(PortsScript{&emitter.particleSpawn, slot, id}) ||
            !out.TryPushBack(PortsScript{&emitter.particleUpdate, slot, id})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (PlumeCompiledScript& handler : emitter.eventHandlerScripts) {
            if (!out.TryPushBack(PortsScript{&handler, slot, id})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    return Result<void>::Success();
}

// 이름 글 사본이다(None이면 빈 글).
Result<void> PortsCopyName(NamePool& names, Name name, String& out) noexcept {
    out.Clear();
    if (name.IsNone()) {
        return Result<void>::Success();
    }

    auto lease = names.Acquire(name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    return out.TryAppend(lease.Value().View()) ? Result<void>::Success()
                                               : Result<void>::Failure(ErrorCode::OutOfMemory);
}

// User 대조 메시지다(이름·code마다 한 번 — 원인이 선언 하나다. 이름은 Name 규칙대로 ASCII
// 대소문자를 무시해 비교한다). first는 이 합성이 더한 첫 메시지
// 번호다(다른 단계 메시지와는 겹침을 따지지 않는다).
Result<void> PortsAddMessage(PlumeCompiledSystem& result, usize first, PlumeCompileMessageCode code,
                             StringView subject, const PortsScript& at) noexcept {
    for (usize index = first; index < result.messages.Size(); ++index) {
        const PlumeCompileMessage& earlier = result.messages[index];
        if (earlier.code == code && EqualsIgnoringAsciiCase(earlier.subject.View(), subject)) {
            return Result<void>::Success();
        }
    }

    PlumeCompileMessage message(PlumeCompilerAllocator());
    message.code = code;
    message.severity = PlumeCompileMessageSeverity(code);
    message.role = at.script->role;
    message.emitter = at.emitterId;
    if (!message.subject.TryAppend(subject) || !result.messages.TryPushBack(Move(message))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// User. Parameter 원소 하나를 선언과 대조한다.
Result<void> PortsCheckUser(const PlumeSystemCompileRequest& request, NamePool& names,
                            const PlumeCompiledPort& port, const PortsScript& at, usize first,
                            PlumeCompiledSystem& result) noexcept {
    auto lease = names.Acquire(port.mapRead);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const StringView text = lease.Value().View();
    if (!text.StartsWith(PlumeUserPrefix)) {
        return Result<void>::Success();
    }

    for (const PlumeUserParameterDecl& decl : request.userParameters) {
        if (decl.name != port.mapRead) {
            continue;
        }

        return decl.type == port.type
                   ? Result<void>::Success()
                   : PortsAddMessage(result, first, PlumeCompileMessageCode::TypeMismatch, text,
                                     at);
    }

    return PortsAddMessage(result, first, PlumeCompileMessageCode::PortParameterUnbound, text, at);
}

} // namespace

Result<void> PlumeComposePorts(const PlumeSystemCompileRequest& request, NamePool& names,
                               PlumeCompiledSystem& result) noexcept {
    Array<PortsScript> scripts(PlumeCompilerAllocator());
    if (auto listed = PortsScripts(request, result, scripts); !listed) {
        return listed;
    }

    for (const PortsScript& at : scripts) {
        for (PlumeCompiledPort& port : at.script->ports) {
            if (port.kind != PlumeCompiledPortKind::Node) {
                continue;
            }

            if (port.owner == PlumePortOwnerKind::Request) {
                const bool system = at.emitter == PortsNoEmitter;
                port.owner = system ? PlumePortOwnerKind::System : PlumePortOwnerKind::Emitter;
                port.emitter = at.emitter;
            } else if (port.owner == PlumePortOwnerKind::StageEmitter) {
                port.owner = PlumePortOwnerKind::Emitter;
            }
        }
    }

    const usize first = result.messages.Size();
    for (const PortsScript& at : scripts) {
        for (const PlumeCompiledPort& port : at.script->ports) {
            if (port.kind != PlumeCompiledPortKind::Parameter) {
                continue;
            }

            if (auto checked = PortsCheckUser(request, names, port, at, first, result); !checked) {
                return checked;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeCopyPortBindings(const PlumeSystemCompileRequest& request, NamePool& names,
                                   PlumeCompiledSystem& result) noexcept {
    result.portBindings.Clear();
    Array<PortsScript> scripts(PlumeCompilerAllocator());
    if (auto listed = PortsScripts(request, result, scripts); !listed) {
        return listed;
    }

    bool any = false;
    for (const PortsScript& at : scripts) {
        any = any || !at.script->ports.IsEmpty();
    }

    if (!any) {
        return Result<void>::Success();
    }

    for (const PortsScript& at : scripts) {
        PlumeCompiledScriptPorts copy(PlumeCompilerAllocator());
        for (const PlumeCompiledPort& port : at.script->ports) {
            PlumeCompiledPortData data(PlumeCompilerAllocator());
            data.type = port.type;
            data.kind = port.kind;
            data.owner = port.owner;
            data.emitter = port.emitter;
            data.script = port.script;
            data.scriptVersion = port.scriptVersion;
            data.node = port.node;
            if (auto copied = PortsCopyName(names, port.name, data.name); !copied) {
                return copied;
            }

            if (auto copied = PortsCopyName(names, port.mapRead, data.mapRead); !copied) {
                return copied;
            }

            if (auto copied = PortsCopyName(names, port.sourceEmitter, data.sourceEmitter);
                !copied) {
                return copied;
            }

            for (const Name write : port.mapWrites) {
                String text(PlumeCompilerAllocator());
                if (auto copied = PortsCopyName(names, write, text); !copied) {
                    return copied;
                }

                if (!data.mapWrites.TryPushBack(Move(text))) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            if (!copy.ports.TryPushBack(Move(data))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        for (const PlumeCompiledExternal& external : at.script->externals) {
            PlumeCompiledExternalData data(PlumeCompilerAllocator());
            data.port = external.port;
            data.functionVersion = external.functionVersion;
            if (auto copied = PortsCopyName(names, external.function, data.function); !copied) {
                return copied;
            }

            for (const PlumePortSpecifierValue& specifier : external.specifiers) {
                PlumeCompiledSpecifierData pair(PlumeCompilerAllocator());
                if (auto copied = PortsCopyName(names, specifier.key, pair.key); !copied) {
                    return copied;
                }

                if (auto copied = PortsCopyName(names, specifier.value, pair.value); !copied) {
                    return copied;
                }

                if (!data.specifiers.TryPushBack(Move(pair))) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            if (!copy.externals.TryPushBack(Move(data))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (!result.portBindings.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
