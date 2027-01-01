#include <SparksVm/Opcode.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmHost.h>
#include <SparksVm/VmSession.h>
#include "VmValues.h"

// host 명령(GETF·SETF·GETCTX·CALLN·NEWLIT)의 실행이다(Docs/Design/SparksVm.ko.md 6.2절, LC5d1).
// 창을 VmHostCall로 만들어 링크한 host를 부른다.

namespace rocks::sparks {

namespace {

constexpr uint32 VmNewLitRefMask = 0xFFFF;
constexpr uint32 VmNewLitBankShift = 22;
constexpr uint32 VmNewLitBankMask = 0x3;
constexpr uint32 VmNewLitCountShift = 16;
constexpr uint32 VmNewLitCountMask = 0x3F;

} // namespace

bool VmExecution::HostCallsBlocked() const noexcept {
    return session_ != nullptr && session_->capturing_;
}

bool VmExecution::FillsInitialValues() const noexcept {
    return HostCallsBlocked() ||
           (session_ != nullptr && nestedDepth_ == 0 && session_->staging_.module != nullptr);
}

bool VmExecution::Alive(uint64 handle) noexcept {
    // 0이 아니고 host가 보인다고 답한 handle만 있음이다(SL 4.1절 — 파괴된 객체는 null, 4.3절 —
    // 파괴 적용 뒤 null, 정리 hook의 같은 수명 묶음만 예외 — ScriptRuntime 12장 15절 b2-D7). 캡처의
    // component 초안은 객체가 아니다(host에 넘기지 않는다 — ScriptRuntime 12절 EI2f9 f9-D3).
    VmHost* host = link_->host_;
    if (handle == 0 || host == nullptr) {
        return false;
    }

    if (session_ == nullptr) {
        return host->IsVisible(handle, 0);
    }

    if (session_->DraftIndex(handle) != NoBytecodeIndex) {
        return false;
    }

    const uint64 viewer = session_->CurrentViewer();
    return host->IsVisible(handle, viewer) && !session_->HiddenPending(handle, viewer);
}

bool VmExecution::DraftAmong(const uint64* refs, uint32 count) const noexcept {
    if (session_ == nullptr || session_->capture_ == nullptr) {
        return false;
    }

    for (uint32 at = 0; at < count; ++at) {
        if (session_->DraftIndex(refs[at]) != NoBytecodeIndex) {
            return true;
        }
    }

    return false;
}

VmFaultKind VmExecution::NewComponentDraft(uint32 word, const Banks& banks,
                                           ErrorCode& error) noexcept {
    // 실행 중 component 생성은 full이고 reload의 재생성은 L2다(SL 4.5절) — 캡처 밖 NEWC는 계약
    // 위반이다.
    VmHost* host = link_->host_;
    VmInitialValues* capture = session_ == nullptr ? nullptr : session_->capture_;
    if (host == nullptr || capture == nullptr) {
        return VmFaultKind::ContractViolation;
    }

    const uint32 ref = DecodeBx(word);
    const uint64 handle =
        host->ComponentDraftHandle(static_cast<uint32>(capture->components.Size()));
    if (handle == 0 || session_->DraftIndex(handle) != NoBytecodeIndex) {
        return VmFaultKind::ContractViolation;
    }

    VmComponentDraft draft;
    draft.module = link_;
    draft.typeRef = ref;
    draft.typeBinding = link_->hosts_[ref].id;
    draft.handle = handle;
    if (auto pushed = capture->components.TryPushBack(draft); !pushed) {
        error = pushed.Error();
        return VmFaultKind::None;
    }

    banks.r[DecodeA(word)] = handle;
    return VmFaultKind::None;
}

VmFaultKind VmExecution::ResolveVirtualCall(uint32 ref, const Banks& banks, VmVirtualTarget& target,
                                            ErrorCode& error) noexcept {
    VmHost* host = link_->host_;
    const BytecodeFunction& current = module_->functions[frames_[frames_.Size() - 1].function];
    const uint32 refs = uint32(current.frame[1]) - current.registers[1];
    if (host == nullptr || refs == 0) {
        return VmFaultKind::ContractViolation;
    }

    VmHostCall call;
    call.execution_ = this;
    call.binding_ = link_->hosts_[ref].id;
    call.scalars_ = Span<uint64>(banks.s + current.registers[0],
                                 uint32(current.frame[0]) - current.registers[0]);
    call.refs_ = Span<uint64>(banks.r + current.registers[1], refs);
    call.buffers_ = Span<VmBuffer*>(banks.b + current.registers[2],
                                    uint32(current.frame[2]) - current.registers[2]);
    const uint64 receiver = call.refs_[0];
    if (!Alive(receiver)) {
        return VmFaultKind::ContractViolation; // 꺼낸 참조에만 낸다(6.5절)
    }

    VmFaultKind fault = host->ResolveVirtual(call, receiver, target);
    if (fault == VmFaultKind::None && call.error_ == ErrorCode::None && target.native) {
        // 초기값 캡처 중에는 엔진 함수를 부르지 않는다(ScriptRuntime 9절).
        if (HostCallsBlocked()) {
            return VmFaultKind::ContractViolation;
        }

        call.binding_ = target.binding;
        fault = host->CallNative(call);
    } else if (fault == VmFaultKind::None && call.error_ == ErrorCode::None) {
        // host가 준 Sparks 대상은 같은 host로 링크했고, 함수 모양이 가상 서술자와 같아야 한다
        // (LC5d2 리뷰 B2·S2).
        const VmLinkedModule::Shape& shape = link_->shapes_[ref];
        bool runnable = target.module != nullptr && target.module->Linked() &&
                        target.module->ImportsLinked() && target.module->host_ == link_->host_ &&
                        target.function < target.module->Module().functions.Size() && shape.valid;
        if (runnable) {
            const BytecodeFunction& called = target.module->Module().functions[target.function];
            runnable = called.returnSlots == shape.returnSlots &&
                       (shape.returnSlots == 0 || called.returnBank == shape.returnBank);
            for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
                runnable = runnable && called.parameters[bank] == shape.parameters[bank];
            }
        }

        fault = runnable ? VmFaultKind::None : VmFaultKind::ContractViolation;
    }

