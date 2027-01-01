#include <ScriptRuntime/ScriptRuntime.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptModuleReferences.h>
#include "ScriptRegenerationWork.h"
#include "ScriptClasses.h"
#include "ScriptModuleOrder.h"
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

// struct 멤버 field(typeFields 번호)의 `@edit` 범위 항목(표지·종류·Min·Max — 없으면 표지 0)을 out
// 끝에 더한다(35장 32.109절 f3b2-D4).
Result<void> ReloadAppendEditRange(Array<uint8>& out, const sparks::BytecodeModule& module,
                                   uint32 field) noexcept {
    const sparks::BytecodeEditRange* range =
        detail::FindScriptEditRange(module, sparks::BytecodeEditOwner::StructMember, field);
    const uint8 shape[] = {range != nullptr ? range->flags : uint8{0},
                           range != nullptr ? static_cast<uint8>(range->kind) : uint8{0}};
    if (auto added = ReloadAppendBytes(out, shape, sizeof(shape)); !added || range == nullptr) {
        return added;
    }

    if (auto added = ReloadAppendBytes(out, &range->min, sizeof(range->min)); !added) {
        return added;
    }

    return ReloadAppendBytes(out, &range->max, sizeof(range->max));
}

// struct 멤버 field(typeFields 번호)의 복제 지정자(없으면 표지 0)를 out 끝에 더한다(56장
// 7b-D8). 멤버에는 조건과 그룹이 없다(7b-D10).
Result<void> ReloadAppendNetField(Array<uint8>& out, const sparks::BytecodeModule& module,
                                  uint32 field) noexcept {
    const sparks::BytecodeNetField* const net = detail::FindScriptFieldEntry(
        module.netFields, sparks::BytecodeEditOwner::StructMember, field);
    const uint8 shape[] = {uint8{net != nullptr}, net != nullptr ? net->flags : uint8{0},
                           net != nullptr ? static_cast<uint8>(net->rangeKind) : uint8{0}};
    if (auto added = ReloadAppendBytes(out, shape, sizeof(shape)); !added || net == nullptr) {
        return added;
    }

    const uint64 values[] = {net->min, net->max, platform::BitCast<uint64>(net->precision),
                             net->maxCount, net->maxElementBytes};
    return ReloadAppendBytes(out, values, sizeof(values));
}

// 선언 Sparks struct·enum 하나의 서명을 더한다(TypeId·종류·기본값 본문 hash·멤버 — 이름·
// bank·slot·위치·타입 표기·ID·대상·attribute bit·`@edit` 범위 항목). 바뀌면 enum·struct revision이
// 필요하다(29장 32.13절 b4·35장 32.109절 f3b2-D4).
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

        // attribute bit와 `@edit` 범위(35장 32.109절 f3b2-D4 — 범위만 바뀐 저장도 새 revision).
        if (auto added = ReloadAppendBytes(out, &field.attributes, sizeof(field.attributes));
            !added) {
            return added;
        }

        if (auto ranged = ReloadAppendEditRange(out, module, at); !ranged) {
            return ranged;
        }

        if (auto replicated = ReloadAppendNetField(out, module, at); !replicated) {
            return replicated;
        }
    }

    return Result<void>::Success();
}

StringView ReloadModulePath(const sparks::BytecodeModule& module) noexcept {
    return module.path != sparks::NoBytecodeIndex ? module.String(module.path) : StringView();
}

// part를 total에 더한다(공유 요청의 runtime 합계 — 32.22절 b5-D3). Start 다시 부르기 오류는 첫
// 것이다.
// 재생성 값 보고 한 줄이다(30장 32.46절 c4d-D8 — 재생성이 있을 때만).
void ReloadLogRegeneration(const ScriptReloadReport& report) noexcept {
    if (report.regenerated == 0 && report.regenerationLost == 0) {
        return;
    }

    const sparks::VmRestoreReport& values = report.regenerationValues;
    Log::Info(LogScriptReload,
              "Sparks reload regenerated {Regenerated} objects ({RegenerationLost} lost): script "
              "values {Moved} moved, {Converted} converted, {Lost} lost, {Held} held resources "
              "not kept",
              report.regenerated, report.regenerationLost, values.moved, values.converted,
              values.lost, values.held);
    if (report.regeneratedParts != 0 || report.regenerationDroppedParts != 0 ||
        report.regenerationLostParts != 0) {
        Log::Info(LogScriptReload,
                  "Sparks reload carried {Parts} declared components to the regenerated objects "
                  "({Dropped} dropped, {LostParts} lost)",
                  report.regeneratedParts, report.regenerationDroppedParts,
                  report.regenerationLostParts);
    }

    if (report.regenerationFields != 0 || report.regenerationFieldsDropped != 0 ||
        report.regenerationFieldsLost != 0) {
        Log::Info(LogScriptReload,
                  "Sparks reload carried {Fields} engine fields to the regenerated objects "
                  "({Dropped} dropped, {Lost} lost)",
                  report.regenerationFields, report.regenerationFieldsDropped,
                  report.regenerationFieldsLost);
    }
}

