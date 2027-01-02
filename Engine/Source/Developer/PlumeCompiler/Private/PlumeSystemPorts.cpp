#include "PlumeSystemPorts.h"
#include "PlumeCompilerAllocator.h"
#include "PlumeSystemCollections.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Plume/PlumeCompiledPortSourceData.h>
#include <Plume/PlumeInterpolatedSpawnMode.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/PlumeUserNamespace.h>

namespace rocks::detail {

namespace {

// 시스템 스크립트의 이미터 번호다(이미터 문맥 없음).
constexpr int32 PortsNoEmitter = -1;
// 시스템 스크립트 수다(형식 스크립트 0·1 — 시스템 생성·갱신).
constexpr usize PortsSystemScripts = 2;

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

        for (PlumeCompiledScript& simStage : emitter.simStageScripts) {
            if (!out.TryPushBack(PortsScript{&simStage, slot, id})) {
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

// 가변 핀 목록을 형식 값(이름 글, 타입 이름)으로 옮긴다(12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.3절).
Result<void> PortsCopyVariadic(NamePool& names, Span<const PlumeCompiledVariadicName> pins,
                               Array<PlumeCompiledVariadicPin>& out) noexcept {
    for (const PlumeCompiledVariadicName& pin : pins) {
        PlumeCompiledVariadicPin copy(PlumeCompilerAllocator());
        if (auto copied = PortsCopyName(names, pin.name, copy.name); !copied) {
            return copied;
        }

        if (!copy.type.TryAppend(PlumeTypeRegistry::Name(pin.type)) ||
            !out.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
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

// 컬렉션 메시지다(PortsAddMessage와 같은 한 번 규칙 — detail·suggestion을 담는다).
Result<void> PortsCollectionMessage(PlumeCompiledSystem& result, usize first,
                                    PlumeCompileMessageCode code, StringView subject,
                                    StringView messageDetail, StringView suggestion,
                                    const PortsScript& at) noexcept {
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
    if (!message.subject.TryAppend(subject) || !message.detail.TryAppend(messageDetail) ||
        !message.suggestion.TryAppend(suggestion) || !result.messages.TryPushBack(Move(message))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 찾은 컬렉션에 맞는 매개변수가 없다는 메시지다(subject 읽은 이름, detail 컬렉션 namespace,
// suggestion 포트 타입 이름 — 12.11.6절).
Result<void> PortsCollectionMissing(NamePool& names, PlumeCompiledSystem& result, usize first,
                                    StringView subject, const PlumeCollectionLookup& found,
                                    PlumeTypeId type, const PortsScript& at) noexcept {
    auto space = names.Acquire(found.collection.collectionNamespace);
    if (!space) {
        return Result<void>::Failure(space.Error());
    }

    return PortsCollectionMessage(result, first,
                                  PlumeCompileMessageCode::ParameterCollectionParameterMissing,
                                  subject, space.Value().View(), PlumeTypeRegistry::Name(type), at);
}

// 근원 풀이 이름의 할당 종류다(9.9.2절, Collection은 Docs/Design/Plume/12-GameplayIntegration/
// 12.11-Pu11a1CollectionCompile.ko.md 12.11.6절).
enum class PortsAssign : uint8 {
    None,
    User,
    Object,
    Collection,
};

// 묶음 압축 상태다.
enum class PortsVisit : uint8 {
    NotYet,
    OnPath,
    Done,
};

// 근원 풀이 이름 하나다(할당·묶음·막힘 — 9.9.2절). 번호는 모두 형식 스크립트 차례다.
struct PortsEntry {
    Name name;
    PortsAssign assign = PortsAssign::None;
    // User면 userParameters 번호, Object면 origin 원소의 스크립트·원소 번호다. Collection이면 쓰지
    // 않는다(원소마다 찾기로 매개변수를 다시 찾는다 — 찾기는 같은 답).
    usize decl = 0;
    usize script = 0;
    usize element = 0;
    // 묶음 name → target이 있으면 참이다. bindOrder는 묶음을 만든 차례, bindAt은 그 원소의
    // 스크립트다.
    bool bound = false;
    Name target;
    usize bindOrder = 0;
    usize bindAt = 0;
    bool blocked = false;
    PortsVisit visit = PortsVisit::NotYet;
    usize terminal = 0;
};

// 근원 하나다(User면 a = 선언 번호, Object면 a·b = origin 스크립트·원소 번호, Collection이면 a =
// 컬렉션 매개변수 표 번호).
struct PortsSourceKey {
    PortsAssign kind = PortsAssign::None;
    usize a = 0;
    usize b = 0;
};

// 형식 스크립트 차례에서 입자 생성은 같은 이미터 입자 갱신의 바로 앞 칸이다(9.9.4절).
constexpr usize PortsSpawnBeforeUpdate = 1;

// 인스턴스 이름공간 앞부분이다(9.14.4절 — System 이름공간 제한).
constexpr StringView PortsSystemPrefix = "System.";

// type이 flag를 켠 포트 class 타입인가(포트 타입이 아니면 거짓 — 9.14.4절).
bool PortsTypeHasFlag(PlumeTypeId type, PlumePortClassFlags flag) noexcept {
    const PlumePortClassDesc* desc = PlumePortRegistry::Find(type);
    return desc != nullptr && HasPlumePortClassFlag(desc->classFlags, flag);
}

// PortsFind의 "없음"이다.
constexpr usize PortsNoIndex = NumericLimits<usize>::Max();

// entries에서 name(대소문자 무시)의 항목 번호다. 없으면 PortsNoIndex다.
usize PortsFind(const Array<PortsEntry>& entries, Name name) noexcept {
    for (usize index = 0; index < entries.Size(); ++index) {
        if (entries[index].name == name) {
            return index;
        }
    }

    return PortsNoIndex;
}

// name의 항목 번호다(없으면 더한다 — 앞서 얻은 참조는 무효가 된다).
Result<usize> PortsEntryOf(Array<PortsEntry>& entries, Name name) noexcept {
    const usize found = PortsFind(entries, name);
    if (found != PortsNoIndex) {
        return Result<usize>::Success(found);
    }

    PortsEntry entry;
    entry.name = name;
    if (!entries.TryPushBack(Move(entry))) {
        return Result<usize>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<usize>::Success(entries.Size() - 1);
}

// subject 이름 글로 메시지 하나를 더한다(PortsAddMessage — 같은 이름·code는 한 번).
Result<void> PortsNameMessage(NamePool& names, PlumeCompiledSystem& result, usize first,
                              PlumeCompileMessageCode code, Name subject,
                              const PortsScript& at) noexcept {
    auto lease = names.Acquire(subject);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    return PortsAddMessage(result, first, code, lease.Value().View(), at);
}

// name 항목을 막고 code 메시지를 낸다(9.14.4절 — 막힌 이름은 뒤 포트 메시지를 내지 않는다, 9.9.2절
// 3단계). 이미 막힌 이름이면 아무 일도 없다.
Result<void> PortsBlockName(NamePool& names, PlumeCompiledSystem& result, usize first,
                            PlumeCompileMessageCode code, Name name, const PortsScript& at,
                            Array<PortsEntry>& entries) noexcept {
    auto index = PortsEntryOf(entries, name);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    PortsEntry& entry = entries[index.Value()];
    if (entry.blocked) {
        return Result<void>::Success();
    }

    entry.blocked = true;
    return PortsNameMessage(names, result, first, code, name, at);
}

// name이 System. 이름인가.
Result<bool> PortsIsSystemName(NamePool& names, Name name) noexcept {
    auto lease = names.Acquire(name);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    // 이름은 ASCII 대소문자를 무시해 비교한다(Name 규칙).
    const StringView text = lease.Value().View();
    return Result<bool>::Success(
        text.ByteCount() >= PortsSystemPrefix.ByteCount() &&
        EqualsIgnoringAsciiCase(text.SliceBytes(0, PortsSystemPrefix.ByteCount()),
                                PortsSystemPrefix));
}

// 9.14.4절 읽기 검사: System 이름공간을 받지 않는 class의 값을 System. 이름으로 읽는 Parameter
// 원소는 시스템·입자 스크립트 모두 PortNamespaceNotAllowed이고 그 이름을 막는다(자리는 읽은
// 스크립트 — UE는 그 타입의 System 변수를 아예 막는다).
Result<void> PortsCheckSystemReads(NamePool& names, Span<const PortsScript> scripts, usize first,
                                   PlumeCompiledSystem& result,
                                   Array<PortsEntry>& entries) noexcept {
    for (usize script = 0; script < scripts.Size(); ++script) {
        for (const PlumeCompiledPort& port : scripts[script].script->ports) {
            if (port.kind != PlumeCompiledPortKind::Parameter ||
                !PortsTypeHasFlag(port.type, PlumePortClassFlags::NoSystemParameter)) {
                continue;
            }

            auto system = PortsIsSystemName(names, port.mapRead);
            if (!system) {
                return Result<void>::Failure(system.Error());
            }

            if (!system.Value()) {
                continue;
            }

            if (auto blocked = PortsBlockName(names, result, first,
                                              PlumeCompileMessageCode::PortNamespaceNotAllowed,
                                              port.mapRead, scripts[script], entries);
                !blocked) {
                return blocked;
            }
        }
    }

    return Result<void>::Success();
}

// 9.9.2절 모으기 1–3: User 선언, 시스템 스크립트 원소의 mapWrites(형식 차례·쓴 차례). 겹침은
// PortParameterAssignedTwice(둘째 자리)이고 그 이름을 막는다. bindings는 묶음을 만든 차례다.
Result<void> PortsCollect(const PlumeSystemCompileRequest& request, NamePool& names,
                          Span<const PortsScript> scripts, usize first, PlumeCompiledSystem& result,
                          Array<PortsEntry>& entries, Array<usize>& bindings) noexcept {
    for (usize decl = 0; decl < request.userParameters.Size(); ++decl) {
        // User. 이름공간이 아닌 선언은 User 근원이 아니다(형식 PortSources의 User 근원 규칙 —
        // 9.9.2절). 그 이름을 읽는 원소는 시스템 스크립트 쓰기가 없으면 Unwritten이다.
        auto declName = names.Acquire(request.userParameters[decl].name);
        if (!declName) {
            return Result<void>::Failure(declName.Error());
        }

        if (!declName.Value().View().StartsWith(PlumeUserPrefix)) {
            continue;
        }

        // User 선언을 받지 않는 class 타입이면 읽지 않아도 오류다(선언이 컴포넌트 override 자리를
        // 만든다 — 9.14.4절, 자리는 시스템 생성).
        if (PortsTypeHasFlag(request.userParameters[decl].type,
                             PlumePortClassFlags::NoUserParameter)) {
            if (auto blocked = PortsBlockName(
                    names, result, first, PlumeCompileMessageCode::PortUserParameterNotAllowed,
                    request.userParameters[decl].name, scripts[0], entries);
                !blocked) {
                return blocked;
            }

            continue;
        }

        auto index = PortsEntryOf(entries, request.userParameters[decl].name);
        if (!index) {
            return Result<void>::Failure(index.Error());
        }

        // 겹친 선언은 요청 검사가 이미 Error로 냈다(처음 선언만 본다).
        PortsEntry& entry = entries[index.Value()];
        if (entry.assign == PortsAssign::None) {
            entry.assign = PortsAssign::User;
            entry.decl = decl;
        }
    }

    for (usize script = 0; script < PortsSystemScripts; ++script) {
        const Array<PlumeCompiledPort>& ports = scripts[script].script->ports;
        for (usize element = 0; element < ports.Size(); ++element) {
            const PlumeCompiledPort& port = ports[element];
            const bool node = port.kind == PlumeCompiledPortKind::Node;
            const bool noSystem =
                PortsTypeHasFlag(port.type, PlumePortClassFlags::NoSystemParameter);
            for (const Name write : port.mapWrites) {
                if (!node && write == port.mapRead) {
                    continue;
                }

                // System 이름공간을 받지 않는 class 값의 System. 쓰기다(9.14.4절 — 자리는 쓴
                // 스크립트).
                if (noSystem) {
                    auto system = PortsIsSystemName(names, write);
                    if (!system) {
                        return Result<void>::Failure(system.Error());
                    }

                    if (system.Value()) {
                        if (auto blocked =
                                PortsBlockName(names, result, first,
                                               PlumeCompileMessageCode::PortNamespaceNotAllowed,
                                               write, scripts[script], entries);
                            !blocked) {
                            return blocked;
                        }

                        continue;
                    }
                }

                auto index = PortsEntryOf(entries, write);
                if (!index) {
                    return Result<void>::Failure(index.Error());
                }

                PortsEntry& entry = entries[index.Value()];
                if (entry.blocked) {
                    continue;
                }

                const bool sameBinding = !node && entry.bound && entry.target == port.mapRead;
                if (sameBinding) {
                    continue;
                }

                if (entry.assign != PortsAssign::None || entry.bound) {
                    entry.blocked = true;
                    if (auto added =
                            PortsNameMessage(names, result, first,
                                             PlumeCompileMessageCode::PortParameterAssignedTwice,
                                             write, scripts[script]);
                        !added) {
                        return added;
                    }

                    continue;
                }

                if (node) {
                    entry.assign = PortsAssign::Object;
                    entry.script = script;
                    entry.element = element;
                    continue;
                }

                entry.bound = true;
                entry.target = port.mapRead;
                entry.bindOrder = bindings.Size();
                entry.bindAt = script;
                if (!bindings.TryPushBack(index.Value())) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }
    }

    // 컬렉션(12.11.6절): 모든 Parameter 원소의 읽은 이름 가운데 NPC. 이름은 처음 나올 때 할당
    // Collection이다. 찾지 못하면 메시지를 내고 그 이름을 막는다(막힌 이름은 뒤 메시지가 없다).
    for (usize script = 0; script < scripts.Size(); ++script) {
        for (const PlumeCompiledPort& port : scripts[script].script->ports) {
            if (port.kind != PlumeCompiledPortKind::Parameter) {
                continue;
            }

            auto lease = names.Acquire(port.mapRead);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            const StringView text = lease.Value().View();
            if (!IsPlumeCollectionName(text)) {
                continue;
            }

            auto index = PortsEntryOf(entries, port.mapRead);
            if (!index) {
                return Result<void>::Failure(index.Error());
            }

            PortsEntry& entry = entries[index.Value()];
            if (entry.blocked || entry.bound || entry.assign != PortsAssign::None) {
                continue;
            }

            auto found = LookupPlumeCollection(request.collections, names, text);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            const PlumeCollectionLookupStatus status = found.Value().status;
            if (status == PlumeCollectionLookupStatus::Found) {
                entry.assign = PortsAssign::Collection;
                continue;
            }

            entry.blocked = true;
            if (status == PlumeCollectionLookupStatus::ParameterMissing) {
                if (auto added = PortsCollectionMissing(names, result, first, text, found.Value(),
                                                        port.type, scripts[script]);
                    !added) {
                    return added;
                }

                continue;
            }

            if (auto added = PortsCollectionMessage(
                    result, first, PlumeCompileMessageCode::ParameterCollectionNotFound, text,
                    PlumeCollectionProblemDetail(status), StringView(), scripts[script]);
                !added) {
                return added;
            }
        }
    }

    return PortsCheckSystemReads(names, scripts, first, result, entries);
}

// 9.9.2절 모으기 4: 묶음마다 사슬 끝(terminal)을 정한다. 고리 하나에 PortParameterBindingCycle
// 하나(subject는 고리 안에서 묶음을 처음 만든 이름)이고, 고리와 고리·막힌 이름으로 들어가는 사슬의
// 이름은 막힌다.
Result<void> PortsCompress(NamePool& names, Span<const PortsScript> scripts, usize first,
                           PlumeCompiledSystem& result, Array<PortsEntry>& entries,
                           Span<const usize> bindings) noexcept {
    Array<usize> path(PlumeCompilerAllocator());
    for (const usize binding : bindings) {
        path.Clear();
        usize current = binding;
        usize terminal = binding;
        while (true) {
            const PortsEntry& entry = entries[current];
            if (entry.visit == PortsVisit::Done) {
                terminal = entry.terminal;
                break;
            }

            if (entry.blocked || !entry.bound) {
                terminal = current;
                break;
            }

            if (entry.visit == PortsVisit::OnPath) {
                usize start = 0;
                while (path[start] != current) {
                    ++start;
                }

                usize subject = current;
                for (usize step = start; step < path.Size(); ++step) {
                    if (entries[path[step]].bindOrder < entries[subject].bindOrder) {
                        subject = path[step];
                    }

                    entries[path[step]].blocked = true;
                }

                if (auto added = PortsNameMessage(
                        names, result, first, PlumeCompileMessageCode::PortParameterBindingCycle,
                        entries[subject].name, scripts[entries[subject].bindAt]);
                    !added) {
                    return added;
                }

                terminal = current;
                break;
            }

            if (!path.TryPushBack(current)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            entries[current].visit = PortsVisit::OnPath;
            const Name target = entry.target;
            auto next = PortsEntryOf(entries, target);
            if (!next) {
                return Result<void>::Failure(next.Error());
            }

            current = next.Value();
        }

        const bool blocked = entries[terminal].blocked;
        for (const usize step : path) {
            entries[step].visit = PortsVisit::Done;
            entries[step].terminal = terminal;
            entries[step].blocked = entries[step].blocked || blocked;
        }
    }

    return Result<void>::Success();
}

// 두 Node 원소의 origin 칸이 같은가(보간 생성 공유 — 9.9.2절).
bool PortsSameOrigin(const PlumeCompiledPort& left, const PlumeCompiledPort& right) noexcept {
    return left.owner == right.owner && left.emitter == right.emitter &&
           left.script == right.script && left.scriptVersion == right.scriptVersion &&
           left.node == right.node && left.sourceEmitter == right.sourceEmitter;
}

// Node 원소의 근원이다: 자기 자신, 또는 보간 생성 이미터의 입자 갱신이면 origin 칸이 같은 첫 입자
// 생성 Node 원소(입자 생성 스크립트는 형식 차례로 바로 앞이다).
PortsSourceKey PortsNodeSource(const PlumeSystemCompileRequest& request,
                               Span<const PortsScript> scripts, usize script,
                               usize element) noexcept {
    const PortsScript& at = scripts[script];
    const PlumeCompiledPort& port = at.script->ports[element];
    const bool interpolated = at.emitter != PortsNoEmitter &&
                              at.script->role == PlumeScriptRole::ParticleUpdate &&
                              request.emitters[static_cast<usize>(at.emitter)].interpolatedSpawn !=
                                  PlumeInterpolatedSpawnMode::NoInterpolation;
    if (interpolated) {
        const usize spawn = script - PortsSpawnBeforeUpdate;
        const Array<PlumeCompiledPort>& spawnPorts = scripts[spawn].script->ports;
        for (usize index = 0; index < spawnPorts.Size(); ++index) {
            if (spawnPorts[index].kind == PlumeCompiledPortKind::Node &&
                PortsSameOrigin(spawnPorts[index], port)) {
                return PortsSourceKey{PortsAssign::Object, spawn, index};
            }
        }
    }

    return PortsSourceKey{PortsAssign::Object, script, element};
}

// Parameter 원소의 근원이다(9.9.2절 원소마다). 근원이 없으면 found가 거짓이다(메시지는 여기나
// 모으기·압축이 낸다).
Result<void> PortsParameterSource(const PlumeSystemCompileRequest& request, NamePool& names,
                                  Span<const PortsScript> scripts, usize script,
                                  const PlumeCompiledPort& port, usize first,
                                  const Array<PortsEntry>& entries, PlumeCompiledSystem& result,
                                  PortsSourceKey& out, bool& found) noexcept {
    found = false;
    const usize read = PortsFind(entries, port.mapRead);
    // 막힌 이름(겹침·고리 — 메시지는 모으기·압축이 냈다)은 terminal을 보기 전에 끝낸다(막힌 묶음은
    // terminal이 정해지지 않았을 수 있다).
    if (read != PortsNoIndex && entries[read].blocked) {
        return Result<void>::Success();
    }

    usize resolved = read;
    if (read != PortsNoIndex && entries[read].bound) {
        resolved = entries[read].terminal;
    }

    if (resolved != PortsNoIndex && entries[resolved].blocked) {
        return Result<void>::Success();
    }

    const PortsScript& at = scripts[script];
    const Name subject = resolved == PortsNoIndex ? port.mapRead : entries[resolved].name;
    const PortsAssign assign =
        resolved == PortsNoIndex ? PortsAssign::None : entries[resolved].assign;
    if (assign == PortsAssign::None) {
        auto lease = names.Acquire(subject);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const StringView text = lease.Value().View();
        const PlumeCompileMessageCode code = text.StartsWith(PlumeUserPrefix)
                                                 ? PlumeCompileMessageCode::PortParameterUnbound
                                                 : PlumeCompileMessageCode::PortParameterUnwritten;
        return PortsAddMessage(result, first, code, text, at);
    }

    const PortsEntry& entry = entries[resolved];
    if (assign == PortsAssign::Collection) {
        auto lease = names.Acquire(entry.name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto collection = LookupPlumeCollection(request.collections, names, lease.Value().View());
        if (!collection) {
            return Result<void>::Failure(collection.Error());
        }

        if (collection.Value().status != PlumeCollectionLookupStatus::Found) {
            // 모으기가 찾았던 이름이다 — 찾기의 같은 답 계약을 어겼다.
            return PortsAddMessage(result, first, PlumeCompileMessageCode::InternalError,
                                   lease.Value().View(), at);
        }

        if (collection.Value().parameter->type != port.type) {
            return PortsCollectionMissing(names, result, first, lease.Value().View(),
                                          collection.Value(), port.type, at);
        }

        auto index = AddPlumeCollectionParameter(names, collection.Value(), result);
        if (!index) {
            return Result<void>::Failure(index.Error());
        }

        out = PortsSourceKey{assign, static_cast<usize>(index.Value()), 0};
        found = true;
        return Result<void>::Success();
    }

    const PlumeTypeId type = assign == PortsAssign::User
                                 ? request.userParameters[entry.decl].type
                                 : scripts[entry.script].script->ports[entry.element].type;
    if (type != port.type) {
        return PortsNameMessage(names, result, first, PlumeCompileMessageCode::TypeMismatch,
                                subject, at);
    }

    out = assign == PortsAssign::User ? PortsSourceKey{assign, entry.decl, 0}
                                      : PortsSourceKey{assign, entry.script, entry.element};
    found = true;
    return Result<void>::Success();
}

// 근원 하나를 portSources 꼴로 더한다(이름은 글 사본).
Result<void> PortsAddSource(const PlumeSystemCompileRequest& request, NamePool& names,
                            Span<const PortsScript> scripts, const PortsSourceKey& key,
                            PlumeCompiledSystem& result) noexcept {
    PlumeCompiledPortSourceData data(PlumeCompilerAllocator());
    if (key.kind == PortsAssign::Collection) {
        const PlumeCompiledCollectionParameterData& parameter = result.collectionParameters[key.a];
        data.kind = PlumePortSourceKind::Collection;
        data.type = parameter.type;
        if (!data.name.TryAppend(parameter.name.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    } else if (key.kind == PortsAssign::User) {
        const PlumeUserParameterDecl& decl = request.userParameters[key.a];
        data.kind = PlumePortSourceKind::User;
        data.type = decl.type;
        if (auto copied = PortsCopyName(names, decl.name, data.name); !copied) {
            return copied;
        }
    } else {
        const PlumeCompiledPort& origin = scripts[key.a].script->ports[key.b];
        data.kind = PlumePortSourceKind::Object;
        data.type = origin.type;
        data.script = static_cast<int32>(key.a);
        data.element = static_cast<int32>(key.b);
        if (!origin.mapWrites.IsEmpty()) {
            if (auto copied = PortsCopyName(names, origin.mapWrites[0], data.name); !copied) {
                return copied;
            }
        }
    }

    return result.portSources.TryPushBack(Move(data))
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::OutOfMemory);
}

// 9.9.2절 근원 풀이 전체다: 모으기·압축·원소마다·근원 차례(처음 쓰인 차례).
Result<void> PortsResolveSources(const PlumeSystemCompileRequest& request, NamePool& names,
                                 Span<const PortsScript> scripts,
                                 PlumeCompiledSystem& result) noexcept {
    const usize first = result.messages.Size();
    Array<PortsEntry> entries(PlumeCompilerAllocator());
    Array<usize> bindings(PlumeCompilerAllocator());
    if (auto collected = PortsCollect(request, names, scripts, first, result, entries, bindings);
        !collected) {
        return collected;
    }

    if (auto compressed = PortsCompress(names, scripts, first, result, entries, bindings.View());
        !compressed) {
        return compressed;
    }

    Array<PortsSourceKey> keys(PlumeCompilerAllocator());
    for (usize script = 0; script < scripts.Size(); ++script) {
        Array<PlumeCompiledPort>& ports = scripts[script].script->ports;
        for (usize element = 0; element < ports.Size(); ++element) {
            PlumeCompiledPort& port = ports[element];
            PortsSourceKey key;
            if (port.kind == PlumeCompiledPortKind::Node) {
                key = PortsNodeSource(request, scripts, script, element);
            } else {
                bool found = false;
                if (auto resolved = PortsParameterSource(request, names, scripts, script, port,
                                                         first, entries, result, key, found);
                    !resolved) {
                    return resolved;
                }

                if (!found) {
                    continue;
                }
            }

            usize number = 0;
            while (number < keys.Size() && (keys[number].kind != key.kind ||
                                            keys[number].a != key.a || keys[number].b != key.b)) {
                ++number;
            }

            if (number == keys.Size()) {
                if (!keys.TryPushBack(key)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                if (auto added = PortsAddSource(request, names, scripts, key, result); !added) {
                    return added;
                }
            }

            port.source = static_cast<uint32>(number);
        }
    }

    return Result<void>::Success();
}

// 앞 단계에 Error가 있는가(그러면 풀이하지 않는다 — 실패한 스크립트의 빠진 쓰기가 잇따른
// 메시지를 내지 않게).
bool PortsHasErrors(const PlumeCompiledSystem& result) noexcept {
    for (const PlumeCompileMessage& message : result.messages) {
        if (message.severity == PlumeCompileSeverity::Error) {
            return true;
        }
    }

    return false;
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

    result.portSources.Clear();
    if (PortsHasErrors(result)) {
        return Result<void>::Success();
    }

    return PortsResolveSources(request, names, scripts.View(), result);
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
            data.source = port.source;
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

            // 가변 핀(12.15.3절): 이름 글과 타입 이름.
            if (auto copied =
                    PortsCopyVariadic(names, external.variadicInputs.View(), data.variadicInputs);
                !copied) {
                return copied;
            }

            if (auto copied =
                    PortsCopyVariadic(names, external.variadicOutputs.View(), data.variadicOutputs);
                !copied) {
                return copied;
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