    error = call.error_;
    ignored_ = call.ignored_;
    return fault;
}

VmFaultKind VmExecution::EmitEvent(uint32 word, const Banks& banks, ErrorCode& error) noexcept {
    // EMIT Bx: 창 Ref 0번이 발행자, 인자는 그 뒤(모양은 이벤트 서술자 — 링크가 창을 대조했다).
    const uint32 ref = DecodeBx(word);
    const VmLinkedModule::Shape& shape = link_->shapes_[ref];
    if (session_ == nullptr || !shape.valid) {
        return VmFaultKind::ContractViolation;
    }

    // 초기값을 만드는 동안에는 발행하지 않는다(ScriptRuntime 9절).
    if (FillsInitialValues()) {
        return VmFaultKind::ContractViolation;
    }

    const BytecodeFunction& current = module_->functions[frames_[frames_.Size() - 1].function];
    // Sparks 이벤트의 host 통지(C++ 구독자 — 큐보다 먼저, ScriptRuntime 13장 17.6절 d2d). 발행자가
    // null이면 부르지 않는다(아래 EnqueueFromScript가 계약 위반을 낸다).
    VmHost* host = link_->host_;
    const VmEventKey& key = link_->keys_[ref];
    const uint64 publisher = shape.parameters[1] == 0 ? 0 : banks.r[current.registers[1]];
    if (host != nullptr && !key.path.IsEmpty() && publisher != 0) {
        VmHostCall call;
        call.execution_ = this;
        call.scalars_ = Span<uint64>(banks.s + current.registers[0], shape.parameters[0]);
        call.refs_ = Span<uint64>(banks.r + current.registers[1] + 1, shape.parameters[1] - 1u);
        call.buffers_ = Span<VmBuffer*>(banks.b + current.registers[2], shape.parameters[2]);
        const VmFaultKind fault = host->OnScriptEventEmitted(call, publisher, key);
        if (fault != VmFaultKind::None || call.error_ != ErrorCode::None) {
            error = call.error_;
            return fault;
        }
    }

    return session_->EnqueueFromScript(
        *link_, ref, Span<const uint64>(banks.s + current.registers[0], shape.parameters[0]),
        Span<const uint64>(banks.r + current.registers[1], shape.parameters[1]),
        Span<VmBuffer* const>(banks.b + current.registers[2], shape.parameters[2]), error);
}

