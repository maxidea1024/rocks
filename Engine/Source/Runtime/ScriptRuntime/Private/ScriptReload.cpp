#include <ScriptRuntime/ScriptRuntime.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Platform/Memory.h>
#include "ScriptClasses.h"
#include "ScriptTraceRecorder.h"

// R1 본문 교체 reload다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.4절 a-D1–a-D5·a-D8): 새
// 프로그램의 바뀐 모듈과 그 import 폐포를 새 revision으로 링크해 VM에 한 번에 적용하고, 클래스
// 기록을 새 revision으로 옮긴다.
namespace rocks {

namespace {

constexpr LogCategory LogScriptReload{"ScriptRuntime"};

Result<void> ReloadAppendBytes(Array<uint8>& out, const void* bytes, usize count) noexcept {
    return out.TryAppend(Span<const uint8>(static_cast<const uint8*>(bytes), count));
}

Result<void> ReloadAppendId(Array<uint8>& out, const sparks::BytecodeStableId& id) noexcept {
    if (auto high = ReloadAppendBytes(out, &id.high, sizeof(id.high)); !high) {
        return high;
    }

    return ReloadAppendBytes(out, &id.low, sizeof(id.low));
}

// 함수 index의 본문 hash(없으면 0 hash)를 더한다.
Result<void> ReloadAppendBody(Array<uint8>& out, const sparks::BytecodeModule& module,
                              uint32 function) noexcept {
    static constexpr uint8 NoBody[sparks::BytecodeHashBytes] = {};
    const uint8* hash =
        function < module.functions.Size() ? module.functions[function].bodyHash : NoBody;
    return ReloadAppendBytes(out, hash, sparks::BytecodeHashBytes);
}

// 문자열 번호의 글자를 길이와 함께 더한다(없으면 길이 0).
Result<void> ReloadAppendString(Array<uint8>& out, const sparks::BytecodeModule& module,
                                uint32 index) noexcept {
    const StringView text = index != sparks::NoBytecodeIndex ? module.String(index) : StringView();
    const uint32 bytes = static_cast<uint32>(text.ByteCount());
    if (auto counted = ReloadAppendBytes(out, &bytes, sizeof(bytes)); !counted) {
        return counted;
    }

    return ReloadAppendBytes(out, text.Data(), bytes);
}

// 선언 Sparks struct·enum 하나의 서명을 더한다(TypeId·종류·기본값 본문 hash·멤버 — 이름·
// bank·slot·위치·타입 표기·ID·대상). 바뀌면 enum·struct revision이 필요하다(28장 32.13절 b4).
Result<void> ReloadAppendTypeSignature(Array<uint8>& out, const sparks::BytecodeModule& module,
                                       const sparks::BytecodeType& type) noexcept {
    const uint8 kind = static_cast<uint8>(type.kind);
    if (auto id = ReloadAppendId(out, type.id); !id) {
        return id;
    }

    if (auto added = ReloadAppendBytes(out, &kind, sizeof(kind)); !added) {
        return added;
    }

    if (auto body = ReloadAppendBody(out, module, type.defaultFunction); !body) {
        return body;
    }

    if (auto counted = ReloadAppendBytes(out, &type.fieldCount, sizeof(type.fieldCount));
        !counted) {
        return counted;
    }

    for (uint32 at = type.firstField; at < type.firstField + type.fieldCount; ++at) {
        const sparks::BytecodeTypeField& field = module.typeFields[at];
        const uint8 shape[] = {field.bank, field.slots, field.flags};
        if (auto name = ReloadAppendString(out, module, field.name); !name) {
            return name;
        }

        if (auto added = ReloadAppendBytes(out, shape, sizeof(shape)); !added) {
            return added;
        }

        if (auto added = ReloadAppendBytes(out, &field.offset, sizeof(field.offset)); !added) {
            return added;
        }

        if (auto written = ReloadAppendString(out, module, field.type); !written) {
            return written;
        }

        if (auto id = ReloadAppendId(out, field.id); !id) {
            return id;
        }

        if (auto target = ReloadAppendId(out, field.targetId); !target) {
            return target;
        }

        if (auto target = ReloadAppendId(out, field.valueTargetId); !target) {
            return target;
        }
    }

    return Result<void>::Success();
}

StringView ReloadModulePath(const sparks::BytecodeModule& module) noexcept {
    return module.path != sparks::NoBytecodeIndex ? module.String(module.path) : StringView();
}

// part를 total에 더한다(공유 요청의 runtime 합계 — 32.22절 b5-D3). Start 다시 부르기 오류는 첫
// 것이다.
void ReloadAddReport(ScriptReloadReport& total, const ScriptReloadReport& part) noexcept {
    total.modules += part.modules;
    total.released += part.released;
    total.typeRevisions += part.typeRevisions;
    total.addedClasses += part.addedClasses;
    total.removedClasses += part.removedClasses;
    total.replacedObjects += part.replacedObjects;
    total.pendingReplacements += part.pendingReplacements;
    sparks::VmReloadReport& vm = total.vm;
    vm.modules += part.vm.modules;
    vm.classes += part.vm.classes;
    vm.instances += part.vm.instances;
    vm.moved += part.vm.moved;
    vm.defaulted += part.vm.defaulted;
    vm.lost += part.vm.lost;
    vm.converted += part.vm.converted;
    vm.removed += part.vm.removed;
    vm.cancelled += part.vm.cancelled;
    vm.restarted += part.vm.restarted;
    vm.previous += part.vm.previous;
    if (vm.restartError == ErrorCode::None) {
        vm.restartError = part.vm.restartError;
    }
}

// module이 path 모듈의 함수를 import하는지다(`<import 경로>:Owner.Name` 참조).
bool ReloadImportsPath(const sparks::BytecodeModule& module, StringView path) noexcept {
    for (const sparks::BytecodeRef& ref : module.refs) {
        if (ref.kind != sparks::BytecodeRefKind::ImportedFunction) {
            continue;
        }

        const StringView name = module.String(ref.name);
        if (name.ByteCount() > path.ByteCount() && name.StartsWith(path) &&
            name.Data()[path.ByteCount()] == ':') {
            return true;
        }
    }

    return false;
}

// 새 revision이 지금 모듈과 다른 bytecode인지다(a-D1 — 원문 content hash 또는 함수 본문 hash가
// 다르다: 원문이 같아도 다른 모듈의 상수를 접은 본문은 바뀐다, SparksBytecode 6.2절 재컴파일 범위).
// 같은 객체는 바뀌지 않았다.
bool ReloadBytecodeChanged(const sparks::BytecodeModule& now,
                           const sparks::BytecodeModule& next) noexcept {
    if (&now == &next) {
        return false;
    }

    if (!platform::MemoryEquals(now.contentHash, next.contentHash, sparks::BytecodeHashBytes) ||
        now.functions.Size() != next.functions.Size()) {
        return true;
    }

    for (usize at = 0; at < now.functions.Size(); ++at) {
        if (now.String(now.functions[at].name) != next.String(next.functions[at].name) ||
            !platform::MemoryEquals(now.functions[at].bodyHash, next.functions[at].bodyHash,
                                    sparks::BytecodeHashBytes)) {
            return true;
        }
    }

    return false;
}

} // namespace

namespace detail {

Result<void> RegistrationSignature(const sparks::BytecodeModule& module,
                                   Array<uint8>& out) noexcept {
    out.Clear();
    if (auto interface = ReloadAppendBytes(out, module.interfaceHash, sparks::BytecodeHashBytes);
        !interface) {
        return interface;
    }

    for (const sparks::BytecodeClass& entry : module.classes) {
        const uint32 hooks = entry.hookCount;
        if (auto id = ReloadAppendId(out, entry.id); !id) {
            return id;
        }

        if (auto counted = ReloadAppendBytes(out, &hooks, sizeof(hooks)); !counted) {
            return counted;
        }

        // hook 모양(종류·Tick 설정·재진입)은 엔진 등록(수명 비트·Tick 기본값)에 들어간다 —
        // handler는 VM 연결이라 넣지 않는다(LC7b가 다시 푼다).
        for (uint32 at = entry.firstHook; at < entry.firstHook + entry.hookCount; ++at) {
            const sparks::BytecodeHook& hook = module.hooks[at];
            const uint8 shape[] = {static_cast<uint8>(hook.kind), hook.tickFlags,
                                   static_cast<uint8>(hook.tickPhase),
                                   static_cast<uint8>(hook.reentry)};
            if (auto added = ReloadAppendBytes(out, shape, sizeof(shape)); !added) {
                return added;
            }

            if (auto added = ReloadAppendBytes(out, &hook.tickInterval, sizeof(hook.tickInterval));
                !added) {
                return added;
            }

            if (auto added = ReloadAppendBytes(out, &hook.tickPriority, sizeof(hook.tickPriority));
                !added) {
                return added;
            }
        }

        if (auto body = ReloadAppendBody(out, module, entry.initializer); !body) {
            return body;
        }
    }

    for (const sparks::BytecodeType& type : module.types) {
        if ((type.flags & sparks::BytecodeTypeDeclared) == 0) {
            continue;
        }

        if (auto added = ReloadAppendTypeSignature(out, module, type); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendDeclaredTypeSignature(Array<uint8>& out, const sparks::BytecodeModule& module,
                                         const sparks::BytecodeType& type) noexcept {
    return ReloadAppendTypeSignature(out, module, type);
}

} // namespace detail

uint32 ScriptRuntime::ReleaseRetired() noexcept {
    uint32 released = 0;
    for (usize at = retired_.Size(); at > 0; --at) {
        const sparks::VmLinkedModule* old = retired_[at - 1].Get();
        // 클래스 기록의 캡처가 그 revision의 component 초안을 가리키면 둔다(초안 있는 캡처는 R1이
        // 다시 만들지 않는다).
        bool held = false;
        for (const UniquePtr<detail::ScriptClassRecord>& record : classes_) {
            held = held || record->module == old;
            for (const sparks::VmComponentDraft& draft : record->initial.components) {
                held = held || draft.module == old;
            }
        }

        if (held || session_.References(*old)) {
            continue;
        }

        if (trace_) {
            trace_->ForgetModule(*old);
        }

        static_cast<void>(retired_.TryRemoveAt(at - 1));
        ++released;
    }

    return released;
}

Result<ScriptReloadReport>
ScriptRuntime::ReloadModules(Span<const sparks::BytecodeModule* const> modules,
                             sparks::VmReloadExecutions executions,
                             StringBuilderBase& reason) noexcept {
    return ReloadModulesIn(modules, executions, reason, nullptr);
}

Result<ScriptReloadReport>
ScriptRuntime::ReloadModulesIn(Span<const sparks::BytecodeModule* const> modules,
                               sparks::VmReloadExecutions executions, StringBuilderBase& reason,
                               const detail::ScriptReloadStep* step) noexcept {
    using Out = Result<ScriptReloadReport>;
    // 공유 요청은 거부를 한 번 남긴다(ScriptTypeShare::ReloadModules — 32.22절 b5-D3).
    const auto refuse = [&](ErrorCode error) noexcept {
        if (step == nullptr) {
            Log::Error(LogScriptReload,
                       "Sparks reload rejected ({Error}): {Reason}; previous revision kept",
                       ErrorCodeName(error), reason.View());
        }

        return Out::Failure(error);
    };
    if (session_.Running() || InEntry()) {
        reason.Append("the reload ran inside a script execution");
        return refuse(ErrorCode::WrongContext);
    }

    // 경로마다 지금 모듈을 찾는다(a-D1 — 경로 집합이 같아야 한다).
    const usize count = modules_.Size();
    if (modules.Size() != count) {
        reason.AppendFormat("the module list changed ({} modules now, {} requested)", count,
                            modules.Size());
        return refuse(ErrorCode::InvalidArgument);
    }

    Array<usize> next(*allocator_); // 지금 모듈 번호마다 요청 번호
    Array<uint8> bundle(*allocator_);
    if (!next.TryResize(count) || !bundle.TryResize(count)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < count; ++at) {
        const StringView path = ReloadModulePath(modules_[at]->Module());
        bool found = false;
        for (usize asked = 0; asked < modules.Size() && !path.IsEmpty(); ++asked) {
            if (modules[asked] != nullptr && ReloadModulePath(*modules[asked]) == path) {
                found = !found;
                next[at] = asked;
            }
        }

        if (!found) {
            reason.AppendFormat("the module list changed (module '{}' is missing, repeated or has "
                                "no path)",
                                path);
            return refuse(ErrorCode::InvalidArgument);
        }

        bundle[at] = ReloadBytecodeChanged(modules_[at]->Module(), *modules[next[at]]) ? 1 : 0;
    }

    // 묶음 모듈을 (전이적으로) import하는 모듈도 묶음이다(VM LC7c2b).
    for (bool grew = true; grew;) {
        grew = false;
        for (usize at = 0; at < count; ++at) {
            for (usize other = 0; bundle[at] == 0 && other < count; ++other) {
                if (bundle[other] != 0 &&
                    ReloadImportsPath(*modules[next[at]],
                                      ReloadModulePath(modules_[other]->Module()))) {
                    bundle[at] = 1;
                    grew = true;
                }
            }
        }
    }

    ScriptReloadReport report;
    // R1·R2 판정(a-D2·b-D2): 등록 서명(선언 enum·struct 포함)이 다른 모듈은 R2다.
    Array<uint8> before(*allocator_);
    Array<uint8> after(*allocator_);
    Array<uint8> r2(*allocator_);
    bool anyR2 = false;
    if (!r2.TryResize(count)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < count; ++at) {
        r2[at] = 0;
        if (bundle[at] == 0) {
            continue;
        }

        ++report.modules;
        if (!detail::RegistrationSignature(modules_[at]->Module(), before) ||
            !detail::RegistrationSignature(*modules[next[at]], after)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        if (before.Size() == after.Size() &&
            platform::MemoryEquals(before.Data(), after.Data(), before.Size())) {
            continue;
        }

        // 선언 enum·struct 변경도 R2다(32.13절 — ReloadClasses가 값 타입을 먼저 준비한다).
        r2[at] = 1;
        anyR2 = true;
    }

    if (report.modules == 0) {
        // 바뀐 것이 없어도 사슬의 다음 runtime을 reload한다(32.22절 b5-D3).
        if (step != nullptr) {
            const ErrorCode next = ProceedReload(const_cast<detail::ScriptReloadStep*>(step));
            if (next != ErrorCode::None) {
                return Out::Failure(next);
            }

            step->chain->reports[step->index] = report;
        }

        return Out::Success(report);
    }

    // 새 revision 링크(a-D4 1) — 실패하면 더한 host 묶음을 자른다.
    const usize bindings = host_.BindingCount();
    Array<UniquePtr<sparks::VmLinkedModule>> fresh(*allocator_);
    Array<sparks::VmLinkedModule*> linking(*allocator_);
    Array<sparks::VmLinkedModule*> linkedFor(*allocator_); // 지금 모듈 번호마다 새 revision
    Array<const sparks::VmLinkedModule*> targets(*allocator_);
    Array<sparks::VmReloadModule> pairs(*allocator_);
    const auto fail = [&](ErrorCode error) noexcept {
        fresh.Clear();
        host_.TruncateBindings(bindings);
        return refuse(error);
    };
    if (!fresh.TryReserve(report.modules) || !linking.TryReserve(report.modules) ||
        !targets.TryReserve(count) || !pairs.TryReserve(report.modules) ||
        !linkedFor.TryResize(count)) {
        fresh.Clear();
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < count; ++at) {
        linkedFor[at] = nullptr;
        if (bundle[at] == 0) {
            static_cast<void>(targets.TryPushBack(modules_[at].Get()));
            continue;
        }

        auto linked = UniquePtr<sparks::VmLinkedModule>::TryMake(*allocator_, *allocator_);
        if (!linked) {
            return fail(linked.Error());
        }

        if (auto bound = sparks::LinkModule(*modules[next[at]], &host_, *linked.Value(), reason);
            !bound) {
            return fail(bound.Error());
        }

        linkedFor[at] = linked.Value().Get();
        static_cast<void>(linking.TryPushBack(linked.Value().Get()));
        static_cast<void>(
            pairs.TryPushBack(sparks::VmReloadModule{modules_[at].Get(), linked.Value().Get()}));
        static_cast<void>(fresh.TryPushBack(Move(linked.Value())));
    }

    if (auto resolved = sparks::LinkImports(linking.View(), targets.View(), reason); !resolved) {
        return fail(resolved.Error());
    }

    if (!retired_.TryReserve(retired_.Size() + report.modules)) {
        return fail(ErrorCode::OutOfMemory);
    }

    // 공유 요청이면 모듈마다 합류인지다(32.22절 b5-D3 — 사슬 앞 runtime이 같은 경로를 넣었으면 그
    // runtime이 lead라 TypeRegistry를 바꾼다).
    Array<uint8> joins(*allocator_);
    if (step != nullptr) {
        if (!joins.TryResize(count)) {
            return fail(ErrorCode::OutOfMemory);
        }

        for (usize at = 0; at < count; ++at) {
            const StringView path = ReloadModulePath(modules_[at]->Module());
            joins[at] = 0;
            for (usize before = 0; before < step->index; ++before) {
                for (const UniquePtr<sparks::VmLinkedModule>& other :
                     step->chain->runtimes[before]->modules_) {
                    if (ReloadModulePath(other->Module()) == path) {
                        joins[at] = 1;
                    }
                }
            }
        }
    }

    if (anyR2) {
        // R2(32.7절 b-D4·b-D5): 클래스 준비·VM 계획·TypeRegistry·VM 적용·기록 교체.
        if (auto classes = ReloadClasses(r2.View(), linkedFor.View(), pairs.View(), executions,
                                         report, reason, step, joins.View());
            !classes) {
            return fail(classes.Error());
        }
    } else {
        // VM 계획·적용(a-D4 2). 공유 요청이면 진행 문이 다음 runtime을 reload한다(b5-D3).
        sparks::VmReloadPlan plan(*allocator_);
        if (auto planned = session_.PlanReload(pairs.View(), executions, plan, reason); !planned) {
            return fail(planned.Error());
        }

        sparks::VmReloadGate gate;
        if (step != nullptr) {
            gate.proceed = &ScriptRuntime::ProceedReload;
            gate.context = const_cast<detail::ScriptReloadStep*>(step);
        }

        auto applied = session_.ApplyReload(plan, gate);
        if (!applied) {
            if (reason.View().IsEmpty()) {
                reason.Append("the VM could not apply the reload");
            }

            return fail(applied.Error());
        }

        report.vm = applied.Value();
    }

    // 확정(a-D4 3): 클래스 기록과 모듈 표를 새 revision으로 옮긴다.
    usize made = 0;
    for (usize at = 0; at < count; ++at) {
        if (bundle[at] == 0) {
            continue;
        }

        sparks::VmLinkedModule* now = fresh[made++].Get();
        const sparks::BytecodeModule& bytecode = now->Module();
        for (const UniquePtr<detail::ScriptClassRecord>& record : classes_) {
            if (record->module != modules_[at].Get()) {
                continue;
            }

            const StringView name = record->module->Module().String(
                record->module->Module().classes[record->classIndex].name);
            for (uint32 index = 0; index < bytecode.classes.Size(); ++index) {
                if (bytecode.String(bytecode.classes[index].name) == name) {
                    record->classIndex = index;
                }
            }

            record->module = now;
        }

        static_cast<void>(retired_.TryPushBack(Move(modules_[at]))); // 예약했다
        modules_[at] = Move(fresh[made - 1]);
    }

    // 초기값 캡처의 대상을 새 revision으로 옮긴다(a-D5): R1은 클래스 배치와 `$init` 본문이 같고
    // 필드 초기값은 상수식이라 캡처한 값도 같다. component 초안은 옛 revision의 참조
    // 번호를 쥐므로 그 revision은 기록이 쥔다(ReleaseRetired).
    for (const UniquePtr<detail::ScriptClassRecord>& record : classes_) {
        if (record->captured && record->initial.module != nullptr) {
            record->initial.module = record->module;
            record->initial.classIndex = record->classIndex;
        }
    }

    // 공유 요청은 모든 runtime이 확정한 뒤 끝 정리와 로그를 한 번에 한다(32.22절 b5-D3 — 옛
    // revision이 다른 runtime의 기록을 함수표 context로 쥘 수 있다).
    if (step != nullptr) {
        step->chain->reports[step->index] = report;
        return Out::Success(report);
    }

    SettleReload(report, anyR2);
    Log::Info(LogScriptReload,
              "Sparks reload applied: {Modules} modules, {Instances} instances, {Cancelled} "
              "cancelled executions, {Restarted} restarted starts, {Revisions} class revisions, "
              "{Added} added and {Removed} removed classes, {Replaced} objects replaced, "
              "{Pending} pending, {Converted} fields converted, {Lost} fields lost",
              report.modules, report.vm.instances, report.vm.cancelled, report.vm.restarted,
              report.typeRevisions, report.addedClasses, report.removedClasses,
              report.replacedObjects, report.pendingReplacements, report.vm.converted,
              report.vm.lost);
    return Out::Success(report);
}

void ScriptRuntime::SettleReload(ScriptReloadReport& report, bool revised) noexcept {
    report.released = ReleaseRetired();
    // 옛 TypeSchema revision을 회수하고 그 기록을 놓는다(b-D6).
    if (revised) {
        static_cast<void>(types_->CollectRetired());
        ReleaseRetiredClasses();
        ReleaseRetiredValues();
    }

    // Tick 중지가 풀린 instance를 알린다(a-D7 — World가 외부 Tick을 되살린다).
    NotifyTickStates();
    // Start가 없어져 실행이 취소된 객체의 Start를 끝낸다(32.9절 b2-D4 — 엔진 Start 보류가 풀린다).
    SettleStarts();
}

ErrorCode ScriptRuntime::ProceedReload(void* context) noexcept {
    const detail::ScriptReloadStep& step = *static_cast<const detail::ScriptReloadStep*>(context);
    detail::ScriptReloadChain& chain = *step.chain;
    const usize next = step.index + 1;
    if (next >= chain.runtimes.Size()) {
        return ErrorCode::None;
    }

    const detail::ScriptReloadStep inner{&chain, next};
    const usize first = chain.starts[next];
    auto reloaded = chain.runtimes[next]->ReloadModulesIn(
        chain.modules.View().Slice(first, chain.starts[next + 1] - first), chain.executions,
        *chain.reason, &inner);
    return reloaded ? ErrorCode::None : reloaded.Error();
}

Result<ScriptReloadReport>
ScriptTypeShare::ReloadModules(Span<const sparks::BytecodeModule* const> program,
                               sparks::VmReloadExecutions executions,
                               StringBuilderBase& reason) noexcept {
    using Out = Result<ScriptReloadReport>;
    const auto refuse = [&](ErrorCode error) noexcept {
        Log::Error(LogScriptReload,
                   "Sparks shared reload rejected ({Error}): {Reason}; every runtime keeps its "
                   "previous revision",
                   ErrorCodeName(error), reason.View());
        return Out::Failure(error);
    };
    // 자리 순 runtime과 runtime마다 자기 경로의 모듈이다(b5-D1 — 경로 집합이 같아야 한다).
    Array<ScriptRuntime*> runtimes(*allocator_);
    detail::ScriptReloadChain chain(*allocator_);
    Array<uint8> used(*allocator_);
    if (!runtimes.TryReserve(runtimes_) || !chain.starts.TryReserve(usize(runtimes_) + 1) ||
        !chain.reports.TryResize(runtimes_) || !used.TryResize(program.Size())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (usize asked = 0; asked < program.Size(); ++asked) {
        used[asked] = 0;
    }

    for (const Slot& slot : slots_) {
        ScriptRuntime* const runtime = slot.runtime;
        if (runtime == nullptr) {
            continue;
        }

        if (runtime->session_.Running() || runtime->InEntry()) {
            reason.Append("the reload ran inside a script execution");
            return refuse(ErrorCode::WrongContext);
        }

        static_cast<void>(runtimes.TryPushBack(runtime));                  // 예약했다
        static_cast<void>(chain.starts.TryPushBack(chain.modules.Size())); // 예약했다
        for (const UniquePtr<sparks::VmLinkedModule>& module : runtime->modules_) {
            const StringView path = ReloadModulePath(module->Module());
            usize found = 0;
            usize match = 0;
            for (usize asked = 0; asked < program.Size() && !path.IsEmpty(); ++asked) {
                if (program[asked] != nullptr && ReloadModulePath(*program[asked]) == path) {
                    ++found;
                    match = asked;
                }
            }

            if (found != 1) {
                reason.AppendFormat("the module list changed (module '{}' is missing, repeated or "
                                    "has no path)",
                                    path);
                return refuse(ErrorCode::InvalidArgument);
            }

            if (!chain.modules.TryPushBack(program[match])) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }

            used[match] = 1;
        }
    }

    static_cast<void>(chain.starts.TryPushBack(chain.modules.Size())); // 예약했다
    for (usize asked = 0; asked < program.Size(); ++asked) {
        if (used[asked] == 0) {
            reason.AppendFormat("the module list changed (module '{}' is loaded by no runtime)",
                                program[asked] != nullptr ? ReloadModulePath(*program[asked])
                                                          : StringView());
            return refuse(ErrorCode::InvalidArgument);
        }
    }

    ScriptReloadReport total;
    if (runtimes.IsEmpty()) {
        return Out::Success(total);
    }

    chain.runtimes = runtimes.View();
    chain.executions = executions;
    chain.reason = &reason;
    // 첫 runtime부터 사슬로 적용한다(b5-D3 — 각 runtime의 VM 진행 문이 다음 runtime을 부른다).
    const detail::ScriptReloadStep first{&chain, 0};
    auto applied = runtimes[0]->ReloadModulesIn(chain.modules.View().Slice(0, chain.starts[1]),
                                                executions, reason, &first);
    if (!applied) {
        return refuse(applied.Error());
    }

    for (usize at = 0; at < runtimes.Size(); ++at) {
        runtimes[at]->SettleReload(chain.reports[at], true);
        ReloadAddReport(total, chain.reports[at]);
    }

    // 한 runtime이 놓은 옛 기록이 다른 runtime의 옛 revision을 풀 수 있다(합류 runtime의 옛 클래스
    // 기록이 lead가 바꾸거나 지운 값 타입 revision을 쥔다) — 놓은 것이 없을 때까지 되풀이한다.
    for (bool released = true; released;) {
        released = false;
        for (ScriptRuntime* const runtime : runtimes) {
            const usize before = runtime->retiredClasses_.Size() + runtime->retiredValues_.Size();
            static_cast<void>(types_->CollectRetired());
            runtime->ReleaseRetiredClasses();
            runtime->ReleaseRetiredValues();
            released = released ||
                       runtime->retiredClasses_.Size() + runtime->retiredValues_.Size() < before;
        }
    }

    Log::Info(LogScriptReload,
              "Sparks shared reload applied: {Runtimes} runtimes, {Modules} modules, {Instances} "
              "instances, {Cancelled} cancelled executions, {Restarted} restarted starts, "
              "{Revisions} class revisions, {Added} added and {Removed} removed classes, "
              "{Replaced} objects replaced, {Pending} pending, {Converted} fields converted, "
              "{Lost} fields lost",
              runtimes.Size(), total.modules, total.vm.instances, total.vm.cancelled,
              total.vm.restarted, total.typeRevisions, total.addedClasses, total.removedClasses,
              total.replacedObjects, total.pendingReplacements, total.vm.converted, total.vm.lost);
    return Out::Success(total);
}

} // namespace rocks
