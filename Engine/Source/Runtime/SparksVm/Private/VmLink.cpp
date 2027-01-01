#include <Platform/Memory.h>
#include <SparksVm/Opcode.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmHost.h>

#include "VmLibrary.h"

// 링크다(Docs/Design/SparksVm.ko.md 6.1절, LC5d1): 참조 표를 처음부터 끝까지 한 번 묶고(언어
// 함수는 VM 구현 표, native·필드·문맥·리터럴은 host), 필드 명령의 배치를 묶음과 대조한다. 하나라도
// 못 묶으면 모듈 전체를 거부한다.

namespace rocks::sparks {

namespace {

constexpr usize VmLinkReasonBytes = 256;
constexpr uint8 VmLinkRefBank = static_cast<uint8>(BytecodeBank::Ref);
constexpr uint8 VmLinkBufBank = static_cast<uint8>(BytecodeBank::Buf);

// 참조 쓰기 표지 비트다(ScriptRuntime 10장 g-D6 — 일반 쓰기·생성 쓰기).
constexpr uint8 OrdinaryWrite = 1;
constexpr uint8 InitializedWrite = 2;
// Changed handler가 감시하는 Field 참조다(경로 마지막 마디 — ScriptRuntime 18절 e1-D1).
constexpr uint8 WatchedField = 4;

// 생성 쓰기 묶음의 종류다(NEWC 뒤는 객체 필드 SETF, NEWS 뒤는 struct 멤버 SETSF만 잇는다 — 결과
// 레지스터의 bank가 다르다).
enum class Construction : uint8 {
    None,
    Object,
    Struct
};

constexpr usize TargetBits = 64;

// function의 분기 대상(JMP·BRT·BRF·TRY 거리, switch 표의 대상)을 targets 비트에 표시한다 —
// verifier가 모두 함수 안 명령 시작임을 봤다. 분기 대상에서는 생성 쓰기 묶음이 끊긴다(다른 경로로
// 들어오면 그 레지스터가 이미 공개된 값일 수 있다).
Result<void> MarkBranchTargets(const BytecodeModule& module, const BytecodeFunction& function,
                               Array<uint64>& targets) noexcept {
    const usize words = (function.wordCount + TargetBits - 1) / TargetBits;
    if (auto resized = targets.TryResize(words); !resized) {
        return resized;
    }

    for (usize index = 0; index < words; ++index) {
        targets[index] = 0;
    }

    const auto mark = [&](int64 address) noexcept {
        if (address >= 0 && address < static_cast<int64>(function.wordCount)) {
            const usize at = static_cast<usize>(address);
            targets[at / TargetBits] |= uint64(1) << (at % TargetBits);
        }
    };
    for (uint32 address = 0; address < function.wordCount; ++address) {
        const uint32 word = module.words[function.firstWord + address];
        const Opcode op = DecodeOpcode(word);
        if (op == Opcode::Jmp || op == Opcode::Brt || op == Opcode::Brf) {
            mark(static_cast<int64>(address) + 1 + DecodeSBx(word));
        } else if (op == Opcode::TryS || op == Opcode::TryB) {
            mark(static_cast<int64>(address) + 2 +
                 DecodeSAx(module.words[function.firstWord + address + 1]));
        }

        if (InfoOf(op).extra) {
            ++address; // EXTRA 단어는 명령이 아니다
        }
    }

    for (uint32 index = function.firstSwitch; index < function.firstSwitch + function.switchCount;
         ++index) {
        const BytecodeSwitchTable& table = module.switches[index];
        mark(table.defaultTarget);
        for (uint32 at = table.firstCase; at < table.firstCase + table.caseCount; ++at) {
            mark(module.cases[at].target);
        }
    }

    return Result<void>::Success();
}

// host가 묶는 참조인지다(TYPE이 없는 Type·StructField — 엔진 타입·Sparks 클래스 — 포함, 6.5절).
bool HostBound(const BytecodeRef& ref) noexcept {
    const BytecodeRefKind kind = ref.kind;
    return kind == BytecodeRefKind::NativeFunction || kind == BytecodeRefKind::NativeBaseFunction ||
           kind == BytecodeRefKind::Field || kind == BytecodeRefKind::Context ||
           kind == BytecodeRefKind::Literal || kind == BytecodeRefKind::VirtualFunction ||
           ((kind == BytecodeRefKind::Type || kind == BytecodeRefKind::StructField) &&
            ref.detail == NoBytecodeIndex);
}

// 이름의 첫 ':' 위치다(없으면 글자 수 — `<경로>:` 접두의 끝).
usize PathEnd(StringView name) noexcept {
    for (usize at = 0; at < name.ByteCount(); ++at) {
        if (name.Data()[at] == ':') {
            return at;
        }
    }

    return name.ByteCount();
}

// 다른 모듈 Sparks 클래스 필드 참조(`<경로>:Class.Field`)다 — LinkImports가 푼다(ScriptRuntime
// 34장 32.92절 EI6e4 e4-D2). 엔진 필드 이름은 schema 식별자라 ':'가 없다.
bool ForeignField(const BytecodeModule& module, const BytecodeRef& ref) noexcept {
    if (ref.kind != BytecodeRefKind::Field) {
        return false;
    }

    const StringView name = module.String(ref.name);
    return PathEnd(name) < name.ByteCount();
}

// 클래스 필드의 원소 수 상한이다(LocalField::elementLimit).
uint32 ElementLimitOf(const BytecodeModule& module, uint32 field) noexcept {
    if (BytecodeNetContainerOf(module.String(module.classFields[field].type)) ==
        BytecodeNetContainer::None) {
        return 0;
    }

    for (const BytecodeNetField& net : module.netFields) {
        if (net.owner == BytecodeEditOwner::ClassField && net.field == field && net.maxCount != 0) {
            return net.maxCount;
        }
    }

    return BytecodeNetContainerDefaultCount;
}

// 표 번호의 글자다(없으면 빈 글자).
StringView TextOf(const BytecodeModule& module, uint32 index) noexcept {
    return index == NoBytecodeIndex ? StringView() : module.String(index);
}

// 거부 사유를 적고 InvalidArgument(사유를 적지 못하면 그 오류)를 돌려준다.
Result<void> Reject(StringBuilderBase& reason, const BytecodeModule& module, uint32 ref,
                    StringView why, StringView detail = StringView()) noexcept {
    const BytecodeRef& entry = module.refs[ref];
    reason.AppendFormat("ref {} ({} {}): {}", ref, BytecodeRefKindName(entry.kind),
                        module.String(entry.name), why);
    // 모양 불일치는 서술자를 함께 보인다(진단).
    if (!detail.IsEmpty()) {
        constexpr usize MaxShown = 64; // 신뢰할 수 없는 서술자는 잘라 보인다
        const StringView shown(detail.Data(),
                               detail.ByteCount() < MaxShown ? detail.ByteCount() : MaxShown);
        reason.AppendFormat(" [{}{}]", shown, detail.ByteCount() > MaxShown ? "..." : "");
    }

    if (reason.HasFailed()) {
        return Result<void>::Failure(reason.Status().Error());
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

constexpr uint32 VmLinkLiteralRefMask = 0xFFFF;
constexpr uint32 VmLinkLiteralCountShift = 16;
constexpr uint32 VmLinkLiteralCountMask = 0x3F;
constexpr uint32 VmLinkLiteralBankShift = 22;
constexpr uint32 VmLinkLiteralBankMask = 0x3;

// 함수 function의 주소 address 명령을 거부한다.
Result<void> RejectWord(StringBuilderBase& reason, const BytecodeModule& module,
                        const BytecodeFunction& function, uint32 address, StringView why) noexcept {
    reason.AppendFormat("function {} word {}: {}", module.String(function.name), address, why);
    if (reason.HasFailed()) {
        return Result<void>::Failure(reason.Status().Error());
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 서술자의 피연산자(bank별 합)와 결과(값을 바꾸면 수신자 뒤)가 함수의 호출 창에 들어가는지다.
bool FitsWindow(const detail::VmSignature& signature, const BytecodeFunction& function,
                bool mutates) noexcept {
    uint32 need[BytecodeBankCount] = {};
    for (uint32 operand = 0; operand < signature.operandCount; ++operand) {
        const detail::VmTypeNode& node = signature.nodes[signature.operands[operand]];
        need[node.bank] += node.slots;
    }

    const detail::VmTypeNode& result = signature.nodes[signature.result];
    const bool sameBank =
        signature.operandCount > 0 && signature.nodes[signature.operands[0]].bank == result.bank;
    const uint32 resultEnd =
        result.slots + (mutates && sameBank ? signature.nodes[signature.operands[0]].slots : 0);
    need[result.bank] = need[result.bank] > resultEnd ? need[result.bank] : resultEnd;
    for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
        if (need[bank] > uint32(function.frame[bank]) - function.registers[bank]) {
            return false;
        }
    }

    return true;
}

// struct 필드 명령의 bank다(아니면 false).
bool StructFieldBank(Opcode op, uint8& bank) noexcept {
    switch (op) {
    case Opcode::GetSFS:
    case Opcode::SetSFS:
        bank = static_cast<uint8>(BytecodeBank::Scalar);
        return true;
    case Opcode::GetSFR:
    case Opcode::SetSFR:
        bank = VmLinkRefBank;
        return true;
    case Opcode::GetSFB:
    case Opcode::SetSFB:
        bank = VmLinkBufBank;
        return true;
    default:
        return false;
    }
}

// 필드 명령의 bank다(필드 명령이 아니면 false).
bool FieldBank(Opcode op, uint8& bank) noexcept {
    switch (op) {
    case Opcode::GetFS:
    case Opcode::SetFS:
        bank = static_cast<uint8>(BytecodeBank::Scalar);
        return true;
    case Opcode::GetFR:
    case Opcode::SetFR:
        bank = VmLinkRefBank;
        return true;
    case Opcode::GetFB:
    case Opcode::SetFB:
        bank = VmLinkBufBank;
        return true;
    default:
        return false;
    }
}

} // namespace

bool VmHostCall::PutBuffer(uint32 at, VmBuffer* value) noexcept {
    if (at >= buffers_.Size()) {
        execution_->Release(value);
        return false;
    }

    VmBuffer* previous = buffers_[at];
    buffers_[at] = value;
    execution_->Release(previous);
    return true;
}

namespace {

// 마지막으로 준 링크 번호다. 번호가 process에서 겹치지 않아야 놓은 모듈의 자리에 만든 다른 모듈을
// 옛것으로 보지 않는다(디버거의 정지 자리 표 — SparksDebugger 4.2절).
platform::Atomic<uint64> g_lastLinkGeneration{0};

} // namespace

Result<void> LinkModule(const BytecodeModule& module, VmHost* host, VmLinkedModule& out,
                        StringBuilderBase& reason) noexcept {
    out.module_ = &module;
    out.host_ = host;
    out.hosts_.Clear();
    out.languageIndex_.Clear();
    out.languages_.Clear();
    out.imports_.Clear();
    out.shapes_.Clear();
    out.localFields_.Clear();
    out.keys_.Clear();
    out.importsLinked_ = false;
    out.linked_ = false;
    out.generation_ = g_lastLinkGeneration.FetchAdd<platform::MemoryOrder::Relaxed>(1) + 1;
    const usize count = module.refs.Size();
    if (auto resized = out.hosts_.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = out.languageIndex_.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = out.imports_.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = out.shapes_.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = out.localFields_.TryResize(count); !resized) {
        return resized;
    }

    for (usize ref = 0; ref < count; ++ref) {
        out.localFields_[ref] = VmLinkedModule::LocalField();
    }

    if (auto resized = out.keys_.TryResize(count); !resized) {
        return resized;
    }

    // Event·Field 참조의 정규 key: `<경로>:Name`이면 그 경로, 이 모듈 클래스의 선언이면 이 모듈
    // 경로, 그 밖(엔진 선언)은 빈 경로다.
    const StringView ownPath = TextOf(module, module.path);
    for (uint32 ref = 0; ref < count; ++ref) {
        const BytecodeRef& entry = module.refs[ref];
        out.keys_[ref] = VmEventKey();
        if (entry.kind != BytecodeRefKind::Event && entry.kind != BytecodeRefKind::Field) {
            continue;
        }

        const StringView name = module.String(entry.name);
        usize colon = name.ByteCount();
        for (usize at = 0; at < name.ByteCount() && colon == name.ByteCount(); ++at) {
            colon = name.Data()[at] == ':' ? at : colon;
        }

        if (colon < name.ByteCount()) {
            out.keys_[ref].path = StringView(name.Data(), colon);
            out.keys_[ref].name = StringView(name.Data() + colon + 1, name.ByteCount() - colon - 1);
            continue;
        }

        usize dot = name.ByteCount();
        for (usize at = 0; at < name.ByteCount() && dot == name.ByteCount(); ++at) {
            dot = name.Data()[at] == '.' ? at : dot;
        }

        const StringView owner(name.Data(), dot < name.ByteCount() ? dot : 0);
        bool local = false;
        for (const BytecodeClass& candidate : module.classes) {
            local = local || module.String(candidate.name) == owner;
        }

        out.keys_[ref].path = local ? ownPath : StringView();
        out.keys_[ref].name = name;
    }

    // 모듈이 쓰는 Field·StructField 참조(SETF·SETSF의 EXTRA)다 — host가 읽기 노출 선언의 쓰기를
    // 링크 때 거부한다(ScriptRuntime 10장 g-D6). NEWC 바로 뒤 그 결과 Ref 레지스터에 잇는 SETF
    // 묶음과 NEWS 바로 뒤 그 결과 Buf 레지스터에 잇는 SETSF 묶음은 생성 쓰기(막 만든 공개 전 값 —
    // 컴파일러의 생성 인자 모양), 그 밖은 일반 쓰기다. 분기 대상인 명령에서 묶음이 끊긴다.
    // verifier가 명령 길이·참조 번호·종류·분기 대상을 봤다. 도달하지 않는 코드의 쓰기도
    // 표시한다(거부 쪽).
    Array<uint8> writes(out.hosts_.GetAllocator());
    if (auto resized = writes.TryResize(count); !resized) {
        return resized;
    }

    for (usize ref = 0; ref < count; ++ref) {
        writes[ref] = 0;
    }

    Array<uint64> targets(out.hosts_.GetAllocator());
    for (const BytecodeFunction& function : module.functions) {
        if (auto marked = MarkBranchTargets(module, function, targets); !marked) {
            return marked;
        }

        Construction constructing = Construction::None; // 생성 쓰기 묶음의 종류
        uint32 created = 0;                             // 그 묶음의 NEWC·NEWS 결과 레지스터
        for (uint32 address = 0; address < function.wordCount; ++address) {
            if ((targets[address / TargetBits] >> (address % TargetBits)) & 1) {
                constructing = Construction::None;
            }

            const uint32 word = module.words[function.firstWord + address];
            const Opcode op = DecodeOpcode(word);
            const bool fieldSet = op >= Opcode::SetFS && op <= Opcode::SetFB;
            const bool memberSet = op >= Opcode::SetSFS && op <= Opcode::SetSFB;
            if (fieldSet || memberSet) {
                const uint32 ref = DecodeAx(module.words[function.firstWord + address + 1]);
                const bool initializer =
                    constructing == (fieldSet ? Construction::Object : Construction::Struct) &&
                    DecodeA(word) == created;
                if (ref < count) {
                    writes[ref] |= initializer ? InitializedWrite : OrdinaryWrite;
                }

                if (!initializer) {
                    constructing = Construction::None;
                }
            } else {
                constructing = op == Opcode::NewC   ? Construction::Object
                               : op == Opcode::NewS ? Construction::Struct
                                                    : Construction::None;
                created = DecodeA(word);
            }

            if (InfoOf(op).extra) {
                ++address; // EXTRA 단어는 명령이 아니다
            }
        }
    }

    // `on X.F.Changed`의 감시 필드 참조를 표시한다(host가 Changed 원천으로 묶는다 — e1-D1).
    // verifier가 경로 범위·참조 번호를 봤다.
    for (const BytecodeHandler& handler : module.handlers) {
        // 원소 이벤트는 Sparks 필드만의 것이라 host 원천이 아니다.
        if (handler.eventRef == NoBytecodeIndex && handler.pathCount > 0 &&
            module.String(handler.event) == "Changed") {
            const uint32 watched = module.handlerPaths[handler.firstPath + handler.pathCount - 1];
            if (watched < count && module.refs[watched].kind == BytecodeRefKind::Field) {
                writes[watched] |= WatchedField;
            }
        }
    }

    bool imports = false;

    for (usize ref = 0; ref < count; ++ref) {
        out.hosts_[ref] = VmHostBinding();
        out.languageIndex_[ref] = NoBytecodeIndex;
    }

    StringBuilder<VmLinkReasonBytes> why(out.hosts_.GetAllocator());
    for (uint32 ref = 0; ref < count; ++ref) {
        const BytecodeRef& entry = module.refs[ref];
        if (entry.kind == BytecodeRefKind::LanguageFunction) {
            const StringView name = module.String(entry.name);
            // host 언어 함수(ScriptRuntime 22절 a-D3): host가 있으면 묶는다(거부는 링크 실패).
            // host가 없으면 묶지 않는다(VM 단독 실행 — 부르면 ContractViolation, V5).
            if (detail::VmLibrary::Deferred(name)) {
                if (host == nullptr) {
                    continue;
                }

                detail::VmSignature signature;
                if (entry.arguments == NoBytecodeIndex ||
                    !detail::VmParseSignature(module.String(entry.arguments), signature)) {
                    return Reject(reason, module, ref, "invalid language function descriptor");
                }

                VmBindRequest request;
                request.kind = entry.kind;
                request.ref = ref;
                request.name = name;
                request.descriptor = module.String(entry.arguments);
                // 첫 타입 인자(보조 번호의 Type 참조)의 이름·안정 ID다(ScriptRuntime 21장 25.12절
                // d5-D1 — `Settings.Get<T>`). Sparks struct·enum의 Type 참조는 ID를 TYPE 표에 둔다.
                if (entry.detail != NoBytecodeIndex && entry.detail < count &&
                    module.refs[entry.detail].kind == BytecodeRefKind::Type) {
                    const BytecodeRef& argument = module.refs[entry.detail];
                    request.typeArgument = module.String(argument.name);
                    request.typeArgumentId = argument.id;
                    if (argument.id.IsZero() && argument.detail != NoBytecodeIndex &&
                        argument.detail < module.types.Size()) {
                        request.typeArgumentId = module.types[argument.detail].id;
                    }
                }

                why.Clear();
                auto bound = host->Bind(request, why);
                if (!bound) {
                    if (bound.Error() == ErrorCode::OutOfMemory) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }

                    return Reject(reason, module, ref,
                                  why.IsEmpty() ? StringView("rejected by the host") : why.View());
                }

                out.hosts_[ref] = bound.Value();
                out.languageIndex_[ref] = VmLinkedModule::HostLanguageIndex;
                continue;
            }

            detail::VmLanguageBinding binding;
            if (entry.arguments == NoBytecodeIndex ||
                !detail::VmParseSignature(module.String(entry.arguments), binding.signature)) {
                return Reject(reason, module, ref, "invalid language function descriptor");
            }

            // 이름과 서술자 모양으로 구현을 고른다(리뷰 A1 — 모양이 다르면 거부).
            binding.function = detail::VmLibrary::Find(name, module.String(entry.arguments));
            binding.capturable = detail::VmLibrary::Capturable(name);
            if (binding.function == nullptr) {
                return Reject(reason, module, ref, "unknown language function or descriptor shape",
                              module.String(entry.arguments));
            }

            const usize at = out.languages_.Size();
            if (auto grown = out.languages_.TryResize(at + detail::VmLanguageWords); !grown) {
                return grown;
            }

            platform::MemoryCopy(out.languages_.Data() + at, &binding, sizeof(binding));
            out.languageIndex_[ref] = static_cast<uint32>(at / detail::VmLanguageWords);
            continue;
        }

        // import·가상 함수·이벤트의 서술자 모양(6.5절 — 대상 함수와 대조, 이벤트는 EMIT 창과
        // handler 인자 — SparksRuntime 2.3절).
        if (entry.kind == BytecodeRefKind::ImportedFunction ||
            entry.kind == BytecodeRefKind::VirtualFunction ||
            entry.kind == BytecodeRefKind::RpcFunction ||
            (entry.kind == BytecodeRefKind::Event && entry.arguments != NoBytecodeIndex)) {
            detail::VmSignature signature;
            if (entry.arguments == NoBytecodeIndex ||
                !detail::VmParseSignature(module.String(entry.arguments), signature)) {
                return Reject(reason, module, ref, "invalid call descriptor");
            }

            VmLinkedModule::Shape& shape = out.shapes_[ref];
            for (uint32 operand = 0; operand < signature.operandCount; ++operand) {
                const detail::VmTypeNode& node = signature.nodes[signature.operands[operand]];
                shape.parameters[node.bank] =
                    static_cast<uint16>(shape.parameters[node.bank] + node.slots);
            }

            const detail::VmTypeNode& result = signature.nodes[signature.result];
            shape.returnBank = result.slots == 0 ? 0 : result.bank;
            shape.returnSlots = result.slots;
            shape.valid = true;
        }

        if (entry.kind == BytecodeRefKind::ImportedFunction || ForeignField(module, entry)) {
            imports = true; // LinkImports가 푼다(6.5절, 다른 모듈 필드 — EI6e4 e4-D2)
            continue;
        }

        // 같은 모듈 Sparks 클래스 필드(`Class.Field`)는 로컬로 묶는다(SparksRuntime 2.2절).
        if (entry.kind == BytecodeRefKind::Field) {
            const StringView name = module.String(entry.name);
            usize dot = name.ByteCount();
            for (usize at = 0; at < name.ByteCount(); ++at) {
                dot = name.Data()[at] == '.' ? at : dot;
            }

            const StringView owner(name.Data(), dot < name.ByteCount() ? dot : 0);
            const StringView member =
                dot < name.ByteCount()
                    ? StringView(name.Data() + dot + 1, name.ByteCount() - dot - 1)
                    : StringView();
            bool local = false;
            for (uint32 index = 0; index < module.classes.Size() && !local; ++index) {
                const BytecodeClass& entryClass = module.classes[index];
                if (module.String(entryClass.name) != owner) {
                    continue;
                }

                for (uint32 at = entryClass.firstField;
                     at < entryClass.firstField + entryClass.fieldCount; ++at) {
                    const BytecodeTypeField& field = module.classFields[at];
                    if (module.String(field.name) == member) {
                        VmLinkedModule::LocalField& bound = out.localFields_[ref];
                        bound.classIndex = index;
                        bound.bank = field.bank;
                        bound.slots = field.slots;
                        bound.offset = field.offset;
                        bound.held = (field.flags & BytecodeFieldHeld) != 0;
                        bound.field = at;
                        bound.elementLimit = ElementLimitOf(module, at);
                        out.hosts_[ref].bank = field.bank;
                        out.hosts_[ref].slots = field.slots;
                        local = true;
                    }
                }
            }

            if (local) {
                continue;
            }
        }

        // 엔진 선언 Event(정규 key 경로가 빈 것 — 이 모듈·다른 Sparks 모듈의 이벤트가 아님)는
        // host가 묶는다(ScriptRuntime 13장 d1-D2).
        const bool engineEvent =
            entry.kind == BytecodeRefKind::Event && out.keys_[ref].path.IsEmpty();
        if (!HostBound(entry) && !engineEvent) {
            continue; // LC5d2·LC6이 묶는다(그 명령은 실행 중 ContractViolation — V5)
        }

        // TYPE 없는 Type·StructField는 host가 없으면 묶지 않는다(컨테이너 원소 타입 같은 참조도
        // Type이다 — 그 값을 쓰는 NEWS·CAST·TOSTR·GETSF는 실행 중 ContractViolation).
        const bool optional =
            entry.kind == BytecodeRefKind::Type || entry.kind == BytecodeRefKind::StructField;
        if (host == nullptr) {
            if (optional) {
                continue;
            }

            return Reject(reason, module, ref, "no host to bind this reference");
        }

        VmBindRequest request;
        request.kind = entry.kind;
        request.ref = ref;
        request.name = module.String(entry.name);
        request.id = entry.id;
        request.owner = entry.owner;
        request.getter = entry.getter;
        request.setter = entry.setter;
        request.written = (writes[ref] & OrdinaryWrite) != 0;
        request.initialized = (writes[ref] & InitializedWrite) != 0;
        // 엔진 선언(정규 key 경로가 빈 것)만 host Changed 원천이다 — Sparks 필드의 Changed는 VM이
        // 쓰기에서 낸다(SL 5.3절).
        request.changed = (writes[ref] & WatchedField) != 0 && out.keys_[ref].path.IsEmpty();
        if (entry.kind == BytecodeRefKind::Literal) {
            request.literal = TextOf(module, entry.detail);
            request.namedArguments = TextOf(module, entry.arguments);
        } else {
            request.descriptor = TextOf(module, entry.arguments);
            if ((entry.kind == BytecodeRefKind::NativeFunction ||
                 entry.kind == BytecodeRefKind::NativeBaseFunction) &&
                entry.detail != NoBytecodeIndex && entry.detail < count) {
                request.typeArgument = module.String(module.refs[entry.detail].name);
                request.typeArgumentId = module.refs[entry.detail].id;
            }
        }

        why.Clear();
        auto bound = host->Bind(request, why);
        if (!bound) {
            if (bound.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return Reject(reason, module, ref,
                          why.IsEmpty() ? StringView("rejected by the host") : why.View());
        }

        const VmHostBinding& binding = bound.Value();
        const bool single = binding.bank == VmLinkRefBank || binding.bank == VmLinkBufBank;
        if (entry.kind == BytecodeRefKind::Context &&
            (binding.bank != VmLinkRefBank || binding.slots != 1)) {
            return Reject(reason, module, ref, "a context value must be one Ref slot");
        }

        if ((entry.kind == BytecodeRefKind::Field || entry.kind == BytecodeRefKind::Literal ||
             entry.kind == BytecodeRefKind::StructField) &&
            (binding.bank > VmLinkBufBank || binding.slots == 0 ||
             (single && binding.slots != 1))) {
            return Reject(reason, module, ref, "the host returned an invalid value layout");
        }

        if (entry.kind == BytecodeRefKind::Event) {
            if (binding.id == 0 || binding.eventKey.name.IsEmpty()) {
                return Reject(reason, module, ref, "the host returned an invalid event binding");
            }

            out.keys_[ref] = binding.eventKey;
        }

        if (request.changed) {
            if (binding.changes == 0 || binding.eventKey.name.IsEmpty()) {
                return Reject(reason, module, ref, "the host returned an invalid change binding");
            }

            out.keys_[ref] = binding.eventKey;
        }

        out.hosts_[ref] = binding;
    }

    // 원소 이벤트가 듣는 필드다. 같은 모듈의 필드는 verifier가 타입을 봤고, 다른 모듈의 필드는
    // LinkImports가 본다. 엔진 필드에는 원소 이벤트가 없다.
    for (const BytecodeHandler& handler : module.handlers) {
        if (handler.element == BytecodeElementEvent::None) {
            continue;
        }

        const uint32 watched = module.handlerPaths[handler.firstPath + handler.pathCount - 1];
        if (!ForeignField(module, module.refs[watched]) &&
            out.localFields_[watched].classIndex == NoBytecodeIndex) {
            return Reject(reason, module, watched, "the field has no element events");
        }
    }

    // 필드 명령(GETF·SETF)의 bank·slot 수(C)가 묶은 필드 배치와 같아야 한다.
    for (const BytecodeFunction& function : module.functions) {
        for (uint32 address = 0; address < function.wordCount; ++address) {
            const uint32 word = module.words[function.firstWord + address];
            const Opcode op = DecodeOpcode(word);
            const bool extra = InfoOf(op).extra;
            uint8 bank = 0;
            // 엔진 struct 필드(TYPE 없는 StructField)의 GETSF·SETSF도 host 배치와 대조한다(6.5절).
            const bool hostStructField =
                StructFieldBank(op, bank) &&
                module.refs[DecodeAx(module.words[function.firstWord + address + 1])].detail ==
                    NoBytecodeIndex;
            if (hostStructField || FieldBank(op, bank)) {
                const uint32 ref = DecodeAx(module.words[function.firstWord + address + 1]);
                const VmHostBinding& field = out.hosts_[ref];
                // 실행 중 계약 위반이거나, 다른 모듈 필드라 LinkImports가 대조한다(e4-D3).
                const bool unbound =
                    (hostStructField && host == nullptr) || ForeignField(module, module.refs[ref]);
                if (!unbound && (field.bank != bank || field.slots != DecodeC(word))) {
                    StringBuilder<VmLinkReasonBytes> why(out.hosts_.GetAllocator());
                    why.AppendFormat("the field instruction does not match the bound field '{}'",
                                     module.String(module.refs[ref].name));
                    if (why.HasFailed()) {
                        return Result<void>::Failure(why.Status().Error());
                    }

                    return RejectWord(reason, module, function, address, why.View());
                }
            }

            // host가 묶은 엔진 Event의 발행은 엔진만 한다(ScriptRuntime 13장 d1-D2 — EMIT은 C++
            // 구독자를 건너뛴다). 대기는 host 구독을 연다(d1b1).
            if (op == Opcode::Emit && out.hosts_[DecodeBx(word)].id != 0) {
                return RejectWord(reason, module, function, address,
                                  "a script cannot emit an engine event");
            }

            // NEWLIT: 결과 bank가 묶음과 같고, 결과 묶음이 frame 안이며, 이름 지정 인자가 있으면
            // 창이 결과를 담아야 한다(LC5d1 리뷰 B3).
            if (op == Opcode::NewLit) {
                const uint32 payload = DecodeAx(module.words[function.firstWord + address + 1]);
                const VmHostBinding& literal = out.hosts_[payload & VmLinkLiteralRefMask];
                const uint32 bank = (payload >> VmLinkLiteralBankShift) & VmLinkLiteralBankMask;
                const uint32 count = (payload >> VmLinkLiteralCountShift) & VmLinkLiteralCountMask;
                const uint32 window = uint32(function.frame[bank < BytecodeBankCount ? bank : 0]) -
                                      function.registers[bank < BytecodeBankCount ? bank : 0];
                if (bank != literal.bank || DecodeA(word) + literal.slots > function.frame[bank] ||
                    (count > 0 && window < literal.slots)) {
                    return RejectWord(reason, module, function, address,
                                      "the literal result does not fit the bound literal");
                }
            }

            // CALLN·CALLV·CALLRPC·EMIT: 서술자의 피연산자·결과가 창에 들어가야 한다(LC5d1 리뷰 B4 —
            // host가 창 밖을 쓰지 않게 VM이 먼저 막는다).
            if (op == Opcode::CallN || op == Opcode::CallV || op == Opcode::CallRpc ||
                op == Opcode::Emit) {
                const BytecodeRef& entry = module.refs[DecodeBx(word)];
                detail::VmSignature signature;
                if (entry.arguments == NoBytecodeIndex ||
                    !detail::VmParseSignature(module.String(entry.arguments), signature) ||
                    !FitsWindow(signature, function, false)) {
                    return RejectWord(reason, module, function, address,
                                      "the native call does not fit the call window");
                }
            }

            // CALLL의 창(이 frame의 할당 수부터 frame 끝)이 서술자의 피연산자·결과를 담아야 한다
            // (리뷰 A2 — 창 밖 레지스터를 읽거나 쓰지 않는다).
            // host가 묶은 언어 함수는 서술자를 다시 읽어 본다(ScriptRuntime 22절 a-D3).
            if (op == Opcode::CallL) {
                const uint32 index = out.languageIndex_[DecodeBx(word)];
                const BytecodeRef& called = module.refs[DecodeBx(word)];
                const bool mutates = detail::VmLanguageMutates(module.String(called.name));
                bool fits = true;
                if (index == VmLinkedModule::HostLanguageIndex) {
                    detail::VmSignature signature;
                    fits = called.arguments != NoBytecodeIndex &&
                           detail::VmParseSignature(module.String(called.arguments), signature) &&
                           FitsWindow(signature, function, mutates);
                } else if (index != NoBytecodeIndex) {
                    const auto& binding = *reinterpret_cast<const detail::VmLanguageBinding*>(
                        out.languages_.Data() + usize(index) * detail::VmLanguageWords);
                    fits = FitsWindow(binding.signature, function, mutates);
                }

                if (!fits) {
                    return RejectWord(reason, module, function, address,
                                      "the language call does not fit the call window");
                }
            }

            address += extra ? 1 : 0;
        }
    }

    out.importsLinked_ = !imports;
    out.linked_ = true;
    return Result<void>::Success();
}

VmFaultKind VmHost::ResolveVirtual(VmHostCall&, uint64, VmVirtualTarget&) noexcept {
    return VmFaultKind::ContractViolation;
}

bool VmHost::IsA(uint64, uint64) noexcept {
    return false;
}

VmFaultKind VmHost::InitializeStruct(VmHostCall&) noexcept {
    return VmFaultKind::None;
}

bool VmHost::AppendName(uint64, StringBuilderBase&) noexcept {
    return false;
}

bool VmHost::AppendEnumName(uint64, uint64, StringBuilderBase&) noexcept {
    return false;
}

void VmHost::OnFieldWritten(uint64, const VmLinkedModule&, uint32, uint32) noexcept {
}

VmFaultKind VmHost::OnFieldWriting(uint64) noexcept {
    return VmFaultKind::None;
}

bool VmHost::RunsRpcHere(uint64, BytecodeRpcTarget) noexcept {
    return true;
}

bool VmHost::RpcWaits(uint64 receiver, uint64& root) noexcept {
    root = receiver;
    return false;
}

void VmHost::BeginRpc(uint64, BytecodeRpcTarget) noexcept {
}

void VmHost::EndRpc() noexcept {
}

bool VmHost::IsRpcFromNetwork() noexcept {
    return false;
}

Result<void> VmHost::OnEventConnected(uint64, uint64, uint64, const VmEventKey&) noexcept {
    return Result<void>::Success();
}

void VmHost::OnEventDisconnected(uint64, uint64, uint64) noexcept {
}

VmFaultKind VmHost::OnScriptEventEmitted(VmHostCall&, uint64, const VmEventKey&) noexcept {
    return VmFaultKind::None;
}

void VmHost::OnFragmentEnded(bool) noexcept {
}

uint64 VmHost::ComponentDraftHandle(uint32) noexcept {
    return 0;
}

const VmLinkedModule* VmLinkedModule::FieldOwner(uint32 ref) const noexcept {
    if (ref >= localFields_.Size() || localFields_[ref].classIndex == NoBytecodeIndex) {
        return nullptr;
    }

    const Import& import = imports_[ref];
    if (import.module == nullptr) {
        return this; // 같은 모듈 필드
    }

    // host 조건은 host가 준 가상 대상과 같다(유지 자원 해제가 쓰는 쪽 host로 간다).
    const bool current =
        importsLinked_ && import.module->Linked() && import.module->ImportsLinked() &&
        import.generation == import.module->generation_ && import.module->host_ == host_;
    return current ? import.module : nullptr;
}

// 같은 모듈 필드처럼 session instance 저장소 위치이고 주인 링크는 imports_다(ScriptRuntime 34장
// 32.92절 EI6e4 e4-D3).
Result<void> VmLinkedModule::LinkForeignField(uint32 ref, const VmLinkedModule& target,
                                              StringView member,
                                              StringBuilderBase& reason) noexcept {
    const BytecodeModule& module = *module_;
    const BytecodeRef& entry = module.refs[ref];
    usize dot = member.ByteCount();
    for (usize at = 0; at < member.ByteCount(); ++at) {
        dot = member.Data()[at] == '.' ? at : dot;
    }

    if (dot == member.ByteCount()) {
        return Reject(reason, module, ref, "a field name needs 'Class.Field'");
    }

    const StringView owner(member.Data(), dot);
    const StringView name(member.Data() + dot + 1, member.ByteCount() - dot - 1);
    const BytecodeModule& other = *target.module_;
    uint32 classIndex = NoBytecodeIndex;
    for (uint32 index = 0; index < other.classes.Size(); ++index) {
        classIndex = other.String(other.classes[index].name) == owner ? index : classIndex;
    }

    if (classIndex == NoBytecodeIndex) {
        return Reject(reason, module, ref, "the module has no such class");
    }

    const BytecodeClass& declaring = other.classes[classIndex];
    uint32 field = NoBytecodeIndex;
    for (uint32 at = declaring.firstField; at < declaring.firstField + declaring.fieldCount; ++at) {
        field = other.String(other.classFields[at].name) == name ? at : field;
    }

    if (field == NoBytecodeIndex) {
        return Reject(reason, module, ref, "the class declares no such field");
    }

    // 서술자 `>T`의 결과 모양이 필드 배치와 같아야 한다(bank·slot 수 — 함수 import와 같은 한계).
    detail::VmSignature signature;
    if (entry.arguments == NoBytecodeIndex ||
        !detail::VmParseSignature(module.String(entry.arguments), signature) ||
        signature.operandCount != 0) {
        return Reject(reason, module, ref, "invalid field descriptor");
    }

    const BytecodeTypeField& bound = other.classFields[field];
    const detail::VmTypeNode& result = signature.nodes[signature.result];
    if (result.bank != bound.bank || result.slots != bound.slots) {
        return Reject(reason, module, ref, "the descriptor does not match the field",
                      module.String(entry.arguments));
    }

    LocalField& local = localFields_[ref];
    local.classIndex = classIndex;
    local.bank = bound.bank;
    local.slots = bound.slots;
    local.offset = bound.offset;
    local.held = (bound.flags & BytecodeFieldHeld) != 0;
    local.field = field;
    local.elementLimit = ElementLimitOf(other, field);
    hosts_[ref] = VmHostBinding();
    hosts_[ref].bank = bound.bank;
    hosts_[ref].slots = bound.slots;
    imports_[ref].module = &target;
    imports_[ref].function = NoBytecodeIndex;
    imports_[ref].generation = target.generation_;
    return Result<void>::Success();
}

Result<void> LinkImports(Span<VmLinkedModule* const> modules, StringBuilderBase& reason) noexcept {
    return LinkImports(modules, Span<const VmLinkedModule* const>(), reason);
}

Result<void> LinkImports(Span<VmLinkedModule* const> modules,
                         Span<const VmLinkedModule* const> targets,
                         StringBuilderBase& reason) noexcept {
    if (modules.IsEmpty()) {
        return Result<void>::Success();
    }

    // 모두 링크에 성공했고 같은 host여야 한다(LC5d2 리뷰 B1·B2 — host마다 handle 공간이 다르다).
    for (const VmLinkedModule* target : targets) {
        if (target == nullptr || !target->linked_ || target->host_ != modules[0]->host_) {
            reason.Append(target == nullptr || !target->linked_
                              ? "a module in the import set is not linked"
                              : "the modules are linked to different hosts");
            if (reason.HasFailed()) {
                return Result<void>::Failure(reason.Status().Error());
            }

            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (VmLinkedModule* linked : modules) {
        if (linked == nullptr || !linked->linked_ || linked->host_ != modules[0]->host_) {
            reason.Append(linked == nullptr || !linked->linked_
                              ? "a module in the import set is not linked"
                              : "the modules are linked to different hosts");
            if (reason.HasFailed()) {
                return Result<void>::Failure(reason.Status().Error());
            }

            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (VmLinkedModule* linked : modules) {
        const BytecodeModule& module = *linked->module_;
        for (uint32 ref = 0; ref < module.refs.Size(); ++ref) {
            const BytecodeRef& entry = module.refs[ref];
            const bool field = ForeignField(module, entry);
            if (entry.kind != BytecodeRefKind::ImportedFunction && !field) {
                continue;
            }

            // 이름은 `<import 경로>:Owner.Name`이다(첫 `:`가 경로의 끝).
            const StringView name = module.String(entry.name);
            const usize colon = PathEnd(name);
            if (colon == name.ByteCount()) {
                return Reject(reason, module, ref, "an import name needs '<path>:'");
            }

            const StringView path(name.Data(), colon);
            const StringView member(name.Data() + colon + 1, name.ByteCount() - colon - 1);
            // 같은 경로가 둘 다에 있으면 modules가 우선이다(reload 묶음의 새 revision).
            const VmLinkedModule* target = nullptr;
            for (const VmLinkedModule* candidate : targets) {
                const BytecodeModule& other = *candidate->module_;
                if (other.path != NoBytecodeIndex && other.String(other.path) == path) {
                    target = candidate;
                }
            }

            for (const VmLinkedModule* candidate : modules) {
                const BytecodeModule& other = *candidate->module_;
                if (other.path != NoBytecodeIndex && other.String(other.path) == path) {
                    target = candidate;
                }
            }

            if (target == nullptr) {
                return Reject(reason, module, ref, "no linked module has this path");
            }

            if (field) {
                if (auto bound = linked->LinkForeignField(ref, *target, member, reason); !bound) {
                    return bound;
                }

                continue;
            }

            const BytecodeModule& other = *target->module_;
            uint32 function = NoBytecodeIndex;
            for (uint32 index = 0; index < other.functions.Size(); ++index) {
                function = other.String(other.functions[index].name) == member ? index : function;
            }

            if (function == NoBytecodeIndex) {
                return Reject(reason, module, ref, "the module has no such function");
            }

            // 모양 대조: 서술자의 bank별 피연산자 slot 합 = 매개변수 수, 결과 = 반환 bank·slot 수.
            detail::VmSignature signature;
            if (entry.arguments == NoBytecodeIndex ||
                !detail::VmParseSignature(module.String(entry.arguments), signature)) {
                return Reject(reason, module, ref, "invalid import descriptor");
            }

            uint32 parameters[BytecodeBankCount] = {};
            for (uint32 operand = 0; operand < signature.operandCount; ++operand) {
                const detail::VmTypeNode& node = signature.nodes[signature.operands[operand]];
                parameters[node.bank] += node.slots;
            }

            const BytecodeFunction& called = other.functions[function];
            const detail::VmTypeNode& result = signature.nodes[signature.result];
            bool same = result.slots == called.returnSlots &&
                        (result.slots == 0 || result.bank == called.returnBank);
            for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
                same = same && parameters[bank] == called.parameters[bank];
            }

            if (!same) {
                return Reject(reason, module, ref, "the descriptor does not match the function");
            }

            linked->imports_[ref].module = target;
            linked->imports_[ref].function = function;
            linked->imports_[ref].generation = target->generation_;
        }

        for (const BytecodeHandler& handler : module.handlers) {
            if (handler.element == BytecodeElementEvent::None) {
                continue;
            }

            const uint32 watched = module.handlerPaths[handler.firstPath + handler.pathCount - 1];
            const VmLinkedModule* owner = linked->imports_[watched].module;
            if (owner == nullptr) {
                continue; // 같은 모듈의 필드(verifier가 봤다)
            }

            const BytecodeModule& declaring = *owner->module_;
            const uint32 field = linked->localFields_[watched].field;
            if (!BytecodeHasElementEvent(declaring.String(declaring.classFields[field].type),
                                         handler.element)) {
                return Reject(reason, module, watched, "the field has no such element event");
            }
        }

        // 이 import를 부르는 CALL마다 부르는 쪽 창이 대상 매개변수를 담는지 본다(LC5d2 리뷰 S3 —
        // 로드에서 거부).
        for (const BytecodeFunction& function : module.functions) {
            for (uint32 address = 0; address < function.wordCount; ++address) {
                const uint32 word = module.words[function.firstWord + address];
                const Opcode op = DecodeOpcode(word);
                // 다른 모듈 필드 명령의 bank·slot 수(C)가 푼 필드 배치와 같아야 한다(e4-D3).
                uint8 bank = 0;
                if (FieldBank(op, bank)) {
                    const uint32 ref = DecodeAx(module.words[function.firstWord + address + 1]);
                    const VmHostBinding& bound = linked->hosts_[ref];
                    if (ForeignField(module, module.refs[ref]) &&
                        (bound.bank != bank || bound.slots != DecodeC(word))) {
                        StringBuilder<VmLinkReasonBytes> why(linked->hosts_.GetAllocator());
                        why.AppendFormat(
                            "the field instruction does not match the bound field '{}'",
                            module.String(module.refs[ref].name));
                        if (why.HasFailed()) {
                            return Result<void>::Failure(why.Status().Error());
                        }

                        return RejectWord(reason, module, function, address, why.View());
                    }
                }

                if ((op == Opcode::Call || op == Opcode::CallW || op == Opcode::CallD) &&
                    module.refs[DecodeBx(word)].kind == BytecodeRefKind::ImportedFunction) {
                    const VmLinkedModule::Import& import = linked->imports_[DecodeBx(word)];
                    const BytecodeFunction& called =
                        import.module->module_->functions[import.function];
                    for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
                        if (called.parameters[bank] >
                            uint32(function.frame[bank]) - function.registers[bank]) {
                            return RejectWord(reason, module, function, address,
                                              "the imported call does not fit the call window");
                        }
                    }
                }

                address += InfoOf(op).extra ? 1 : 0;
            }
        }
    }

    for (VmLinkedModule* linked : modules) {
        linked->importsLinked_ = true;
    }

    return Result<void>::Success();
}

} // namespace rocks::sparks