VmFaultKind VmExecution::SendRpc(uint32 word, uint32 at, const Banks& banks,
                                 ErrorCode& error) noexcept {
    // 창 Ref 0번이 수신자, 인자는 그 뒤다(모양은 RPC 서술자 — 링크가 창을 대조했다). 초기값을
    // 만드는 동안에는 부르지 않는다.
    const uint32 ref = DecodeBx(word);
    const VmLinkedModule::Shape& shape = link_->shapes_[ref];
    if (session_ == nullptr || !shape.valid || FillsInitialValues()) {
        return VmFaultKind::ContractViolation;
    }

    const uint32 function = frames_[frames_.Size() - 1].function;
    const BytecodeFunction& current = module_->functions[function];
    return session_->SendRpc(
        {link_, ref, function, at - current.firstWord},
        Span<const uint64>(banks.s + current.registers[0], shape.parameters[0]),
        Span<const uint64>(banks.r + current.registers[1], shape.parameters[1]),
        Span<VmBuffer* const>(banks.b + current.registers[2], shape.parameters[2]), error);
}

VmFaultKind VmExecution::CallHost(Opcode op, uint32 word, uint32 extra, const Banks& banks,
                                  ErrorCode& error) noexcept {
    VmHost* host = link_->host_;
    if (host == nullptr) {
        return VmFaultKind::ContractViolation; // 링크가 막는다 — 안전장치
    }

    if (op == Opcode::NewC) {
        return NewComponentDraft(word, banks, error);
    }

    // 초기값 캡처 중에는 host 호출을 막는다(필드 명령은 아래에서 임시 저장소 필드만 받는다). 검증
    // 리터럴(`NEWLIT` — Tag·Asset 등, 필드 초기값의 상수식)은 값 생성이라 허용한다(MakeLiteral은
    // 부작용 없는 결정적 생성 — ScriptRuntime 9절). host 언어 함수(CALLL)는 CALLN과 같이 막는다
    // (22절 a-D3 — SL 필드 초기값은 상수식이라 컴파일러가 내지 않는다).
    const bool field = op == Opcode::GetFS || op == Opcode::GetFR || op == Opcode::GetFB ||
                       op == Opcode::SetFS || op == Opcode::SetFR || op == Opcode::SetFB;
    if (!field && op != Opcode::NewLit && HostCallsBlocked()) {
        return VmFaultKind::ContractViolation;
    }

    const uint32 a = DecodeA(word);
    const uint32 bb = DecodeB(word);
    const uint32 c = DecodeC(word);
    VmHostCall call;
    call.execution_ = this;
    // bank의 first부터 count개를 창으로 둔다.
    auto place = [&](uint32 bank, uint32 first, uint32 count) noexcept {
        if (bank == static_cast<uint32>(BytecodeBank::Scalar)) {
            call.scalars_ = Span<uint64>(banks.s + first, count);
        } else if (bank == static_cast<uint32>(BytecodeBank::Ref)) {
            call.refs_ = Span<uint64>(banks.r + first, count);
        } else {
            call.buffers_ = Span<VmBuffer*>(banks.b + first, count);
        }
    };
    const BytecodeFunction& current = module_->functions[frames_[frames_.Size() - 1].function];
    // 이 frame의 호출 창(할당 수부터 frame 끝까지)을 bank마다 둔다.
    auto window = [&]() noexcept {
        for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
            place(bank, current.registers[bank], current.frame[bank] - current.registers[bank]);
        }
    };
    VmFaultKind fault = VmFaultKind::None;
    switch (op) {
    case Opcode::GetFS:
    case Opcode::GetFR:
    case Opcode::GetFB:
    case Opcode::SetFS:
    case Opcode::SetFR:
    case Opcode::SetFB: {
        const bool get = op == Opcode::GetFS || op == Opcode::GetFR || op == Opcode::GetFB;
        const uint32 bank = op == Opcode::GetFS || op == Opcode::SetFS   ? 0
                            : op == Opcode::GetFR || op == Opcode::SetFR ? 1
                                                                         : 2;
        const uint64 object = get ? banks.r[bb] : banks.r[a];
        // 유지 자원 필드 쓰기가 저장 전에 실패하면 새 자원(우변 — 고정되지 않은 임시 레지스터)을
        // 멈춘다(누수 방지 — LC6d1 리뷰 B4). keep은 필드에 이미 같은 값이 있는 경우다.
        const VmLinkedModule::LocalField& local = link_->localFields_[DecodeAx(extra)];
        auto dropNew = [&](uint64 keep) noexcept {
            if (!get && local.held && bank == static_cast<uint32>(BytecodeBank::Ref) &&
                banks.r[bb] != 0 && banks.r[bb] != keep) {
                host->ReleaseHeld(banks.r[bb]);
                banks.r[bb] = 0;
            }
        };
        // Sparks 클래스 필드의 클래스를 가진 링크다(다른 모듈 필드는 LinkImports가 푼 대상 —
        // EI6e4 e4-D4). 대상을 다시 링크했으면 계약 위반이다(함수 import의 CALL과 같다).
        const VmLinkedModule* owner = link_->FieldOwner(DecodeAx(extra));
        if (local.classIndex != NoBytecodeIndex && owner == nullptr) {
            dropNew(0);
            return VmFaultKind::ContractViolation;
        }

        // 캡처의 component 초안(ScriptRuntime 12절 EI2f9 f9-D3): 쓰기는 host를 부르지 않고 초안에
        // 기록한다. 초안 읽기는 계약 위반이다.
        if (session_ != nullptr && session_->capture_ != nullptr) {
            const uint32 draft = session_->DraftIndex(object);
            if (draft != NoBytecodeIndex) {
                if (get) {
                    return VmFaultKind::ContractViolation;
                }

                return session_->RecordDraftWrite(
                    draft, *link_, DecodeAx(extra), local.classIndex != NoBytecodeIndex, bank,
                    bank == 0 ? banks.s + bb : banks.r + bb, banks.b + bb, c, error);
            }
        }

        // reload 기본값 계산(SparksReload 5절)은 임시 저장소를 쓰므로 host 객체를 보지 않는다.
        const bool staging = session_ != nullptr && local.classIndex != NoBytecodeIndex &&
                             session_->IsStaging(*owner, local.classIndex);
        if (!staging && HostCallsBlocked()) {
            dropNew(0);
            return VmFaultKind::ContractViolation; // 캡처는 임시 저장소 필드만(9절)
        }

        if (!staging && !Alive(object)) {
            dropNew(0);
            return VmFaultKind::ContractViolation; // 꺼낸 참조에만 낸다(6.2절)
        }

        // Sparks 클래스 필드: session instance 저장소(SparksRuntime 2.2절).
        if (local.classIndex != NoBytecodeIndex) {
            uint64* values = nullptr;
            VmBuffer** buffers = nullptr;
            uint32 instance = NoBytecodeIndex;
            uint32 where = 0;
            if (session_ == nullptr ||
                !session_->FieldSlots(object, *owner, local.classIndex, bank, local.offset, c,
                                      values, buffers, instance, where)) {
                dropNew(0);
                return VmFaultKind::ContractViolation;
            }

            // 이 필드의 버퍼를 앞 명령이 복제하지 않고 고쳤는지다(ScriptRuntime 57장 ip-D5).
            bool inPlace = false;
            if (!get && bank == static_cast<uint32>(BytecodeBank::Buf)) {
                inPlace = writtenInPlace_ != nullptr && writtenInPlace_ == banks.b[bb] &&
                          buffers[0] == banks.b[bb];
                writtenInPlace_ = nullptr;
            }

            // instance 메모리 예산(SparksRuntime 2.6절 — Buf 필드 쓰기에서 거부).
            if (!get && !staging && bank == static_cast<uint32>(BytecodeBank::Buf) &&
                !session_->FitsInstanceMemory(instance, where, banks.b[bb])) {
                return VmFaultKind::BudgetExceeded;
            }

            // 표준 복제 컨테이너의 원소 수 상한이다(ScriptRuntime 56장 7b-D31). 원소를 늘린 쓰기만
            // 막는다: reload로 상한이 줄어 이미 넘은 목록에서도 지우기와 원소 고치기는 된다.
            if (!get && !staging && local.elementLimit != 0 && banks.b[bb] != nullptr) {
                const uint32 before = buffers[0] == nullptr ? 0 : buffers[0]->count;
                const uint32 after = banks.b[bb]->count;
                if (after > local.elementLimit && after > before) {
                    limitedField_ = DecodeAx(extra);
                    return VmFaultKind::BudgetExceeded;
                }
            }

            // 쓰기 전에 조각의 시작 값을 기록한다(Changed — SparksRuntime 2.3절).
            if (!get && !staging) {
                const VmFaultKind noted =
                    session_->NoteWrite(instance, *link_, DecodeAx(extra), bank, where, c, error);
                if (noted != VmFaultKind::None || error != ErrorCode::None) {
                    dropNew(bank == static_cast<uint32>(BytecodeBank::Ref) ? values[0] : 0);
                    return noted;
                }
            }

            // 값이 바뀌는지(OnFieldWritten — ScriptRuntime 9절, Changed와 같은 비교): 유지 자원
            // 해제가 이전 값을 지우기 전에 본다(null로 비우는 쓰기도 바뀜이다). `$init`·임시 저장소
            // 쓰기는 알리지 않는다.
            bool changed = false;
            if (!get && !staging && !session_->initializing_) {
                changed = inPlace && inPlaceChanged_;
                for (uint32 slot = 0; slot < c && !changed && !inPlace; ++slot) {
                    if (bank == static_cast<uint32>(BytecodeBank::Buf)) {
                        changed = !VmValuesSame(buffers[slot], banks.b[bb + slot], *this);
                    } else {
                        const uint64* registers = bank == 0 ? banks.s : banks.r;
                        changed = values[slot] != registers[bb + slot];
                    }
                }
            }

            // 편집 World: 값을 바꾸기 전에 host가 앞 값을 뜨거나 막는다(ScriptRuntime 55장 13b-D6).
            if (changed && host->WatchesFieldWrites()) {
                const VmFaultKind refused = host->OnFieldWriting(object);
                if (refused != VmFaultKind::None) {
                    dropNew(bank == static_cast<uint32>(BytecodeBank::Ref) ? values[0] : 0);
                    return refused;
                }
            }

            // 유지 자원 필드: 새 자원(우변 — 이미 획득)을 저장하기 전에 이전 값을 멈춘다(획득 →
            // 이전 해제 → 저장, SL 7.1절).
            if (!get && local.held && bank == static_cast<uint32>(BytecodeBank::Ref) &&
                values[0] != 0 && values[0] != banks.r[bb]) {
                host->ReleaseHeld(values[0]);
                values[0] = 0;
            }

            // 임시 저장소의 초안 handle은 다시 읽지 않는다(초안은 NEWC 결과 레지스터로만 흐른다 —
            // 초안 쓰기와 자리 하나의 계약, EI2f9 f9-D3).
            if (get && staging && bank == static_cast<uint32>(BytecodeBank::Ref)) {
                for (uint32 slot = 0; slot < c; ++slot) {
                    if (session_->DraftIndex(values[slot]) != NoBytecodeIndex) {
                        return VmFaultKind::ContractViolation;
                    }
                }
            }

            const uint32 at = get ? a : bb;
            for (uint32 slot = 0; slot < c; ++slot) {
                if (bank == static_cast<uint32>(BytecodeBank::Buf)) {
                    VmBuffer*& from = get ? buffers[slot] : banks.b[at + slot];
                    VmBuffer*& to = get ? banks.b[at + slot] : buffers[slot];
                    // 필드의 다음 원소 ID는 줄지 않는다(7b-D13). 레지스터의 값이 앞서 읽은 것이면
                    // 그 사이에 필드가 쓴 번호를 모른다. 번호를 1부터 새로 매긴 버퍼는 그대로 둔다.
                    if (!get && from != nullptr && to != nullptr &&
                        from->kind == VmBufferKind::NetArray &&
                        from->nextElementId < to->nextElementId &&
                        to->nextElementId - from->nextElementId <= VmElementIdRestartGap) {
                        from->nextElementId = to->nextElementId;
                    }

                    Retain(from);
                    VmBuffer* previous = to;
                    to = from;
                    Release(previous);
                } else {
                    uint64* registers = bank == 0 ? banks.s : banks.r;
                    if (get) {
                        registers[at + slot] = values[slot];
                    } else {
                        values[slot] = registers[at + slot];
                    }
                }
            }

            // spawn 뒤 쓰기 bit(SparksReload K5 — 새 기본값은 쓰지 않은 필드에만).
            if (!get && !staging) {
                session_->MarkWritten(instance, bank, where, c);
            }

            if (changed) {
                host->OnFieldWritten(object, *owner, local.classIndex, local.field);
            }

            return VmFaultKind::None;
        }

        call.binding_ = link_->hosts_[DecodeAx(extra)].id;
        place(bank, get ? a : bb, c);
        fault = get ? host->GetField(call, object) : host->SetField(call, object);
        break;
    }
    case Opcode::GetCtx:
        call.binding_ = link_->hosts_[DecodeBx(word)].id;
        place(static_cast<uint32>(BytecodeBank::Ref), a, 1);
        fault = host->GetContext(call);
        break;
    case Opcode::CallN:
    case Opcode::CallL:
        call.binding_ = link_->hosts_[DecodeBx(word)].id;
        window();
        fault = host->CallNative(call);
        break;
    case Opcode::NewLit: {
        // 결과는 결과 bank 창 0번에 받아 레지스터 A로 옮긴다(Buf는 참조를 옮긴다).
        const uint32 payload = DecodeAx(extra);
        const VmHostBinding& binding = link_->hosts_[payload & VmNewLitRefMask];
        const uint32 bank = (payload >> VmNewLitBankShift) & VmNewLitBankMask;
        const uint32 arguments = (payload >> VmNewLitCountShift) & VmNewLitCountMask;
        if (bank != binding.bank) {
            return VmFaultKind::ContractViolation;
        }

        call.binding_ = binding.id;
        if (arguments == 0) {
            // 이름 지정 인자가 없으면 창이 없다: 결과 레지스터 A를 바로 준다.
            place(bank, a, binding.slots);
            fault = host->MakeLiteral(call);
            break;
        }

        if (uint32(current.frame[bank]) - current.registers[bank] < binding.slots) {
            return VmFaultKind::ContractViolation;
        }

        // 리터럴 인자에 초안을 두지 않는다(EI2f9 f9-D3).
        if (DraftAmong(banks.r + current.registers[1],
                       uint32(current.frame[1]) - current.registers[1])) {
            return VmFaultKind::ContractViolation;
        }

        window();
        fault = host->MakeLiteral(call);
        if (fault != VmFaultKind::None || call.error_ != ErrorCode::None) {
            break;
        }

        const uint32 base = current.registers[bank];
        for (uint32 slot = 0; slot < binding.slots; ++slot) {
            if (bank == static_cast<uint32>(BytecodeBank::Scalar)) {
                banks.s[a + slot] = banks.s[base + slot];
            } else if (bank == static_cast<uint32>(BytecodeBank::Ref)) {
                banks.r[a + slot] = banks.r[base + slot];
            } else if (a + slot != base + slot) {
                VmBuffer* previous = banks.b[a + slot];
                banks.b[a + slot] = banks.b[base + slot];
                banks.b[base + slot] = nullptr;
                Release(previous);
            }
        }

        break;
    }
    default:
        return VmFaultKind::ContractViolation;
    }

    error = call.error_;
    ignored_ = call.ignored_;
    return fault;
}

