#include <ScriptRuntime/ScriptRuntime.h>

#include <Core/Containers/HashSet.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include "ScriptClasses.h"
#include "ScriptRegenerationWork.h"
#include "ScriptTypeRefusal.h"

// R2 제자리 migration의 클래스 쪽이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.7절 b-D2–b-D7
// — EI6b1, 32.9절 EI6b2, 32.11절 EI6b3): 등록 서명이 바뀐 모듈의 클래스를 새 기록·TypeSchema로
// 준비하고, 바뀐 클래스는 TypeSchema revision으로, 더한 클래스는 등록으로, instance 없는 지운
// 클래스는 해제로 옮긴 뒤 instance 이벤트 블록을 새 사슬로 옮기고 붙은 객체의 revision을 바꾼다.
namespace rocks {

namespace {

constexpr LogCategory LogScriptReloadClasses{"ScriptRuntime"};

Guid R2GuidOf(const sparks::BytecodeStableId& id) noexcept {
    return Guid{id.high, id.low};
}

template <typename T>
bool R2SameSpan(Span<const T> left, Span<const T> right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 ||
            platform::MemoryEquals(left.Data(), right.Data(), left.Size() * sizeof(T)));
}

bool R2SameValue(const ValueType& left, const ValueType& right) noexcept {
    return left.kind == right.kind && left.type == right.type;
}

// 두 엔진 필드 schema가 같은지다(이름·속성 byte·값 형식·편집 블록 내용까지 — 35장 32.109절
// f3b2-D4).
bool R2SameField(const FieldSchema& left, const FieldSchema& right) noexcept {
    return left.id == right.id && left.kind == right.kind && left.flags == right.flags &&
           R2SameSpan(left.name, right.name) && R2SameSpan(left.attributes, right.attributes) &&
           R2SameValue(left.value, right.value) && R2SameValue(left.element, right.element) &&
           R2SameValue(left.key, right.key) && left.maxElements == right.maxElements &&
           detail::SameScriptFieldEditor(left.editor, right.editor) &&
           R2SameSpan(left.displayName, right.displayName) &&
           R2SameSpan(left.toolName, right.toolName) &&
           left.eventParameters.Size() == right.eventParameters.Size();
}

// 수명 hook 비트와 `@tick` 값이 같은지다(바뀌면 R2 — 32.9절 b2-D1, 살아 있는 객체의 World 등록은
// revision 관찰자가 맞춘다).
bool R2SameHooks(const detail::ScriptClassRecord& left,
                 const detail::ScriptClassRecord& right) noexcept {
    const ExternalTickDefaults& a = left.tickDefaults;
    const ExternalTickDefaults& b = right.tickDefaults;
    if (left.lifecycleHooks != right.lifecycleHooks || a.set != b.set || a.phase != b.phase ||
        a.priority != b.priority ||
        !platform::MemoryEquals(&a.intervalSeconds, &b.intervalSeconds,
                                sizeof(a.intervalSeconds))) {
        return false;
    }

    for (usize kind = 0; kind < detail::ScriptTickHookKinds; ++kind) {
        const sparks::BytecodeHook& x = left.tickHooks[kind];
        const sparks::BytecodeHook& y = right.tickHooks[kind];
        if (x.tickFlags != y.tickFlags || x.tickPhase != y.tickPhase ||
            x.tickPriority != y.tickPriority ||
            !platform::MemoryEquals(&x.tickInterval, &y.tickInterval, sizeof(x.tickInterval))) {
            return false;
        }
    }

    return true;
}

const sparks::BytecodeClass& R2Entry(const detail::ScriptClassRecord& record) noexcept {
    return record.module->Module().classes[record.classIndex];
}

bool R2SameBase(const detail::ScriptClassRecord& left,
                const detail::ScriptClassRecord& right) noexcept {
    return R2GuidOf(R2Entry(left).baseId) == R2GuidOf(R2Entry(right).baseId);
}

// `$init` 본문 hash가 같은지다(필드 초기값 — 캡처한 기본값이 같다).
bool R2SameInit(const detail::ScriptClassRecord& left,
                const detail::ScriptClassRecord& right) noexcept {
    const sparks::BytecodeModule& a = left.module->Module();
    const sparks::BytecodeModule& b = right.module->Module();
    const uint32 first = R2Entry(left).initializer;
    const uint32 second = R2Entry(right).initializer;
    const bool hasFirst = first < a.functions.Size();
    const bool hasSecond = second < b.functions.Size();
    if (hasFirst != hasSecond) {
        return false;
    }

    return !hasFirst ||
           platform::MemoryEquals(a.functions[first].bodyHash, b.functions[second].bodyHash,
                                  sparks::BytecodeHashBytes);
}

// 사슬 노출 이벤트가 같은지다(32.11절 b3-D1): FieldId·이름·배치·매개변수 이름(등록 필드 비교는
// 매개변수 수만 본다).
bool R2SameEvents(const detail::ScriptClassRecord& left,
                  const detail::ScriptClassRecord& right) noexcept {
    if (left.events.Size() != right.events.Size() ||
        left.chainEvents.Size() != right.chainEvents.Size()) {
        return false;
    }

    for (usize at = 0; at < left.chainEvents.Size(); ++at) {
        const detail::ScriptEventRecord& a = *left.chainEvents[at];
        const detail::ScriptEventRecord& b = *right.chainEvents[at];
        if (a.id != b.id || a.name != b.name || a.layout.size != b.layout.size ||
            a.layout.alignment != b.layout.alignment || a.layout.count != b.layout.count ||
            a.layout.errorOffset != b.layout.errorOffset || a.layout.digest != b.layout.digest ||
            a.parameters.Size() != b.parameters.Size()) {
            return false;
        }

        for (usize parameter = 0; parameter < a.parameters.Size(); ++parameter) {
            if (!R2SameSpan(a.parameters[parameter].name, b.parameters[parameter].name)) {
                return false;
            }
        }
    }

    return true;
}

// 자기 버튼 함수(55장 55.4절)의 순서·FunctionId·이름이 같은지다. 기록의 글은 등록 때의 모듈을
// 가리키므로 지금 모듈의 표를 비교한다.
bool R2SameButtons(const detail::ScriptClassRecord& left,
                   const detail::ScriptClassRecord& right) noexcept {
    const sparks::BytecodeModule& a = left.module->Module();
    const sparks::BytecodeModule& b = right.module->Module();
    const auto next = [](const sparks::BytecodeModule& module, uint32 classIndex,
                         usize& at) noexcept -> const sparks::BytecodeEditorButton* {
        while (at < module.editorButtons.Size()) {
            const sparks::BytecodeEditorButton& button = module.editorButtons[at++];
            if (button.classIndex == classIndex) {
                return &button;
            }
        }

        return nullptr;
    };
    usize leftAt = 0;
    usize rightAt = 0;
    while (true) {
        const sparks::BytecodeEditorButton* x = next(a, left.classIndex, leftAt);
        const sparks::BytecodeEditorButton* y = next(b, right.classIndex, rightAt);
        if (x == nullptr || y == nullptr) {
            return x == y;
        }

        if (x->id.high != y->id.high || x->id.low != y->id.low ||
            a.String(a.functions[x->function].name) != b.String(b.functions[y->function].name)) {
            return false;
        }
    }
}

// module의 field번째 클래스 필드의 표준 복제 컨테이너 종류다.
sparks::BytecodeNetContainer R2NetContainer(const sparks::BytecodeModule& module,
                                            uint32 field) noexcept {
    const uint32 type = module.classFields[field].type;
    return type == sparks::NoBytecodeIndex ? sparks::BytecodeNetContainer::None
                                           : sparks::BytecodeNetContainerOf(module.String(type));
}

// 자기 `@net` 필드의 복제 지정자가 같은지다(56장 7b-D8). 기록의 값은 등록 때의 것이고 본문만 바뀐
// reload는 기록을 두므로, 지금 모듈의 표를 비교한다.
bool R2SameNetFields(const detail::ScriptClassRecord& left,
                     const detail::ScriptClassRecord& right) noexcept {
    const sparks::BytecodeModule& a = left.module->Module();
    const sparks::BytecodeModule& b = right.module->Module();
    const sparks::BytecodeClass& first = R2Entry(left);
    const sparks::BytecodeClass& second = R2Entry(right);
    if (first.fieldCount != second.fieldCount) {
        return false;
    }

    constexpr auto Owner = sparks::BytecodeEditOwner::ClassField;
    for (uint32 at = 0; at < first.fieldCount; ++at) {
        const sparks::BytecodeNetField* const x =
            detail::FindScriptFieldEntry(a.netFields, Owner, first.firstField + at);
        const sparks::BytecodeNetField* const y =
            detail::FindScriptFieldEntry(b.netFields, Owner, second.firstField + at);
        // 컨테이너 종류는 엔진 값 형식에 나타나지 않는다(`Array`와 `NetArray` — 7b-D29).
        if (!detail::SameScriptNetField(a, x, b, y) ||
            R2NetContainer(a, first.firstField + at) != R2NetContainer(b, second.firstField + at)) {
            return false;
        }
    }

    return true;
}

// 이 클래스가 선언한 RPC가 같은지다(58장 rp-D12). 본문만 바뀐 것은 같다.
bool R2SameRpcs(const detail::ScriptClassRecord& left,
                const detail::ScriptClassRecord& right) noexcept {
    const sparks::BytecodeModule& a = left.module->Module();
    const sparks::BytecodeModule& b = right.module->Module();
    const auto count = [](const sparks::BytecodeModule& module, uint32 classIndex) noexcept {
        usize total = 0;
        for (const sparks::BytecodeRpc& rpc : module.rpcs) {
            total += rpc.classIndex == classIndex ? 1u : 0u;
        }

        return total;
    };
    if (count(a, left.classIndex) != count(b, right.classIndex)) {
        return false;
    }

    // 함수 번호 순은 선언을 옮기면 달라지므로 이름으로 짝을 찾는다.
    const auto text = [](const sparks::BytecodeModule& module, uint32 index) noexcept {
        return index == sparks::NoBytecodeIndex ? StringView() : module.String(index);
    };
    for (const sparks::BytecodeRpc& x : a.rpcs) {
        if (x.classIndex != left.classIndex) {
            continue;
        }

        bool found = false;
        for (const sparks::BytecodeRpc& y : b.rpcs) {
            if (y.classIndex != right.classIndex ||
                a.String(a.functions[x.function].name) != b.String(b.functions[y.function].name)) {
                continue;
            }

            found = x.target == y.target && x.flags == y.flags && x.rateLimit == y.rateLimit &&
                    x.burst == y.burst && text(a, x.validator) == text(b, y.validator) &&
                    text(a, x.signature) == text(b, y.signature);
            for (usize word = 0; word < sizeof(x.requiredRefs) / sizeof(x.requiredRefs[0]);
                 ++word) {
                found = found && x.requiredRefs[word] == y.requiredRefs[word];
            }

            break;
        }

        if (!found) {
            return false;
        }
    }

    return true;
}

// 준비한 기록이 지금 기록과 같은 등록인지다(32.7절 b-D2 — 같으면 R1: 기록의 module·classIndex만
// 옮긴다).
bool R2SameClass(const detail::ScriptClassRecord& left,
                 const detail::ScriptClassRecord& right) noexcept {
    if (left.chainFields != right.chainFields || left.fields.Size() != right.fields.Size() ||
        left.scriptFields.Size() != right.scriptFields.Size() || !R2SameHooks(left, right) ||
        !R2SameBase(left, right) || !R2SameInit(left, right) || !R2SameEvents(left, right) ||
        !R2SameButtons(left, right) || !R2SameNetFields(left, right) || !R2SameRpcs(left, right) ||
        left.owned.Size() != right.owned.Size() ||
        left.overrides.Size() != right.overrides.Size() ||
        left.overridePlans.Size() != right.overridePlans.Size() ||
        left.interfaces.Size() != right.interfaces.Size()) {
        return false;
    }

    // 타입 구현 표(45장 e-D7): interface 집합이 바뀌면 새 기록·새 타입 revision이다(배치 비교
    // HasSameObjectLayout도 다르게 본다 — instance가 있으면 R3).
    for (usize at = 0; at < left.interfaces.Size(); ++at) {
        if (left.interfaces[at].interfaceType != right.interfaces[at].interfaceType ||
            left.interfaces[at].flags != right.interfaces[at].flags) {
            return false;
        }
    }

    // 엔진 재정의 표(44장 d-D10): 같은 함수 순서면 같은 기록이다(계획은 엔진 schema와 서술자로
    // 정해진다 — 모듈·body는 확정 뒤 RelinkScriptOverrides가 다시 잇는다). 항목의 소유(자기·물려
    // 받음)는 비교하지 않는다: 물려받은 G가 자기 G로 바뀌어도 계획은 같은 엔진 함수의 것이라 같고,
    // 기반이 바뀌면 파생은 따로 R2가 된다(baseChanged). Relink가 자기 항목을 Override 항목으로 찾아
    // body를 고친다.
    for (usize at = 0; at < left.overrides.Size(); ++at) {
        if (left.overrides[at].function != right.overrides[at].function ||
            left.overrides[at].kind != right.overrides[at].kind) {
            return false;
        }
    }

    for (usize at = 0; at < left.fields.Size(); ++at) {
        if (!R2SameField(left.fields[at], right.fields[at])) {
            return false;
        }
    }

    for (usize at = 0; at < left.scriptFields.Size(); ++at) {
        const detail::ScriptFieldRecord& a = *left.scriptFields[at];
        const detail::ScriptFieldRecord& b = *right.scriptFields[at];
        if (a.id != b.id || a.location.bank != b.location.bank ||
            a.location.slots != b.location.slots || a.location.at != b.location.at) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> ScriptRuntime::ReloadClasses(Span<const uint8> r2,
                                          Span<sparks::VmLinkedModule* const> linkedFor,
                                          Span<const sparks::VmReloadModule> pairs,
                                          sparks::VmReloadExecutions executions,
                                          ScriptReloadReport& report, StringBuilderBase& reason,
                                          const detail::ScriptReloadStep* step,
                                          Span<const uint8> joins, Span<const uint8> dropped,
                                          detail::ScriptRegeneration* regeneration) noexcept {
    using Out = Result<void>;
    const usize count = modules_.Size();
    detail::ScriptReloadChain* const chain = step != nullptr ? step->chain : nullptr;
    if (registeredModules_.Size() != count) {
        reason.Append("not every module registered its classes; an R2 reload needs them all "
                      "registered");
        return Out::Failure(ErrorCode::Unsupported);
    }

    // 다른 runtime과 함께 쓰는 등록은 공유 요청만 바꾼다(32.22절 b5-D1 — 모든 runtime을 한 요청으로
    // 옮긴다).
    for (usize at = 0; at < count && step == nullptr; ++at) {
        const RegisteredModule& entry = registeredModules_[at];
        if ((r2[at] != 0 || dropped[at] != 0) && entry.shared != nullptr &&
            (entry.shared->providers > 1 || entry.shared->HasOrphans())) {
            reason.AppendFormat("'{}' is loaded by another runtime on the shared type registry; "
                                "reload every runtime with ScriptTypeShare::ReloadModules",
                                entry.shared->path.View());
            return Out::Failure(ErrorCode::Unsupported);
        }
    }

    // 값 타입 먼저(32.15절 b4b-D3): 클래스 준비가 바뀐 enum·struct의 새 revision lease·배치를
    // 잡는다.
    detail::ScriptValueRevision values(*allocator_);
    values.joins = joins;
    values.dropped = dropped;
    values.chain = chain;
    if (auto staged = StageValueTypes(r2, linkedFor, values, reason); !staged) {
        return staged;
    }

    detail::ScriptRevisionStage stage(*allocator_);
    stage.linkedFor = linkedFor;
    stage.joins = joins;
    stage.pending = pairs;
    Array<detail::ScriptClassRecord*> removed(*allocator_);
    // 지운 클래스마다 합류인지와(lead가 해제한다) lead의 등록 보유 기록이다(32.22절 b5-D4).
    Array<uint8> removedJoins(*allocator_);
    Array<detail::ScriptRegistrationHolder> removedHolders(*allocator_);
    Array<uint32> order(*allocator_);
    // R2 클래스 instance의 새 이벤트 블록이다(32.11절 b3-D4 — 확정 전에 만들고 거부면 놓는다).
    struct BlockMove {
        uint64 instance = 0;
        detail::ScriptEventBlock* fresh = nullptr;
    };
    Array<BlockMove> blockMoves(*allocator_);
    const auto refuse = [&](ErrorCode error) noexcept {
        // 재생성 시작이 사라진 instance 몫을 이미 놓았다(null — 32.46절 c4d-D1).
        for (const BlockMove& move : blockMoves) {
            if (move.fresh != nullptr) {
                detail::FreeScriptEventBlock(move.fresh);
            }
        }

        blockMoves.Clear();
        for (detail::ScriptStagedClass& staged : stage.classes) {
            detail::DiscardStagedClass(*this, staged);
        }

        stage.classes.Clear();
        UndoValueTypes(values);
        return Out::Failure(error);
    };
    // 옛 기록 record의 instance 수다(one이 있으면 그 하나의 객체 — 30장 32.30절 EI6c1: R3 모양
    // 변경은 instance가 없을 때만 새 revision 등록으로 받는다, 교체할 객체가 없다).
    const auto liveOf = [&](const detail::ScriptClassRecord* record, ObjectHandle* one) noexcept {
        usize live = 0;
        instances_.ForEach([&](const uint64&, InstanceState& state) noexcept {
            if (state.record != record) {
                return;
            }

            if (one != nullptr && live == 0) {
                *one = state.object;
            }

            ++live;
        });
        return live;
    };
    // R3 재생성을 받지 못하는 까닭이다(30장 32.42절 c4b-D7 — 받으면 null).
    const auto regenerationGap = [&]() noexcept -> const char* {
#if ROCKS_WITH_EDITOR_DATA
        if (regenerationHandler_ == nullptr || regeneration == nullptr) {
            return "regenerating them needs a regeneration handler (bind the script session to a "
                   "World)";
        }

        return nullptr;
#else
        return "regenerating them needs an editor data build";
#endif
    };
    // 기반이 바뀌고 instance가 있어 재생성하는 옛 클래스 기록이다(c4b-D2 — 기록 사슬에 이것이 있는
    // instance가 재생성 집합이다).
    Array<const detail::ScriptClassRecord*> rebased(*allocator_);
    // 방금 준비한 클래스(stage 끝)를 판정한다(b-D2): 바뀌지 않았으면 준비를 버리고(R1), 범위 밖
    // 변경이면 reason과 Unsupported다.
    const auto judge = [&]() noexcept -> Out {
        detail::ScriptStagedClass& last = stage.classes[stage.classes.Size() - 1];
        const detail::ScriptClassRecord& fresh = *last.record;
        const detail::ScriptClassRecord* old = last.previous;
        const auto outOfScope = [&](const char* why, usize live = 0,
                                    const char* gap = nullptr) noexcept {
            reason.AppendFormat("Sparks class '{}' {}", fresh.name.View(), why);
            if (live != 0) {
                reason.AppendFormat(" while it has {} live objects", live);
            }

            if (gap != nullptr) {
                reason.AppendFormat("; {}", gap);
            }

            return Out::Failure(ErrorCode::Unsupported);
        };
        if (old == nullptr) {
            ++report.addedClasses;
            return Out::Success();
        }

        // 기반이 준비에 남았으면(바뀐 기반) 파생도 R2다(상속 필드를 싣는다 — TR-D7). 바뀐 값
        // 타입을 쓰는 클래스도 R2다(필드 schema는 같아도 그 연산이 새 revision을 쥔다 — b4b-D3).
        const bool baseChanged = fresh.base != nullptr && stage.Find(fresh.base->id) != nullptr;
        if (!baseChanged && !UsesRevisedValueTypes(*old, values) && R2SameClass(*old, fresh)) {
            detail::DiscardStagedClass(*this, last);
            static_cast<void>(stage.classes.TryRemoveAt(stage.classes.Size() - 1));
            return Out::Success();
        }

        // R3 모양(기반·소유 component)은 instance가 있으면 재생성이 필요하다(32.42절 c4b-D2 —
        // 기반 변경은 조건이 맞으면 재생성 집합에 넣는다). 소유 component 구성 변경은 엔진
        // subobject 표 변경이라 등록 뒤 배치 검사가 집합에 넣는다(32.47절 c5-D1 — 같으면 제자리).
        const usize live = liveOf(old, nullptr);
        if (live != 0 && !R2SameBase(*old, fresh)) {
            if (const char* gap = regenerationGap(); gap != nullptr) {
                return outOfScope("changes its base class; that needs an R3 reload (EI6c)", live,
                                  gap);
            }

            if (!rebased.TryPushBack(old)) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }
        }

        ++report.typeRevisions;
        return Out::Success();
    };

    // 준비(b-D4): 모듈 순서(기반 모듈이 먼저)로 R2 모듈의 클래스는 모두, 다른 모듈은 바뀐 기반의
    // Sparks 파생만 준비하고 곧바로 판정한다(같은 클래스의 준비를 파생이 보기 전에 버린다).
    for (usize at = 0; at < count; ++at) {
        sparks::VmLinkedModule* const linked = linkedFor[at];
        const sparks::VmLinkedModule* const now = modules_[at].Get();
        const bool joined = at < joins.Size() && joins[at] != 0;
        // 지울 모듈(32.26절 b6-D3)의 클래스는 모두 지운다(instance는 VM 제거 검사가 거부한다).
        if (dropped[at] != 0) {
            for (const UniquePtr<detail::ScriptClassRecord>& record : classes_) {
                if (record->module != now) {
                    continue;
                }

                detail::ScriptRegistrationHolder holder;
                if (!joined && !FindHolder(record->id, detail::ScriptHolderKind::Class, holder)) {
                    reason.AppendFormat("Sparks class '{}': no runtime holds its type registration",
                                        record->name.View());
                    return refuse(ErrorCode::InvalidArgument);
                }

                if (!removed.TryPushBack(record.Get()) ||
                    !removedJoins.TryPushBack(joined ? 1 : 0) ||
                    !removedHolders.TryPushBack(holder)) {
                    return refuse(ErrorCode::OutOfMemory);
                }
            }

            continue;
        }

        if (r2[at] != 0) {
            order.Clear();
            if (auto ordered = detail::ScriptClassOrder(linked->Module(), order, reason);
                !ordered) {
                return refuse(ordered.Error());
            }

            for (const uint32 index : order) {
                if (auto staged = detail::StageScriptClass(*this, *linked, index, stage, reason);
                    !staged) {
                    return refuse(staged.Error());
                }

                if (auto judged = judge(); !judged) {
                    return refuse(judged.Error());
                }
            }

            // 새 bytecode에 없는 클래스는 지운다(instance가 있으면 VM 계획이 R3로 거부한다).
            for (const UniquePtr<detail::ScriptClassRecord>& record : classes_) {
                bool kept = record->module != now;
                for (const sparks::BytecodeClass& entry : linked->Module().classes) {
                    kept = kept || R2GuidOf(entry.id) == record->id;
                }

                if (kept) {
                    continue;
                }

                detail::ScriptRegistrationHolder holder;
                if (!joined && !FindHolder(record->id, detail::ScriptHolderKind::Class, holder)) {
                    reason.AppendFormat("Sparks class '{}': no runtime holds its type registration",
                                        record->name.View());
                    return refuse(ErrorCode::InvalidArgument);
                }

                if (!removed.TryPushBack(record.Get()) ||
                    !removedJoins.TryPushBack(joined ? 1 : 0) ||
                    !removedHolders.TryPushBack(holder)) {
                    return refuse(ErrorCode::OutOfMemory);
                }
            }

            continue;
        }

        for (const UniquePtr<detail::ScriptClassRecord>& record : classes_) {
            const bool baseStaged =
                record->base != nullptr && stage.Find(record->base->id) != nullptr;
            if (record->module != now || (!baseStaged && !UsesRevisedValueTypes(*record, values))) {
                continue;
            }

            if (linked == nullptr) {
                reason.AppendFormat("Sparks class '{}' {} but its module was not rebuilt",
                                    record->name.View(),
                                    baseStaged ? "derives from a changed class"
                                               : "uses a changed Sparks enum or struct");
                return refuse(ErrorCode::Unsupported);
            }

            uint32 index = sparks::NoBytecodeIndex;
            const sparks::BytecodeModule& bytecode = linked->Module();
            for (uint32 candidate = 0; candidate < bytecode.classes.Size(); ++candidate) {
                if (R2GuidOf(bytecode.classes[candidate].id) == record->id) {
                    index = candidate;
                }
            }

            // 등록 서명이 같은 모듈이라 클래스 목록이 같다 — 없으면 서명 계약 위반이다.
            if (index == sparks::NoBytecodeIndex) {
                reason.AppendFormat("Sparks class '{}' is missing from the rebuilt module although "
                                    "its registration signature did not change",
                                    record->name.View());
                return refuse(ErrorCode::InvalidArgument);
            }

            if (auto staged = detail::StageScriptClass(*this, *linked, index, stage, reason);
                !staged) {
                return refuse(staged.Error());
            }

            if (auto judged = judge(); !judged) {
                return refuse(judged.Error());
            }
        }
    }

    // 지운 클래스의 파생이 남으면 거부한다(파생도 지워야 한다).
    for (const detail::ScriptClassRecord* gone : removed) {
        for (const UniquePtr<detail::ScriptClassRecord>& record : classes_) {
            bool alsoRemoved = false;
            for (const detail::ScriptClassRecord* other : removed) {
                alsoRemoved = alsoRemoved || other == record.Get();
            }

            if (record->base == gone && !alsoRemoved) {
                reason.AppendFormat("Sparks class '{}' is removed but '{}' still derives from it",
                                    gone->name.View(), record->name.View());
                return refuse(ErrorCode::Unsupported);
            }
        }
    }

    // 지울 VM 모듈 검사(b6-D3 — instance·남는 모듈의 import·기반이 없어야 한다)와 VM 계획(바꾸지
    // 않는다). 다시 빌드한 모듈이 없으면(추가·제거만) 계획이 없다.
    Array<const sparks::VmLinkedModule*> droppedLinks(*allocator_);
    for (usize at = 0; at < count; ++at) {
        if (dropped[at] != 0 && !droppedLinks.TryPushBack(modules_[at].Get())) {
            return refuse(ErrorCode::OutOfMemory);
        }
    }

    if (!droppedLinks.IsEmpty()) {
        if (auto checked = session_.CheckModuleRemoval(droppedLinks.View(), pairs, reason);
            !checked) {
            return refuse(checked.Error());
        }

        if (auto room = session_.ReserveModuleRemoval(droppedLinks.Size()); !room) {
            return refuse(room.Error());
        }
    }

    // 재생성 집합(c4b-D2): 기록 사슬에 기반이 바뀐 클래스가 있는 instance 전부다(VM 계획이 세는
    // 것과 같다 — 파생 포함). 첫 계획은 그들을 떠날 instance로 보는 검사다.
    // 집합 표지는 instance 상태에 둔다(32.46절 c4d-D4 — 거부 정리 DropRegeneration이 지운다).
    const auto regenerating = [&](uint64 key) noexcept {
        const InstanceState* state = instances_.Find(key);
        return state != nullptr && state->regenerating;
    };
    // instance 하나를 재생성 집합에 더한다(이미 있으면 그대로). 선언 subobject면 그 뿌리(소유
    // Actor)를 선언 subobject 부분과 함께 넣는다(32.47절 c5-D2·c5-D3).
    const auto regenerate = [&](uint64 key, InstanceState& state) noexcept -> ErrorCode {
        if (state.regenerating) {
            return ErrorCode::None;
        }

        auto found = RegenerationRoot(state.object);
        if (!found) {
            reason.AppendFormat("Sparks class '{}': the owner of an object to regenerate could not "
                                "be found ({})",
                                state.record->name.View(), ErrorCodeName(found.Error()));
            return found.Error();
        }

        uint64 rootKey = key;
        InstanceState* root = &state;
        if (found.Value() != state.object) {
            auto encoded = host_.ToVm(found.Value());
            root = encoded ? instances_.Find(encoded.Value()) : nullptr;
            if (root == nullptr) {
                reason.AppendFormat("Sparks class '{}' has objects owned by an object that is not "
                                    "a Sparks object of this runtime; regenerating them is not "
                                    "supported",
                                    state.record->name.View());
                return ErrorCode::Unsupported;
            }

            rootKey = encoded.Value();
        }

        if (!root->regenerating) {
            detail::ScriptRegenerationItem item(*allocator_);
            item.vm = rootKey;
            item.old = root->object;
            item.record = root->record;
            root->regenerating = true;
            const Result<void> listed = ListRegenerationParts(item);
            if (!regeneration->items.TryPushBack(Move(item))) {
                // 버리는 item의 표지를 지운다(DropRegeneration은 이 item을 보지 못한다).
                root->regenerating = false;
                for (const detail::ScriptRegenerationPart& part : item.parts) {
                    InstanceState* const marked = part.script ? instances_.Find(part.vm) : nullptr;
                    if (marked != nullptr) {
                        marked->regenerating = false;
                    }
                }

                return ErrorCode::OutOfMemory;
            }

            if (!listed) {
                return listed.Error();
            }
        }

        // 선언 subobject인데 뿌리의 부분 목록에 없다(소유 필드를 비웠다 — 파괴 중).
        if (!state.regenerating) {
            reason.AppendFormat("Sparks class '{}' has an object that is not listed among the "
                                "declared components of its owner; regenerating it is not "
                                "supported",
                                state.record->name.View());
            return ErrorCode::Unsupported;
        }

        return ErrorCode::None;
    };
    Array<uint32> leaving(*allocator_);
    if (!rebased.IsEmpty()) {
        ErrorCode listed = ErrorCode::None;
        instances_.ForEach([&](const uint64& key, InstanceState& state) noexcept {
            bool hit = false;
            for (const detail::ScriptClassRecord* chain = state.record; chain != nullptr;
                 chain = chain->base) {
                for (const detail::ScriptClassRecord* marked : rebased) {
                    hit = hit || marked == chain;
                }
            }

            if (hit && listed == ErrorCode::None) {
                listed = regenerate(key, state);
                if (listed == ErrorCode::None && !leaving.TryPushBack(session_.Find(key))) {
                    listed = ErrorCode::OutOfMemory;
                }
            }
        });
        if (listed != ErrorCode::None) {
            return refuse(listed);
        }
    }

    sparks::VmReloadPlan plan(*allocator_);
    if (!pairs.IsEmpty()) {
        if (auto planned = session_.PlanReload(pairs, executions, plan, reason, droppedLinks.View(),
                                               leaving.View());
            !planned) {
            return refuse(planned.Error());
        }
    }

    // 확정이 실패하지 않도록 자리를 먼저 잡는다(b-D5 3).
    usize changed = 0;
    usize orphans = 0; // retired로 옮길 고아 보유 기록(32.22절 b5-D4)
    for (const detail::ScriptStagedClass& staged : stage.classes) {
        changed += staged.previous != nullptr ? 1 : 0;
        orphans += staged.holder.orphanModule != nullptr ? 1 : 0;
    }

    for (const detail::ScriptRegistrationHolder& holder : removedHolders) {
        orphans += holder.orphanModule != nullptr ? 1 : 0;
    }

    const usize added = stage.classes.Size() - changed;
    usize affected = 0;
    bool reserved = true;
    instances_.ForEach([&](const uint64& key, InstanceState& state) noexcept {
        if (regenerating(key)) {
            return;
        }

        for (const detail::ScriptStagedClass& staged : stage.classes) {
            if (staged.previous != nullptr && staged.previous == state.record) {
                ++affected;
                reserved = reserved &&
                           static_cast<bool>(state.dirty.TryReserve(staged.record->chainFields));
            }
        }
    });
    Array<TypeLease> leases(*allocator_);
    Array<detail::ScriptClassRecord*> fresh(*allocator_);
    if (!reserved || !classes_.TryReserve(classes_.Size() + added) ||
        !retiredClasses_.TryReserve(retiredClasses_.Size() + changed + removed.Size() + orphans) ||
        !pendingReplacements_.TryReserve(pendingReplacements_.Size() + affected) ||
        !leases.TryReserve(stage.classes.Size()) || !fresh.TryReserve(stage.classes.Size()) ||
        !ReserveValueTypes(values) || !revisedTypes_.TryReserve(revisedTypes_.Size() + changed) ||
        (chain != nullptr && !chain->revised.TryReserve(chain->revised.Size() + changed))) {
        return refuse(ErrorCode::OutOfMemory);
    }

    // 이벤트 블록이 있는 instance마다 새 revision의 블록을 미리 만든다(b3-D4). 발행 중인 블록은
    // 옮길 수 없다(reload는 발행 밖이어야 한다).
    ErrorCode blocked = ErrorCode::None;
    instances_.ForEach([&](const uint64& key, InstanceState& state) noexcept {
        if (state.events == nullptr || blocked != ErrorCode::None || regenerating(key)) {
            return;
        }

        for (const detail::ScriptStagedClass& staged : stage.classes) {
            if (staged.previous == nullptr || staged.previous != state.record) {
                continue;
            }

            if (detail::ScriptEventBlockBusy(state.events)) {
                blocked = ErrorCode::WrongContext;
                return;
            }

            auto made = detail::MakeScriptEventBlock(*this, *staged.record);
            if (!made) {
                blocked = made.Error();
                return;
            }

            if (!blockMoves.TryPushBack(BlockMove{key, made.Value()})) {
                detail::FreeScriptEventBlock(made.Value());
                blocked = ErrorCode::OutOfMemory;
                return;
            }
        }
    });
    if (blocked == ErrorCode::WrongContext) {
        reason.Append("a Sparks event of a changed class is being raised; reload outside the "
                      "event broadcast");
    }

    if (blocked != ErrorCode::None) {
        return refuse(blocked);
    }

    // 공유 모듈 항목의 등록 서명은 새 revision 것이 된다(다음 합류의 열쇠 — a-D3).
    Array<uint8> signature(*allocator_);
    for (usize at = 0; at < count; ++at) {
        detail::ScriptSharedModule* const shared = registeredModules_[at].shared;
        if (r2[at] != 0 && shared != nullptr &&
            (!detail::RegistrationSignature(linkedFor[at]->Module(), signature) ||
             !shared->signature.TryReserve(signature.Size()))) {
            return refuse(ErrorCode::OutOfMemory);
        }
    }

    // TypeRegistry(b-D5 1): 기반부터 새 revision·새 등록. 되돌리기는 파생부터(역순) 새 revision을
    // RevertRevision으로 걷어 옛 revision을 다시 현재로 둔다(32.15절 b4b-D2 — 옛 token이 다시
    // 유효하고 revision 번호를 쓰지 않는다). 새 revision lease를 먼저 놓는다. 등록은 보유 기록의
    // token으로 바꾸고(32.22절 b5-D4), 합류 클래스는 lead가 등록한 새 revision lease만 쥔다(b5-D3).
    const auto undoTypes = [&]() noexcept {
        leases.Clear();
        for (usize at = stage.classes.Size(); at > 0; --at) {
            detail::ScriptStagedClass& staged = stage.classes[at - 1];
            if (!staged.registered) {
                continue;
            }

            staged.registered = false;
            if (staged.previous == nullptr) {
                if (auto removed = types_->Unregister(staged.token); !removed) {
                    Log::Error(LogScriptReloadClasses,
                               "Sparks class {Class}: rollback of its reload registration failed "
                               "({Error})",
                               staged.record->name.View(), ErrorCodeName(removed.Error()));
                    platform::Fatal("Rollback of a Sparks class added by a reload failed");
                }

                continue;
            }

            auto back = types_->RevertRevision(staged.token, staged.previousLease);
            if (!back) {
                Log::Error(LogScriptReloadClasses,
                           "Sparks class {Class}: rollback of its type revision failed ({Error})",
                           staged.record->name.View(), ErrorCodeName(back.Error()));
                platform::Fatal("Rollback of a Sparks class revision failed");
            }

            *staged.holder.token = back.Value();
        }
    };
    // 새 revision 등록과 배치 비교다(실패는 등록을 걷고 오류를 돌려준다).
    const auto registerTypes = [&]() noexcept -> ErrorCode {
        for (detail::ScriptStagedClass& staged : stage.classes) {
            const StringView name = staged.record->name.View();
            if (!staged.joined) {
                RuntimeTypeOps ops = staged.ops;
                auto token =
                    staged.previous != nullptr
                        ? types_->RegisterRevision(*staged.holder.token, staged.schema, Move(ops))
                        : types_->Register(staged.schema, Move(ops));
                if (!token) {
                    detail::AppendClassRefusal(reason, name, staged.schema, token.Error(),
                                               "its new revision");
                    undoTypes();
                    return token.Error();
                }

                staged.token = token.Value();
                staged.registered = true;
                if (chain != nullptr && staged.previous != nullptr) {
                    static_cast<void>(chain->revised.TryPushBack(detail::ScriptReloadChain::Revised{
                        staged.record->id, staged.previousLease.Revision()})); // 예약했다
                }
            }

            auto lease = types_->Acquire(staged.record->id);
            if (!lease) {
                reason.AppendFormat(
                    "Sparks class '{}': its new revision could not be acquired ({})", name,
                    ErrorCodeName(lease.Error()));
                undoTypes();
                return lease.Error();
            }

            // 엔진 배치가 바뀌면 instance를 제자리에서 바꿀 수 없다(R3 — 32.30절 EI6c1: instance가
            // 없으면 받는다). 합류 runtime은 옛 revision lease가 없어 자기 instance 객체의 lease로
            // 본다.
            ObjectHandle one;
            const usize live = staged.previous != nullptr ? liveOf(staged.previous, &one) : 0;
            bool sameLayout = true;
            if (live != 0 && !staged.joined) {
                sameLayout = lease.Value().HasSameObjectLayout(staged.previousLease);
            } else if (live != 0) {
                auto held = host_.Registry().AcquireType(host_.Access(), one);
                sameLayout = held && lease.Value().HasSameObjectLayout(held.Value());
            }

            // 배치가 바뀐 클래스의 instance는 조건이 맞으면 재생성 집합이다(c4b-D2 — VM은 그들을
            // 거부하지 않으므로 떠날 instance가 아니어도 된다, 시작 뒤 계획을 다시 세운다).
            const char* const gap = sameLayout ? nullptr : regenerationGap();
            if (!sameLayout && gap != nullptr) {
                reason.AppendFormat(
                    "Sparks class '{}' changes the engine object layout; that needs an "
                    "R3 reload (EI6c) while it has {} live objects; {}",
                    name, live, gap);
                lease.Value().Reset(); // 되돌리기 전에 새 revision을 놓는다
                undoTypes();
                return ErrorCode::Unsupported;
            }

            if (!sameLayout) {
                ErrorCode listed = ErrorCode::None;
                instances_.ForEach([&](const uint64& key, InstanceState& state) noexcept {
                    if (state.record == staged.previous && listed == ErrorCode::None) {
                        listed = regenerate(key, state);
                    }
                });
                if (listed != ErrorCode::None) {
                    lease.Value().Reset();
                    undoTypes();
                    return listed;
                }
            }

            static_cast<void>(leases.TryPushBack(Move(lease.Value()))); // 예약했다
        }

        return ErrorCode::None;
    };
    if (const ErrorCode registered = registerTypes(); registered != ErrorCode::None) {
        return refuse(registered);
    }

    // 재생성 시작(c4b-D2 — 되돌릴 수 없는 첫 단계): 옛 객체를 기록·값 보관·종료하고 VM에서 뗀다.
    // 그 뒤 실패는 호출자가 옛 revision으로 새 객체를 만든다(c4-D6). 종료 동안 바뀌는 클래스(준비의
    // 옛 기록·지울 기록)의 새 객체는 Attach가 거부한다(32.44절 c4c-D1 — 새 revision lease를 쥔
    // 객체가 생기면 되돌릴 수 없다). 그래도 생존 instance 수가 바뀌면 계약 위반으로 거부한다.
    // 계획은 언제나 다시 세운다.
    sparks::VmReloadPlan replanned(*allocator_);
    sparks::VmReloadPlan* active = &plan;
    if (regeneration != nullptr && !regeneration->items.IsEmpty()) {
        // 재생성 뿌리의 실행 중 component를 부분으로 더한다(32.62절 c5c3-D2 — 집합이 다 찬 뒤).
        if (auto absorbed = AbsorbRuntimeParts(*regeneration, reason); !absorbed) {
            undoTypes();
            return refuse(absorbed.Error());
        }

        const auto survivors = [&]() noexcept {
            usize count = 0;
            instances_.ForEach([&](const uint64& key, InstanceState& state) noexcept {
                for (const detail::ScriptStagedClass& staged : stage.classes) {
                    if (staged.previous != nullptr && staged.previous == state.record &&
                        !regenerating(key)) {
                        ++count;
                    }
                }
            });
            return count;
        };
        regeneration->frozen.Clear();
        bool frozen = static_cast<bool>(
            regeneration->frozen.TryReserve(stage.classes.Size() + removed.Size()));
        // 새로 더한 클래스는 새 기록이다(32.48절 c4e-D4 — 등록이 종료 앞이라 거부 되돌리기의
        // 등록 해제를 그 객체의 lease가 막지 않게).
        for (const detail::ScriptStagedClass& staged : stage.classes) {
            const detail::ScriptClassRecord* const held =
                staged.previous != nullptr ? staged.previous : staged.record.Get();
            if (frozen) {
                static_cast<void>(regeneration->frozen.TryPushBack(held)); // 예약했다
            }
        }

        for (const detail::ScriptClassRecord* gone : removed) {
            if (frozen) {
                static_cast<void>(regeneration->frozen.TryPushBack(gone)); // 예약했다
            }
        }

        if (!frozen) {
            undoTypes();
            return refuse(ErrorCode::OutOfMemory);
        }

        const usize before = survivors();
        if (auto begun = BeginRegeneration(*regeneration, reason); !begun) {
            undoTypes();
            return refuse(begun.Error());
        }

        // 사라진 instance 몫으로 만든 이벤트 블록을 놓는다(종료가 떼었다).
        for (BlockMove& move : blockMoves) {
            if (move.fresh != nullptr && instances_.Find(move.instance) == nullptr) {
                detail::FreeScriptEventBlock(move.fresh);
                move.fresh = nullptr;
            }
        }

        // 종료 hook이 남는 instance에 처음 구독·바인딩해 옛 기록으로 만든 이벤트 블록도 새 revision
        // 블록을 만든다(32.46절 c4d-D2 — 없으면 확정 뒤 새 기록 번호로 옛 크기 블록을 읽는다).
        HashSet<uint64> moving(*allocator_);
        ErrorCode late =
            moving.Reserve(blockMoves.Size()) ? ErrorCode::None : ErrorCode::OutOfMemory;
        for (const BlockMove& move : blockMoves) {
            if (late == ErrorCode::None && move.fresh != nullptr && !moving.Add(move.instance)) {
                late = ErrorCode::OutOfMemory;
            }
        }

        instances_.ForEach([&](const uint64& key, InstanceState& state) noexcept {
            if (late != ErrorCode::None || state.events == nullptr || moving.Contains(key)) {
                return;
            }

            for (const detail::ScriptStagedClass& staged : stage.classes) {
                if (staged.previous == nullptr || staged.previous != state.record) {
                    continue;
                }

                auto made = detail::MakeScriptEventBlock(*this, *staged.record);
                if (!made) {
                    late = made.Error();
                    return;
                }

                if (!blockMoves.TryPushBack(BlockMove{key, made.Value()})) {
                    detail::FreeScriptEventBlock(made.Value());
                    late = ErrorCode::OutOfMemory;
                    return;
                }
            }
        });
        if (late != ErrorCode::None) {
            undoTypes();
            return refuse(late);
        }

        if (survivors() != before) {
            reason.Append("a script hook made an object of a changed Sparks class while objects "
                          "were ended for regeneration");
            undoTypes();
            return refuse(ErrorCode::Busy);
        }

        if (!pairs.IsEmpty()) {
            if (auto planned =
                    session_.PlanReload(pairs, executions, replanned, reason, droppedLinks.View());
                !planned) {
                undoTypes();
                return refuse(planned.Error());
            }

            active = &replanned;
        }
    }

    // VM 적용(b-D5 2). 공유 요청이면 진행 문이 다음 runtime을 reload한다(32.22절 b5-D3 — 모두 임시
    // 반영에 성공해야 안쪽부터 확정한다).
    sparks::VmReloadGate gate;
    if (step != nullptr) {
        gate.proceed = &ScriptRuntime::ProceedReload;
        gate.context = const_cast<detail::ScriptReloadStep*>(step);
    }

    if (pairs.IsEmpty()) {
        // 적용할 VM 계획이 없다 — 사슬의 다음 runtime은 여기서 부른다(32.22절 b5-D3).
        const ErrorCode proceeded = step != nullptr ? ProceedReload(gate.context) : ErrorCode::None;
        if (proceeded != ErrorCode::None) {
            undoTypes();
            return refuse(proceeded);
        }
    } else {
        auto applied = session_.ApplyReload(*active, gate);
        if (!applied) {
            if (reason.View().IsEmpty()) {
                reason.Append("the VM could not apply the reload");
            }

            undoTypes();
            return refuse(applied.Error());
        }

        report.vm = applied.Value();
    }

    // 지울 VM 모듈을 뺀다(b6-D3 — 실패하지 않는다, 검사·자리 예약 뒤 session을 바꾼 것은 reload
    // 적용뿐이다).
    if (!droppedLinks.IsEmpty()) {
        session_.RemoveModules(droppedLinks.View());
    }

    // 값 타입 기록 교체(b4b-D4 — 실패하지 않는다).
    CommitValueTypes(values);
    // 기록 교체(b-D5 3 — 실패하지 않는다).
    for (detail::ScriptStagedClass& staged : stage.classes) {
        detail::ScriptClassRecord* const record = staged.record.Get();
        record->token = staged.token;
        record->registration = !staged.joined;
        record->registered = true;
        static_cast<void>(fresh.TryPushBack(record)); // 예약했다
        shared_[record->shared] = record;
        if (staged.previous == nullptr) {
            usize module = 0;
            while (linkedFor[module] != record->module) {
                ++module;
            }

            const usize position = registeredModules_[module].classEnd;
            static_cast<void>(classes_.TryInsert(Move(staged.record), position)); // 예약했다
            for (usize later = module; later < registeredModules_.Size(); ++later) {
                ++registeredModules_[later].classEnd;
            }

            continue;
        }

        static_cast<void>(revisedTypes_.TryPushBack(record->id)); // 예약했다(f3-D6)
        // 옛 revision 번호다: 합류는 lead가 사슬에 남겼고, lead는 등록 보유 기록을 넘겨받는다
        // (32.22절 b5-D4).
        uint32 previousRevision = 0;
        if (staged.joined) {
            if (chain == nullptr || !chain->PreviousOf(record->id, previousRevision)) {
                platform::Fatal("A joined Sparks class has no revision from its lead runtime");
            }
        } else {
            previousRevision = staged.previousLease.Revision();
            AdoptHolder(staged.holder, detail::ScriptHolderKind::Class, previousRevision);
        }

        detail::ScriptClassRecord* const old = staged.previous;
        for (UniquePtr<detail::ScriptClassRecord>& slot : classes_) {
            if (slot.Get() == old) {
                session_.ReleaseInitialValues(old->initial);
                old->captured = false;
                static_cast<void>(retiredClasses_.TryPushBack(
                    RetiredClass{Move(slot), previousRevision, false})); // 예약했다
                slot = Move(staged.record);
                break;
            }
        }

        for (const UniquePtr<detail::ScriptClassRecord>& other : classes_) {
            if (other->base == old) {
                other->base = record;
            }
        }

        instances_.ForEach([&](const uint64& key, InstanceState& state) noexcept {
            if (state.record != old) {
                return;
            }

            state.record = record;
            for (BlockMove& move : blockMoves) {
                if (move.instance == key && move.fresh != nullptr) {
                    detail::MoveScriptEventBlock(state.events, *old, move.fresh, *record);
                    state.events = move.fresh;
                    move.fresh = nullptr;
                }
            }
        });
    }

    // 새 클래스는 모듈 범위 끝에 들어갔다. 이미 있던 클래스가 새 클래스를 기반으로 삼게 되면(R3
    // — 32.31절 c1-D3) 기반이 파생 뒤에 놓여 역순 해제(LeaveModule)가 기반을 먼저 해제하려 한다
    // — 새 클래스를 그 첫 파생 앞으로 옮긴다(할당 없음).
    for (detail::ScriptStagedClass& staged : stage.classes) {
        if (staged.previous != nullptr) {
            continue;
        }

        const detail::ScriptClassRecord* const added = fresh[&staged - stage.classes.Data()];
        usize from = 0;
        while (classes_[from].Get() != added) {
            ++from;
        }

        usize to = from;
        for (usize at = 0; at < from && to == from; ++at) {
            for (const detail::ScriptClassRecord* chain = classes_[at]->base; chain != nullptr;
                 chain = chain->base) {
                if (chain == added) {
                    to = at;
                    break;
                }
            }
        }

        if (to == from) {
            continue;
        }

        UniquePtr<detail::ScriptClassRecord> moved = Move(classes_[from]);
        for (usize at = from; at > to; --at) {
            classes_[at] = Move(classes_[at - 1]);
        }

        classes_[to] = Move(moved);
    }

    // 지운 클래스(b-D5 6): 파생부터 해제한다. instance가 없으니(VM 계획) Busy는 계약 위반 —
    // 원인을 남기고 프레임 끝에 다시 해제한다. 합류는 해제하지 않고(lead가 바깥에서 나중에
    // 해제한다), lead는 보유 기록의 token으로 해제하고 그 기록을 넘겨받는다(32.22절 b5-D3·b5-D4).
    for (usize at = removed.Size(); at > 0; --at) {
        detail::ScriptClassRecord* const record = removed[at - 1];
        uint32 revision = 0;
        if (auto lease = types_->Acquire(record->id); lease) {
            revision = lease.Value().Revision();
        }

        shared_[record->shared] = nullptr;
        bool unregistered = true;
        if (removedJoins[at - 1] == 0) {
            const detail::ScriptRegistrationHolder& holder = removedHolders[at - 1];
            record->token = *holder.token;
            const auto released = types_->Unregister(record->token);
            unregistered = static_cast<bool>(released);
            if (released) {
                share_->RemoveClass(record->shared);
            } else {
                Log::Error(LogScriptReloadClasses,
                           "Sparks class {Class} was removed by a reload but the type registry "
                           "still holds it ({Error}); it is unregistered at a later frame end",
                           record->name.View(), ErrorCodeName(released.Error()));
            }

            AdoptHolder(holder, detail::ScriptHolderKind::Class, revision);
        }

        session_.ReleaseInitialValues(record->initial);
        record->captured = false;
        usize position = 0;
        while (classes_[position].Get() != record) {
            ++position;
        }

        static_cast<void>(retiredClasses_.TryPushBack(
            RetiredClass{Move(classes_[position]), revision, !unregistered})); // 예약했다
        static_cast<void>(classes_.TryRemoveAt(position));
        for (RegisteredModule& entry : registeredModules_) {
            if (entry.classEnd > position) {
                --entry.classEnd;
            }
        }

        ++report.removedClasses;
    }

    for (usize at = 0; at < count; ++at) {
        detail::ScriptSharedModule* const shared = registeredModules_[at].shared;
        if (r2[at] != 0 && shared != nullptr) {
            static_cast<void>(detail::RegistrationSignature(linkedFor[at]->Module(),
                                                            shared->signature)); // 예약했다
        }
    }

    // 캡처를 새 revision으로 다시 만든다(b-D5 4 — 배치가 바뀌었다). 실패는 원인을 남기고 attach가
    // `$init`을 돌린다. 소유 component 초안의 대조는 모든 기록이 새 모듈로 옮겨진 뒤
    // ReloadModulesIn이 한다(바뀌지 않은 component 클래스의 기록은 아직 옛 모듈이다).
    for (detail::ScriptClassRecord* record : fresh) {
        RecaptureInitialValues(*record);
    }

    // 확정한 기록은 모두 캡처를 시도했다(32.61절 c5b5-D2). 남은 미룬 캡처는 계약 위반이다 — 그
    // 기록의 선언 component 기본값 요청이 끝없이 Busy가 되므로 크게 알리고 캡처 없음으로 둔다.
    for (const UniquePtr<detail::ScriptClassRecord>& record : classes_) {
        if (record->captureDeferred) {
            Log::Error(LogScriptReloadClasses,
                       "Sparks class {Class} was committed by a reload without capturing its "
                       "initial values; its declared component defaults have no record",
                       record->name.View());
            record->captureDeferred = false;
        }
    }

    // instance 교체(b-D5 5): Busy·할당 실패면 교체 대기다(b-D3 덕에 그동안도 필드가 맞다). 이미
    // 기다리는 객체는 항목을 하나만 둔다.
    if (host_.Bound()) {
        instances_.ForEach([&](const uint64&, InstanceState& state) noexcept {
            for (usize at = 0; at < fresh.Size(); ++at) {
                if (state.record != fresh[at]) {
                    continue;
                }

                auto replaced = ReplaceObjectRevision(state.object, leases[at]);
                if (replaced) {
                    ++report.replacedObjects;
                    continue;
                }

                bool waiting = false;
                for (const PendingReplacement& pending : pendingReplacements_) {
                    waiting = waiting || pending.object == state.object;
                }

                if (!waiting) {
                    static_cast<void>(pendingReplacements_.TryPushBack(
                        PendingReplacement{state.object, state.record->id})); // 예약했다
                }

                Log::Warning(LogScriptReloadClasses,
                             "Sparks object of class {Class} keeps its old type revision until a "
                             "later frame end ({Error})",
                             state.record->name.View(), ErrorCodeName(replaced.Error()));
            }
        });
    }

    // 탐침 객체 대조(ProbeDefaults)는 하지 않는다(32.8절 — 탐침은 수집 전까지 instance로 남아 교체
    // 대기·클래스 삭제 거부를 낳고, 전체 수집은 프레임을 막는다).
    // 옛 revision lease를 놓아 TypeRegistry가 회수할 수 있게 한다(b-D6).
    leases.Clear();
    stage.classes.Clear();
    // 기록 교체가 모든 새 블록을 instance에 넘겼다 — 남으면 계약 위반이라 원인을 남기고 놓는다.
    for (const BlockMove& move : blockMoves) {
        if (move.fresh != nullptr) {
            Log::Error(LogScriptReloadClasses,
                       "A Sparks event block made for a reload was not handed to its instance");
            detail::FreeScriptEventBlock(move.fresh);
        }
    }

    report.pendingReplacements = static_cast<uint32>(pendingReplacements_.Size());
    return Out::Success();
}

void ScriptRuntime::RecaptureInitialValues(detail::ScriptClassRecord& record) noexcept {
    session_.ReleaseInitialValues(record.initial);
    auto captured =
        session_.CaptureInitialValues(*record.module, record.classIndex, record.initial);
    record.captured = captured && captured.Value() == sparks::VmCaptureOutcome::Captured;
    record.captureDeferred = false;
    if (!captured) {
        Log::Warning(LogScriptReloadClasses,
                     "Sparks class {Class}: initial values were not captured after the reload "
                     "({Error}); new objects run its initializer",
                     record.name.View(), ErrorCodeName(captured.Error()));
    }
}

void ScriptRuntime::MatchOwnedComponents(detail::ScriptClassRecord& record) noexcept {
    if (record.owned.IsEmpty()) {
        return;
    }

    for (detail::ScriptOwnedComponent& owned : record.owned) {
        owned.draft = sparks::NoBytecodeIndex;
    }

    StringBuilder<256> why(*allocator_);
    if (auto matched = detail::MatchScriptComponentDrafts(*this, record, why); !matched) {
        Log::Error(LogScriptReloadClasses,
                   "Sparks class {Class}: owned components were not matched after the reload "
                   "({Error}): {Reason}",
                   record.name.View(), ErrorCodeName(matched.Error()), why.View());
    }
}

void ScriptRuntime::ReleaseRetiredClasses() noexcept {
    for (usize at = retiredClasses_.Size(); at > 0; --at) {
        RetiredClass& retired = retiredClasses_[at - 1];
        if (retired.unregister) {
            if (!types_->Unregister(retired.record->token)) {
                continue;
            }

            share_->RemoveClass(retired.record->shared);
            retired.unregister = false;
        }

        if (types_->HasRevision(retired.record->id, retired.revision)) {
            continue;
        }

        static_cast<void>(retiredClasses_.TryRemoveAt(at - 1));
    }

    share_->ReleaseKept();
}

Result<void> ScriptRuntime::ReplaceObjectRevision(ObjectHandle object,
                                                  const TypeLease& revision) noexcept {
    ObjectRegistry& registry = host_.Registry();
    const ObjectAccessContext& access = host_.Access();
    ExternalTickDefaults previous;
    {
        auto current = registry.AcquireType(access, object);
        if (!current) {
            return Result<void>::Failure(current.Error());
        }

        previous = current.Value().Ops().externalInstance.tickDefaults;
    }

    if (auto replaced = registry.ReplaceRevision(access, object, revision); !replaced) {
        return Result<void>::Failure(replaced.Error());
    }

    if (revisionObserver_ != nullptr) {
        revisionObserver_(revisionObserverUser_, object, previous);
    }

    return Result<void>::Success();
}

void ScriptRuntime::NoteRetriedType(TypeId type) noexcept {
    for (const TypeId seen : retriedTypes_) {
        if (seen == type) {
            return;
        }
    }

    if (!retriedTypes_.TryPushBack(type)) {
        retriedTypesIncomplete_ = true;
        Log::Error(
            LogScriptReloadClasses,
            "The class of a Sparks object whose revision was replaced at frame end could not "
            "be recorded for the editor (OutOfMemory); its next edit changes are incomplete");
    }
}

void ScriptRuntime::RetryReplacements() noexcept {
    if (!host_.Bound()) {
        pendingReplacements_.Clear();
        return;
    }

    for (usize at = pendingReplacements_.Size(); at > 0; --at) {
        const PendingReplacement pending = pendingReplacements_[at - 1];
        auto lease = types_->Acquire(pending.type);
        if (lease) {
            auto replaced = ReplaceObjectRevision(pending.object, lease.Value());
            if (!replaced && (replaced.Error() == ErrorCode::Busy ||
                              replaced.Error() == ErrorCode::OutOfMemory)) {
                continue;
            }

            if (replaced) {
                NoteRetriedType(pending.type);
            }

            // 객체가 없어졌거나(StaleHandle·Destroyed) 이미 새 revision이면(InvalidArgument) 할
            // 일이 없다. 그 밖은 원인을 남기고 대기에서 뺀다.
            if (!replaced && replaced.Error() != ErrorCode::StaleHandle &&
                replaced.Error() != ErrorCode::Destroyed &&
                replaced.Error() != ErrorCode::InvalidArgument) {
                Log::Warning(LogScriptReloadClasses,
                             "Sparks object revision replacement was given up ({Error})",
                             ErrorCodeName(replaced.Error()));
            }
        } else {
            Log::Warning(LogScriptReloadClasses,
                         "Sparks object revision replacement was given up: its class is no longer "
                         "registered ({Error})",
                         ErrorCodeName(lease.Error()));
        }

        static_cast<void>(pendingReplacements_.TryRemoveAt(at - 1));
    }
}

} // namespace rocks