void ReloadAddReport(ScriptReloadReport& total, const ScriptReloadReport& part) noexcept {
    total.modules += part.modules;
    total.released += part.released;
    total.typeRevisions += part.typeRevisions;
    total.addedClasses += part.addedClasses;
    total.removedClasses += part.removedClasses;
    total.replacedObjects += part.replacedObjects;
    total.pendingReplacements += part.pendingReplacements;
    total.addedModules += part.addedModules;
    total.removedModules += part.removedModules;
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

    total.regenerated += part.regenerated;
    total.regenerationLost += part.regenerationLost;
    total.regeneratedParts += part.regeneratedParts;
    total.regenerationDroppedParts += part.regenerationDroppedParts;
    total.regenerationLostParts += part.regenerationLostParts;
    total.regenerationFields += part.regenerationFields;
    total.regenerationFieldsDropped += part.regenerationFieldsDropped;
    total.regenerationFieldsLost += part.regenerationFieldsLost;
    sparks::VmRestoreReport& values = total.regenerationValues;
    values.moved += part.regenerationValues.moved;
    values.converted += part.regenerationValues.converted;
    values.lost += part.regenerationValues.lost;
    values.held += part.regenerationValues.held;
    values.unmatched += part.regenerationValues.unmatched;
}

// module이 path 모듈의 함수나 Sparks 클래스 필드를 import하는지다(`<import 경로>:Owner.Name`
// ImportedFunction·Field 참조 — VM LinkImports가 푸는 참조, 34장 32.92절 EI6e4 e4-D6).
bool ReloadImportsPath(const sparks::BytecodeModule& module, StringView path) noexcept {
    const auto fromPath = [path](StringView name) noexcept {
        return name.ByteCount() > path.ByteCount() && name.StartsWith(path) &&
               name.Data()[path.ByteCount()] == ':';
    };
    for (const sparks::BytecodeRef& ref : module.refs) {
        if (ref.kind != sparks::BytecodeRefKind::ImportedFunction &&
            ref.kind != sparks::BytecodeRefKind::Field) {
            continue;
        }

        if (fromPath(module.String(ref.name))) {
            return true;
        }
    }

    // 다른 모듈 Sparks 기반(`<경로>:Class`)만 쓰는 클래스도 그 모듈을 import한다(44장 d-D10 —
    // 참조 표에 없어 기반 R2가 파생 모듈을 묶지 않던 공백).
    for (const sparks::BytecodeClass& entry : module.classes) {
        if (entry.baseName != sparks::NoBytecodeIndex && fromPath(module.String(entry.baseName))) {
            return true;
        }
    }

    return false;
}

} // namespace