uint64 VmHostCall::Viewer() const noexcept {
    const VmSession* session = execution_ != nullptr ? execution_->session_ : nullptr;
    return session != nullptr ? session->CurrentViewer() : 0;
}

bool VmHost::IsPendingDestroy(uint64) noexcept {
    return false;
}

uint64 VmHost::RandomSeed(uint64 handle) noexcept {
    return handle;
}

void VmHost::OnIgnored(const VmIgnoredSite&) noexcept {
}

void VmHost::OnFault(const VmFault&, uint64) noexcept {
}

void VmHost::OnTryFailed(const VmFailedTrySite&) noexcept {
}

bool VmHost::OnScriptLog(const VmLogSite&, VmLogLevel, StringView) noexcept {
    return false;
}

void VmExecution::NoteIgnored(uint32 word) noexcept {
    const uint32 reason = ignored_;
    ignored_ = 0;
    if (reason == 0 || frames_.IsEmpty()) {
        return;
    }

    VmIgnoredSite site;
    const uint32 function = frames_[frames_.Size() - 1].function;
    site.module = link_;
    site.generation = link_ != nullptr ? link_->generation_ : 0;
    site.function = function;
    site.address = word - module_->functions[function].firstWord;
    site.reason = reason;
    if (word < module_->locations.Size()) {
        site.location = module_->locations[word];
    }

    if (session_ != nullptr) {
        session_->RecordIgnored(site);
        return;
    }

    // session이 없으면 테이블이 없다 — 요청마다 알린다(count 1).
    site.count = 1;
    if (link_ != nullptr && link_->host_ != nullptr) {
        link_->host_->OnIgnored(site);
    }
}

void VmExecution::NoteFailedTry(uint32 word, uint64 errorCode) noexcept {
    // session이 없으면 부른 쪽이 결과(Ended·errorCode)를 바로 본다. 초기값 캡처와 reload의 새
    // 기본값 만들기는 host를 부르지 않고 기록도 남기지 않는다(FillsInitialValues).
    if (session_ == nullptr || frames_.IsEmpty() || FillsInitialValues()) {
        return;
    }

    VmFailedTrySite site;
    const uint32 function = frames_[frames_.Size() - 1].function;
    site.module = link_;
    site.generation = link_ != nullptr ? link_->generation_ : 0;
    site.function = function;
    site.address = word - module_->functions[function].firstWord;
    site.errorCode = errorCode;
    if (word < module_->locations.Size()) {
        site.location = module_->locations[word];
    }

    session_->RecordFailedTry(site);
}

bool VmHost::IsVisible(uint64 handle, uint64) noexcept {
    return IsAlive(handle);
}

} // namespace rocks::sparks