// 새 revision이 지금 모듈과 다른 bytecode인지다(a-D1 — 원문 content hash 또는 함수 본문 hash가
// 다르다: 원문이 같아도 다른 모듈의 상수를 접은 본문은 바뀐다, SparksBytecode 6.2절 재컴파일 범위).
// attribute 인자에 접은 상수는 본문에 없다. interface hash(접은 값이 든다)와 interface가 아닌
// hook의
// `@tick` 값을 함께 견준다(56장 7b-D9). 같은 객체는 바뀌지 않았다.
bool ScriptModuleRevisionChanged(const sparks::BytecodeModule& now,
                                 const sparks::BytecodeModule& next) noexcept {
    if (&now == &next) {
        return false;
    }

    if (!platform::MemoryEquals(now.contentHash, next.contentHash, sparks::BytecodeHashBytes) ||
        !platform::MemoryEquals(now.interfaceHash, next.interfaceHash, sparks::BytecodeHashBytes) ||
        now.functions.Size() != next.functions.Size() || now.hooks.Size() != next.hooks.Size()) {
        return true;
    }

    for (usize at = 0; at < now.hooks.Size(); ++at) {
        const sparks::BytecodeHook& left = now.hooks[at];
        const sparks::BytecodeHook& right = next.hooks[at];
        if (left.tickFlags != right.tickFlags || left.tickPhase != right.tickPhase ||
            !platform::MemoryEquals(&left.tickInterval, &right.tickInterval,
                                    sizeof(left.tickInterval)) ||
            left.tickPriority != right.tickPriority) {
            return true;
        }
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

        // 버튼 함수 집합(55장 55.4절): 더하거나 지우거나 이름을 바꾸면 새 타입 revision이다. 본문만
        // 바뀌면 아니다.
        const uint32 classIndex = static_cast<uint32>(&entry - module.classes.Data());
        for (const sparks::BytecodeEditorButton& button : module.editorButtons) {
            if (button.classIndex != classIndex) {
                continue;
            }

            if (auto id = ReloadAppendId(out, button.id); !id) {
                return id;
            }

            if (auto name = ReloadAppendString(out, module, module.functions[button.function].name);
                !name) {
                return name;
            }
        }

        // 엔진 재정의·interface 구현 항목(44장 d-D10, 45장 e-D7): 집합·owner·서술자·구현 이름이
        // 바뀌면 R2다(표와 변환 계획은 새 기록이 만든다 — R1은 body 번호만 다시 잇는다).
        for (uint32 at = entry.firstNative; at < entry.firstNative + entry.nativeCount; ++at) {
            const sparks::BytecodeClassNative& native = module.classNatives[at];
            const uint8 kind = static_cast<uint8>(native.kind);
            if (auto added = ReloadAppendBytes(out, &kind, sizeof(kind)); !added) {
                return added;
            }

            if (auto owner = ReloadAppendId(out, native.owner); !owner) {
                return owner;
            }

            if (auto function = ReloadAppendId(out, native.function); !function) {
                return function;
            }

            const StringView descriptor = native.descriptor < module.stringOffsets.Size()
                                              ? module.String(native.descriptor)
                                              : StringView();
            const uint32 length = static_cast<uint32>(descriptor.ByteCount());
            if (auto counted = ReloadAppendBytes(out, &length, sizeof(length)); !counted) {
                return counted;
            }

            if (auto added = ReloadAppendBytes(out, descriptor.Data(), length); !added) {
                return added;
            }

            const StringView member = native.member < module.stringOffsets.Size()
                                          ? module.String(native.member)
                                          : StringView();
            const uint32 memberLength = static_cast<uint32>(member.ByteCount());
            if (auto counted = ReloadAppendBytes(out, &memberLength, sizeof(memberLength));
                !counted) {
                return counted;
            }

            if (auto added = ReloadAppendBytes(out, member.Data(), memberLength); !added) {
                return added;
            }
        }

        // 클래스 interface 목록(45장 e-D7 — 타입 구현 표에 들어간다).
        const uint32 interfaces = entry.interfaceCount;
        if (auto counted = ReloadAppendBytes(out, &interfaces, sizeof(interfaces)); !counted) {
            return counted;
        }

        for (uint32 at = entry.firstInterface; at < entry.firstInterface + entry.interfaceCount;
             ++at) {
            if (auto added = ReloadAppendId(out, module.classInterfaces[at]); !added) {
                return added;
            }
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
        // 클래스 기록이나 그 캡처의 component 초안이 가리키면 둔다.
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
    // 이 runtime에 닿은 reload는 앞 재생성 결과·revision 목록을 비운다(32.80절 c6c-D1·f3-D6).
    ClearReloadOutcome();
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

    // 요청 검사(32.26절 b6-D1): 요청은 프로그램의 모듈 전체다 — 경로가 없거나 겹치면 거부다.
    for (usize asked = 0; asked < modules.Size(); ++asked) {
        const StringView path =
            modules[asked] != nullptr ? ReloadModulePath(*modules[asked]) : StringView();
        if (path.IsEmpty()) {
            reason.AppendFormat("requested module {} is missing or has no path", asked);
            return refuse(ErrorCode::InvalidArgument);
        }

        for (usize other = 0; other < asked; ++other) {
            if (ReloadModulePath(*modules[other]) == path) {
                reason.AppendFormat("module '{}' is requested twice", path);
                return refuse(ErrorCode::InvalidArgument);
            }
        }
    }

    // 경로마다 지금 모듈을 찾는다(a-D1). 요청에 없는 지금 모듈은 지우고, 지금 없는 요청 모듈은
    // 더한다(b6-D1).
    constexpr usize NoRequest = NumericLimits<usize>::Max();
    const usize count = modules_.Size();
    Array<usize> next(*allocator_); // 지금 모듈 번호마다 요청 번호(지울 모듈은 NoRequest)
    Array<uint8> bundle(*allocator_);
    Array<uint8> requested(*allocator_); // 요청 번호마다 지금 모듈이 있는지
    if (!next.TryResize(count) || !bundle.TryResize(count) ||
        !requested.TryResize(modules.Size())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (usize asked = 0; asked < modules.Size(); ++asked) {
        requested[asked] = 0;
    }

    usize dropping = 0;
    for (usize at = 0; at < count; ++at) {
        const StringView path = ReloadModulePath(modules_[at]->Module());
        if (path.IsEmpty()) {
            reason.Append("a loaded module has no path; a reload matches modules by path");
            return refuse(ErrorCode::InvalidArgument);
        }

        next[at] = NoRequest;
        bundle[at] = 0;
        for (usize asked = 0; asked < modules.Size(); ++asked) {
            if (ReloadModulePath(*modules[asked]) == path) {
                next[at] = asked;
                requested[asked] = 1;
            }
        }

        if (next[at] == NoRequest) {
            ++dropping;
            continue;
        }

        bundle[at] =
            ScriptModuleRevisionChanged(modules_[at]->Module(), *modules[next[at]]) ? 1 : 0;
    }

    usize adding = 0;
    for (usize asked = 0; asked < modules.Size(); ++asked) {
        adding += requested[asked] == 0 ? 1 : 0;
    }

    // 묶음 모듈을 (전이적으로) import하는 남는 모듈도 묶음이다(VM LC7c2b — 함수·Sparks 필드 import,
    // EI6e4 e4-D6).
    for (bool grew = true; grew;) {
        grew = false;
        for (usize at = 0; at < count; ++at) {
            for (usize other = 0; bundle[at] == 0 && next[at] != NoRequest && other < count;
                 ++other) {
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
    // R1·R2 판정(a-D2·b-D2): 등록 서명(선언 enum·struct 포함)이 다른 모듈은 R2다. 모듈 목록이
    // 바뀌면 R2 경로다(b6-D1 — 등록이 바뀐다).
    const bool structural = adding != 0 || dropping != 0;
    const usize total = count + adding;
    Array<uint8> before(*allocator_);
    Array<uint8> after(*allocator_);
    Array<uint8> r2(*allocator_);
    Array<uint8> dropped(*allocator_);
    bool anyR2 = false;
    if (!r2.TryResize(total) || !dropped.TryResize(total)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < total; ++at) {
        r2[at] = 0;
        dropped[at] = at < count && next[at] == NoRequest ? 1 : 0;
        if (at >= count || bundle[at] == 0) {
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

    if (report.modules == 0 && !structural) {
        // 바뀐 것이 없어도 사슬의 다음 runtime을 reload한다(32.22절 b5-D3).
        if (step != nullptr) {
            const ErrorCode proceeded = ProceedReload(const_cast<detail::ScriptReloadStep*>(step));
            if (proceeded != ErrorCode::None) {
                return Out::Failure(proceeded);
            }

            step->chain->reports[step->index] = report;
        }

        return Out::Success(report);
    }

    if (structural && registeredModules_.Size() != count) {
        reason.Append("not every module registered its classes; adding or removing modules needs "
                      "them all registered");
        return refuse(ErrorCode::Unsupported);
    }

    // 추가 모듈은 같은 reload에서 등록이 바뀌는 모듈을 쓰지 않는다(b6-D2 — 추가 등록은 지금 등록을
    // 보고 하므로 바뀌는 기반·값 타입을 볼 수 없다).
    for (usize asked = 0; asked < modules.Size(); ++asked) {
        for (usize at = 0; requested[asked] == 0 && at < count; ++at) {
            const StringView path = ReloadModulePath(modules_[at]->Module());
            if (r2[at] != 0 && ScriptModuleReferencesPath(*modules[asked], path)) {
                reason.AppendFormat("module '{}' is added in the same reload that changes the "
                                    "registration of module '{}' it uses; add it in a later reload",
                                    ReloadModulePath(*modules[asked]), path);
                return refuse(ErrorCode::Unsupported);
            }
        }
    }

    // 등록 순서(34장 32.92절 e-D8): 남는 등록 모듈은 표 순서 그대로이고 추가 모듈은 그 뒤에 모듈
    // 단위 타입 의존 순으로 넣는다. 새 revision에서 표 앞 모듈이 뒤 모듈의 타입을 쓰게 되면
    // 거부한다(표를 다시 정렬할 수 없다). 등록이 바뀌지 않으면 의존도 그대로다.
    Array<usize> addingOrder(*allocator_); // 추가 모듈의 요청 번호(등록 순)
    if (!addingOrder.TryReserve(adding)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    if (anyR2 || adding != 0) {
        Array<const sparks::BytecodeModule*> table(*allocator_);
        Array<const sparks::BytecodeModule*> appended(*allocator_);
        Array<usize> appendedAsk(*allocator_);
        Array<uint32> appendedOrder(*allocator_);
        if (!table.TryReserve(count) || !appended.TryReserve(adding) ||
            !appendedAsk.TryReserve(adding)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        for (usize at = 0; at < count; ++at) {
            if (next[at] != NoRequest) {
                static_cast<void>(table.TryPushBack(modules[next[at]])); // 예약했다
            }
        }

        for (usize asked = 0; asked < modules.Size(); ++asked) {
            if (requested[asked] == 0) {
                static_cast<void>(appended.TryPushBack(modules[asked])); // 예약했다
                static_cast<void>(appendedAsk.TryPushBack(asked));       // 예약했다
            }
        }

        if (auto ordered = detail::OrderScriptReloadModules(table.View(), appended.View(),
                                                            appendedOrder, reason);
            !ordered) {
            return refuse(ordered.Error());
        }

        for (const uint32 index : appendedOrder) {
            static_cast<void>(addingOrder.TryPushBack(appendedAsk[index])); // 예약했다
        }
    }

    // 새 revision과 추가 모듈 링크(a-D4 1·b6-D2) — 실패하면 더한 모듈을 역순으로 빼고(등록을 떠나고
    // VM 목록에서 뺀다) 더한 host 묶음과 클래스 ID를 자른다. 되돌리기 실패는 계약 위반이다.
    const usize bindings = host_.BindingCount();
    const usize scriptClasses = host_.ScriptClassCount();
    Array<UniquePtr<sparks::VmLinkedModule>> fresh(*allocator_);
    Array<UniquePtr<sparks::VmLinkedModule>> addedLinks(*allocator_); // 요청 순
    Array<sparks::VmLinkedModule*> linking(*allocator_);
    Array<sparks::VmLinkedModule*> linkedFor(*allocator_); // 모듈 번호마다 새 revision
    Array<const sparks::VmLinkedModule*> targets(*allocator_);
    Array<sparks::VmReloadModule> pairs(*allocator_);
    usize appended = 0;
    // R3 재생성 작업(30장 32.42절 c4b-D3)이다. 공유 요청은 사슬이 쥔 runtime 몫을 쓰고
    // 끝·되살리기를 ScriptTypeShare에 맡긴다(32.44절 c4c-D2·D3).
    detail::ScriptRegeneration regeneration(*allocator_);
    detail::ScriptRegeneration* const work =
        step == nullptr ? &regeneration : step->chain->regenerations[step->index].Get();
    const auto fail = [&](ErrorCode error) noexcept {
        while (appended > 0) {
            const usize at = count + appended - 1;
            if (registeredModules_.Size() > at) {
                if (auto left = LeaveModule(); !left) {
                    Log::Error(LogScriptReload,
                               "Sparks module {Module} added by a refused reload could not leave "
                               "the type registry ({Error})",
                               ReloadModulePath(modules_[at]->Module()),
                               ErrorCodeName(left.Error()));
                    platform::Fatal("Rollback of a module added by a Sparks reload failed");
                }
            }

            session_.DropModule(*modules_[at]);
            static_cast<void>(modules_.TryRemoveAt(at));
            --appended;
        }

        fresh.Clear();
        addedLinks.Clear();
        host_.TruncateBindings(bindings);
        host_.TruncateScriptClasses(scriptClasses);
        // 옛 객체를 이미 끝냈으면 옛 revision(지금 현재)으로 다시 만든다(c4-D6 — 거부 정리 뒤).
        // 사슬 요청은 바깥 runtime이 모두 되돌린 뒤 ScriptTypeShare가 한다(c4c-D3).
        if (step == nullptr && regeneration.ended) {
            FinishRegeneration(regeneration, nullptr);
        } else if (step == nullptr && !regeneration.items.IsEmpty()) {
            DropRegeneration(regeneration);
        }

        return refuse(error);
    };
    if (!fresh.TryReserve(report.modules) || !addedLinks.TryReserve(adding) ||
        !linking.TryReserve(report.modules + adding) || !targets.TryReserve(count) ||
        !pairs.TryReserve(report.modules) || !linkedFor.TryResize(total) ||
        !modules_.TryReserve(total)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    // 추가 모듈의 클래스 ID를 먼저 알린다(링크가 Sparks 클래스 타입을 푼다 — AddModule과 같다).
    for (usize asked = 0; asked < modules.Size(); ++asked) {
        if (requested[asked] == 0) {
            if (auto known = host_.AddScriptClasses(*modules[asked]); !known) {
                return fail(known.Error());
            }
        }
    }

    for (usize at = 0; at < total; ++at) {
        linkedFor[at] = nullptr;
        if (at >= count) {
            continue;
        }

        // 지울 모듈도 링크 대상에 둔다 — 그것을 부르는 모듈은 VM 제거 검사가 이유와 함께 거부한다.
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

    for (const usize asked : addingOrder) {
        auto linked = UniquePtr<sparks::VmLinkedModule>::TryMake(*allocator_, *allocator_);
        if (!linked) {
            return fail(linked.Error());
        }

        if (auto bound = sparks::LinkModule(*modules[asked], &host_, *linked.Value(), reason);
            !bound) {
            return fail(bound.Error());
        }

        static_cast<void>(linking.TryPushBack(linked.Value().Get()));
        static_cast<void>(addedLinks.TryPushBack(Move(linked.Value())));
    }

    // 묶음 새 revision과 추가 모듈은 서로와 남는 모듈 안에서 푼다(b6-D2).
    if (auto resolved = sparks::LinkImports(linking.View(), targets.View(), reason); !resolved) {
        return fail(resolved.Error());
    }

    if (!retired_.TryReserve(retired_.Size() + report.modules + dropping)) {
        return fail(ErrorCode::OutOfMemory);
    }

    // 추가 모듈을 VM session과 모듈 표에 넣고 클래스를 등록한다(b6-D2 — 탐침 대조 없이). 공유
    // 객체에 같은 경로가 이미 있으면(사슬 앞 runtime이 더했다) 등록이 합류한다(g2-D4).
    for (UniquePtr<sparks::VmLinkedModule>& linked : addedLinks) {
        if (auto added = session_.AddModule(*linked); !added) {
            reason.AppendFormat("the VM session refused added module '{}'",
                                ReloadModulePath(linked->Module()));
            return fail(added.Error());
        }

        static_cast<void>(modules_.TryPushBack(Move(linked))); // 예약했다
        ++appended;
        const usize classes = classes_.Size();
        reloadRegistering_ = true;
        auto registered = RegisterClasses(*modules_[count + appended - 1], reason);
        reloadRegistering_ = false;
        if (!registered) {
            return fail(registered.Error());
        }

        ++report.addedModules;
        report.addedClasses += static_cast<uint32>(classes_.Size() - classes);
    }

    addedLinks.Clear();
    // 공유 요청이면 모듈마다 합류인지다(32.22절 b5-D3 — 사슬 앞 runtime이 같은 경로를 넣었으면 그
    // runtime이 lead라 TypeRegistry를 바꾼다).
    Array<uint8> joins(*allocator_);
    if (step != nullptr) {
        if (!joins.TryResize(total)) {
            return fail(ErrorCode::OutOfMemory);
        }

        for (usize at = 0; at < total; ++at) {
            const StringView path = ReloadModulePath(modules_[at]->Module());
            joins[at] = 0;
            for (usize prior = 0; prior < step->index; ++prior) {
                for (const UniquePtr<sparks::VmLinkedModule>& other :
                     step->chain->runtimes[prior]->modules_) {
                    if (ReloadModulePath(other->Module()) == path) {
                        joins[at] = 1;
                    }
                }
            }
        }
    }

    if (anyR2 || structural) {
        // R2(32.7절 b-D4·b-D5): 클래스 준비·VM 계획·TypeRegistry·VM 적용·기록 교체. 지울 모듈의
        // 클래스·값 타입도 여기서 지우고 VM 모듈을 뺀다(b6-D3).
        if (auto classes = ReloadClasses(r2.View(), linkedFor.View(), pairs.View(), executions,
                                         report, reason, step, joins.View(), dropped.View(), work);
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
            record->methods.Clear(); // 가상 호출 표는 새 모듈로 다시 만든다(33.8.14)
            record->methodsModule = nullptr;
        }

        static_cast<void>(retired_.TryPushBack(Move(modules_[at]))); // 예약했다
        modules_[at] = Move(fresh[made - 1]);
    }

    // 엔진 재정의 표가 옛 모듈의 함수를 가리키지 않게 다시 잇는다(44장 d-D10 — 옛 모듈은
    // ReleaseRetired가 놓는다).
    detail::RelinkScriptOverrides(*this);

    // 지운 모듈(b6-D3): ReloadClasses가 그 클래스·선언 값 타입을 빼서 등록 범위가 비었다. 등록
    // 항목과 공유 모듈 제공을 놓고(마지막 제공이면 공유 모듈을 지운다) linked는 retired로 옮긴다
    // (Keep 실행이 끝날 때까지 VM이 참조할 수 있다 — ReleaseRetired).
    for (usize at = count; at > 0; --at) {
        const usize index = at - 1;
        if (dropped[index] == 0) {
            continue;
        }

        const RegisteredModule entry = registeredModules_[index];
        const bool empty = index == 0
                               ? entry.classEnd == 0 && entry.structEnd == 0 && entry.enumEnd == 0
                               : entry.classEnd == registeredModules_[index - 1].classEnd &&
                                     entry.structEnd == registeredModules_[index - 1].structEnd &&
                                     entry.enumEnd == registeredModules_[index - 1].enumEnd;
        if (!empty) {
            platform::Fatal("A Sparks module removed by a reload still has registered types");
        }

        if (entry.shared != nullptr) {
            if (entry.shared->providers == 1) {
                share_->RemoveModule(entry.shared);
            } else {
                --entry.shared->providers;
            }
        }

        static_cast<void>(registeredModules_.TryRemoveAt(index));
        static_cast<void>(retired_.TryPushBack(Move(modules_[index]))); // 예약했다
        static_cast<void>(modules_.TryRemoveAt(index));
        ++report.removedModules;
    }

    // 초기값 캡처의 대상을 새 revision으로 옮긴다(a-D5): R1은 클래스 배치와 `$init` 본문이 같고
    // 필드 초기값은 상수식이라 캡처한 값도 같다. component 초안은 만든 모듈의 참조
    // 번호를 쥐고, VM은 실행이 닿지 않는 옛 revision의 필드 번역을 놓는다(PruneRetired) — 옛
    // revision의 초안은 새 instance에 재생할 수 없으므로 새 모듈로 다시 캡처한다.
    const auto isCurrent = [&](const sparks::VmLinkedModule* module) noexcept {
        for (const UniquePtr<sparks::VmLinkedModule>& linked : modules_) {
            if (linked.Get() == module) {
                return true;
            }
        }

        return false;
    };
    for (const UniquePtr<detail::ScriptClassRecord>& record : classes_) {
        if (!record->captured || record->initial.module == nullptr) {
            continue;
        }

        bool stale = false;
        for (const sparks::VmComponentDraft& draft : record->initial.components) {
            stale = stale || !isCurrent(draft.module);
        }

        if (stale) {
            RecaptureInitialValues(*record);
            continue;
        }

        record->initial.module = record->module;
        record->initial.classIndex = record->classIndex;
    }

    // 소유 component 초안 대조는 모든 기록이 새 모듈을 가리키는 여기서 한다(c1-D2): Sparks 필드
    // 인자는 그 필드를 선언한 component 클래스의 기록과 견준다.
    for (const UniquePtr<detail::ScriptClassRecord>& record : classes_) {
        MatchOwnedComponents(*record);
    }

    // 재생성 끝(c4b-D3): 모듈 확정 뒤라 새 객체의 Awake·Enable이 만드는 객체도 새 revision으로
    // 붙는다. 보관 값의 옛 링크는 retired로 SettleReload까지 산다. 사슬 요청은 모든 runtime이
    // 확정한 뒤 ScriptTypeShare가 한다(c4c-D3).
    if (step == nullptr && regeneration.ended) {
        FinishRegeneration(regeneration, &report);
    }

    // 공유 요청은 모든 runtime이 확정한 뒤 끝 정리와 로그를 한 번에 한다(32.22절 b5-D3 — 옛
    // revision이 다른 runtime의 기록을 함수표 context로 쥘 수 있다).
    if (step != nullptr) {
        step->chain->reports[step->index] = report;
        return Out::Success(report);
    }

    SettleReload(report, anyR2 || structural);
    LogHeldRetiredValues();
    Log::Info(LogScriptReload,
              "Sparks reload applied: {Modules} modules, {AddedModules} added and "
              "{RemovedModules} removed modules, {Instances} instances, {Cancelled} cancelled "
              "executions, {Restarted} restarted starts, {Revisions} class revisions, {Added} "
              "added and {Removed} removed classes, {Replaced} objects replaced, {Pending} "
              "pending, {Converted} fields converted, {Lost} fields lost, {Regenerated} objects "
              "regenerated, {RegenerationLost} lost",
              report.modules, report.addedModules, report.removedModules, report.vm.instances,
              report.vm.cancelled, report.vm.restarted, report.typeRevisions, report.addedClasses,
              report.removedClasses, report.replacedObjects, report.pendingReplacements,
              report.vm.converted, report.vm.lost, report.regenerated, report.regenerationLost);
    ReloadLogRegeneration(report);
    return Out::Success(report);
}

void ScriptRuntime::SettleReload(ScriptReloadReport& report, bool revised) noexcept {
    ++reloadCount_;
    report.released = ReleaseRetired();
    // 옛 TypeSchema revision을 회수하고 그 기록을 놓는다(b-D6). 놓은 클래스 기록이 값 타입
    // revision을 풀 수 있다 — 놓은 것이 없을 때까지 되풀이한다.
    for (bool released = revised; released;) {
        const usize held = retiredClasses_.Size() + retiredValues_.Size();
        static_cast<void>(types_->CollectRetired());
        ReleaseRetiredClasses();
        ReleaseRetiredValues();
        released = retiredClasses_.Size() + retiredValues_.Size() < held;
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
    // 요청은 프로그램의 모듈 전체다(32.26절 b6-D5): 경로가 없거나 겹치면 거부다.
    for (usize asked = 0; asked < program.Size(); ++asked) {
        const StringView path =
            program[asked] != nullptr ? ReloadModulePath(*program[asked]) : StringView();
        if (path.IsEmpty()) {
            reason.AppendFormat("requested module {} is missing or has no path", asked);
            return refuse(ErrorCode::InvalidArgument);
        }

        for (usize other = 0; other < asked; ++other) {
            if (ReloadModulePath(*program[other]) == path) {
                reason.AppendFormat("module '{}' is requested twice", path);
                return refuse(ErrorCode::InvalidArgument);
            }
        }
    }

    // 자리 순 runtime과 runtime마다 자기 경로의 모듈 다음 어느 runtime에도 없는 새 경로다(b6-D5 —
    // 새 경로는 모든 runtime에 더하고, 프로그램에 없는 경로는 가진 runtime마다 지운다).
    Array<ScriptRuntime*> runtimes(*allocator_);
    detail::ScriptReloadChain chain(*allocator_);
    Array<uint8> used(*allocator_);
    if (!runtimes.TryReserve(runtimes_) || !chain.starts.TryReserve(usize(runtimes_) + 1) ||
        !chain.reports.TryResize(runtimes_) || !used.TryResize(program.Size()) ||
        !chain.regenerations.TryReserve(runtimes_)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 at = 0; at < runtimes_; ++at) {
        auto made = UniquePtr<detail::ScriptRegeneration>::TryMake(*allocator_, *allocator_);
        if (!made) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        static_cast<void>(chain.regenerations.TryPushBack(Move(made.Value()))); // 예약했다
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

        static_cast<void>(runtimes.TryPushBack(runtime)); // 예약했다
        for (const UniquePtr<sparks::VmLinkedModule>& module : runtime->modules_) {
            const StringView path = ReloadModulePath(module->Module());
            for (usize asked = 0; asked < program.Size() && !path.IsEmpty(); ++asked) {
                if (ReloadModulePath(*program[asked]) == path) {
                    used[asked] = 1;
                }
            }
        }
    }

    for (ScriptRuntime* const runtime : runtimes) {
        static_cast<void>(chain.starts.TryPushBack(chain.modules.Size())); // 예약했다
        for (usize asked = 0; asked < program.Size(); ++asked) {
            bool has = used[asked] == 0;
            for (const UniquePtr<sparks::VmLinkedModule>& module : runtime->modules_) {
                has =
                    has || ReloadModulePath(module->Module()) == ReloadModulePath(*program[asked]);
            }

            if (has && !chain.modules.TryPushBack(program[asked])) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    static_cast<void>(chain.starts.TryPushBack(chain.modules.Size())); // 예약했다
    // 사슬의 모든 runtime이 앞 재생성 결과·revision 목록을 비운다(32.80절 c6c-D1·f3-D6).
    for (ScriptRuntime* const runtime : runtimes) {
        runtime->ClearReloadOutcome();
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
    // 재생성 끝·되살리기(32.44절 c4c-D3): 성공이면 모든 runtime이 확정했고, 실패면 모두 되돌렸다
    // (lead의 TypeRegistry도 옛 revision이다).
    for (usize at = 0; at < runtimes.Size(); ++at) {
        detail::ScriptRegeneration& work = *chain.regenerations[at];
        if (work.ended) {
            runtimes[at]->FinishRegeneration(work, applied ? &chain.reports[at] : nullptr);
        } else if (!work.items.IsEmpty()) {
            runtimes[at]->DropRegeneration(work);
        }
    }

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

    for (ScriptRuntime* const runtime : runtimes) {
        runtime->LogHeldRetiredValues();
    }

    Log::Info(LogScriptReload,
              "Sparks shared reload applied: {Runtimes} runtimes, {Modules} modules, "
              "{AddedModules} added and {RemovedModules} removed modules, {Instances} instances, "
              "{Cancelled} cancelled executions, {Restarted} restarted starts, {Revisions} class "
              "revisions, {Added} added and {Removed} removed classes, {Replaced} objects "
              "replaced, {Pending} pending, {Converted} fields converted, {Lost} fields lost, "
              "{Regenerated} objects regenerated, {RegenerationLost} lost",
              runtimes.Size(), total.modules, total.addedModules, total.removedModules,
              total.vm.instances, total.vm.cancelled, total.vm.restarted, total.typeRevisions,
              total.addedClasses, total.removedClasses, total.replacedObjects,
              total.pendingReplacements, total.vm.converted, total.vm.lost, total.regenerated,
              total.regenerationLost);
    ReloadLogRegeneration(total);
    return Out::Success(total);
}

} // namespace rocks
