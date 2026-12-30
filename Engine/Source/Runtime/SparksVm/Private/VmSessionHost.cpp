#include <SparksVm/VmSession.h>
#include "VmValues.h"

// session의 host 연동 API다(Docs/Design/ScriptRuntime/README.ko.md 9절 — EI2d1): 초기값 캡처(엔진
// 객체 없는 `$init` — 기반 사슬 임시 저장소), 캡처로 만드는 instance, 생성 뒤 `$init`, host의 필드
// 저장소 접근.

namespace rocks::sparks {

bool VmSession::IsStaging(const VmLinkedModule& module, uint32 classIndex) const noexcept {
    if (staging_.module == nullptr) {
        return false;
    }

    if (staging_.module == &module && staging_.classIndex == classIndex) {
        return true;
    }

    if (staging_.mode != StagingMode::Chain) {
        return false;
    }

    // Chain: 임시 저장소 클래스의 기반 사슬에 있는 클래스다(모듈 경계를 넘는 Sparks 기반 포함).
    const VmLinkedModule* modules[MaxBaseDepth] = {};
    uint32 classes[MaxBaseDepth] = {};
    const uint32 depth = ChainOf(*staging_.module, staging_.classIndex, modules, classes);
    for (uint32 at = 1; at < depth; ++at) {
        if (modules[at] == &module && classes[at] == classIndex) {
            return true;
        }
    }

    return false;
}

uint32 VmSession::ChainOf(const VmLinkedModule& module, uint32 classIndex,
                          const VmLinkedModule* (&modules)[MaxBaseDepth],
                          uint32 (&classes)[MaxBaseDepth]) const noexcept {
    uint32 depth = 0;
    const VmLinkedModule* current = &module;
    uint32 currentClass = classIndex;
    while (depth < MaxBaseDepth) {
        modules[depth] = current;
        classes[depth] = currentClass;
        ++depth;
        const VmLinkedModule* baseModule = nullptr;
        uint32 baseClass = NoBytecodeIndex;
        if (!BaseOf(*current, currentClass, baseModule, baseClass)) {
            break;
        }

        current = baseModule;
        currentClass = baseClass;
    }

    return depth;
}

void VmSession::ReleaseInitialValues(VmInitialValues& values) noexcept {
    for (VmBuffer*& buffer : values.buffers) {
        execution_.Release(buffer);
        buffer = nullptr;
    }

    for (VmBuffer*& buffer : values.componentBuffers) {
        execution_.Release(buffer);
        buffer = nullptr;
    }

    values.scalars.Clear();
    values.refs.Clear();
    values.buffers.Clear();
    values.components.Clear();
    values.componentWrites.Clear();
    values.componentValues.Clear();
    values.componentBuffers.Clear();
    values.module = nullptr;
    values.classIndex = NoBytecodeIndex;
}

bool VmSession::DraftWriteCall(VmInitialValues& values, uint32 write, VmHostCall& call) noexcept {
    if (write >= values.componentWrites.Size()) {
        return false;
    }

    const VmComponentWrite& entry = values.componentWrites[write];
    call = VmHostCall();
    call.execution_ = &execution_;
    call.binding_ = entry.binding;
    if (entry.bank == static_cast<uint8>(BytecodeBank::Scalar)) {
        call.scalars_ = Span<uint64>(values.componentValues.Data() + entry.at, entry.slots);
    } else if (entry.bank == static_cast<uint8>(BytecodeBank::Ref)) {
        call.refs_ = Span<uint64>(values.componentValues.Data() + entry.at, entry.slots);
    } else {
        call.buffers_ = Span<VmBuffer*>(values.componentBuffers.Data() + entry.at, entry.slots);
    }

    return true;
}

bool VmSession::LocalDraftWriteClass(const VmInitialValues& values, uint32 write,
                                     const VmLinkedModule*& owner,
                                     uint32& classIndex) const noexcept {
    if (write >= values.componentWrites.Size()) {
        return false;
    }

    const VmComponentWrite& entry = values.componentWrites[write];
    if (!entry.local || entry.draft >= values.components.Size()) {
        return false;
    }

    const VmLinkedModule* module = values.components[entry.draft].module;
    if (module == nullptr || entry.ref >= module->localFields_.Size()) {
        return false;
    }

    // 다른 모듈 필드는 주인 링크가 그 뒤 다시 링크됐으면 적용하지 않는다(EI6e4 e4-D4).
    classIndex = module->localFields_[entry.ref].classIndex;
    owner = module->FieldOwner(entry.ref);
    return classIndex != NoBytecodeIndex && owner != nullptr;
}

bool VmSession::LocalDraftWriteFits(const VmInitialValues& values, uint32 write) const noexcept {
    const VmLinkedModule* owner = nullptr;
    uint32 classIndex = NoBytecodeIndex;
    if (!LocalDraftWriteClass(values, write, owner, classIndex)) {
        return false;
    }

    const VmComponentWrite& entry = values.componentWrites[write];
    const VmLinkedModule::LocalField& local =
        values.components[entry.draft].module->localFields_[entry.ref];
    return !local.held && local.bank == entry.bank && local.slots == entry.slots;
}

Result<void> VmSession::ApplyLocalDraftWrite(const VmInitialValues& values, uint32 write,
                                             uint64 handle) noexcept {
    const VmLinkedModule* owner = nullptr;
    uint32 classIndex = NoBytecodeIndex;
    // 유지 자원 필드는 획득·해제 짝이 있어 기본값으로 두지 않는다(SL 필드 초기값이 낼 수 없다).
    if (!LocalDraftWriteClass(values, write, owner, classIndex) ||
        !LocalDraftWriteFits(values, write)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const VmComponentWrite& entry = values.componentWrites[write];
    const VmLinkedModule& module = *values.components[entry.draft].module;
    const VmLinkedModule::LocalField& local = module.localFields_[entry.ref];
    if (Find(handle) == NoBytecodeIndex) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    uint64* slots = nullptr;
    VmBuffer** buffers = nullptr;
    uint32 instance = NoBytecodeIndex;
    uint32 where = 0;
    if (!FieldSlots(handle, *owner, classIndex, entry.bank, local.offset, entry.slots, slots,
                    buffers, instance, where) ||
        instance == NoBytecodeIndex) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (entry.bank == static_cast<uint8>(BytecodeBank::Buf)) {
        for (uint32 slot = 0; slot < entry.slots; ++slot) {
            if (!FitsInstanceMemory(instance, where + slot,
                                    values.componentBuffers[entry.at + slot])) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }
        }

        for (uint32 slot = 0; slot < entry.slots; ++slot) {
            VmBuffer* incoming = values.componentBuffers[entry.at + slot];
            execution_.Retain(incoming);
            VmBuffer* previous = buffers[slot];
            buffers[slot] = incoming;
            execution_.Release(previous);
        }
    } else {
        for (uint32 slot = 0; slot < entry.slots; ++slot) {
            slots[slot] = values.componentValues[entry.at + slot];
        }
    }

    // 생성 인자는 소유자의 override다 — component 클래스 reload의 새 기본값이 덮지 않게 쓰기 bit를
    // 세운다(SparksReload K5).
    SetWrittenBits(instance, entry.bank, where, entry.slots);
    return Result<void>::Success();
}

uint32 VmSession::DraftIndex(uint64 handle) const noexcept {
    if (capture_ == nullptr || handle == 0) {
        return NoBytecodeIndex;
    }

    for (usize index = 0; index < capture_->components.Size(); ++index) {
        if (capture_->components[index].handle == handle) {
            return static_cast<uint32>(index);
        }
    }

    return NoBytecodeIndex;
}

VmFaultKind VmSession::RecordDraftWrite(uint32 draft, const VmLinkedModule& link, uint32 ref,
                                        bool local, uint32 bank, const uint64* values,
                                        VmBuffer* const* buffers, uint32 slots,
                                        ErrorCode& error) noexcept {
    VmInitialValues& capture = *capture_;
    // 초안은 만든 `$init` 안에서만 쓴다(필드 참조 번호는 초안 모듈의 것). 초안을 다른 초안의 값으로
    // 두지 않는다.
    if (capture.components[draft].module != &link) {
        return VmFaultKind::ContractViolation;
    }

    if (bank == static_cast<uint32>(BytecodeBank::Ref)) {
        for (uint32 slot = 0; slot < slots; ++slot) {
            if (DraftIndex(values[slot]) != NoBytecodeIndex) {
                return VmFaultKind::ContractViolation;
            }
        }
    }

    const bool buffer = bank == static_cast<uint32>(BytecodeBank::Buf);
    VmComponentWrite entry;
    entry.draft = draft;
    entry.ref = ref;
    entry.binding = local ? 0 : link.hosts_[ref].id;
    entry.local = local;
    entry.bank = static_cast<uint8>(bank);
    entry.slots = static_cast<uint8>(slots);
    entry.at = static_cast<uint32>(buffer ? capture.componentBuffers.Size()
                                          : capture.componentValues.Size());
    if (auto reserved = capture.componentWrites.TryReserve(capture.componentWrites.Size() + 1);
        !reserved) {
        error = reserved.Error();
        return VmFaultKind::None;
    }

    for (uint32 slot = 0; slot < slots; ++slot) {
        if (buffer) {
            if (auto pushed = capture.componentBuffers.TryPushBack(buffers[slot]); !pushed) {
                error = pushed.Error();
                return VmFaultKind::None;
            }

            execution_.Retain(buffers[slot]);
        } else if (auto pushed = capture.componentValues.TryPushBack(values[slot]); !pushed) {
            error = pushed.Error();
            return VmFaultKind::None;
        }
    }

    // 예약했으므로 실패하지 않는다.
    static_cast<void>(capture.componentWrites.TryPushBack(entry));
    return VmFaultKind::None;
}

bool VmSession::SealDrafts(VmInitialValues& values) noexcept {
    for (VmComponentDraft& draft : values.components) {
        uint32 found = NoBytecodeIndex;
        for (usize at = 0; at < values.refs.Size(); ++at) {
            if (values.refs[at] != draft.handle) {
                continue;
            }

            if (found != NoBytecodeIndex) {
                return false; // 두 자리
            }

            found = static_cast<uint32>(at);
        }

        if (found == NoBytecodeIndex) {
            return false; // 필드에 두지 않은 초안
        }

        draft.refSlot = found;
    }

    for (const VmComponentDraft& draft : values.components) {
        values.refs[draft.refSlot] = 0;
    }

    return true;
}

bool VmSession::SameDrafts(const VmInitialValues& left,
                           const VmInitialValues& right) const noexcept {
    if (left.components.Size() != right.components.Size() ||
        left.componentWrites.Size() != right.componentWrites.Size()) {
        return false;
    }

    for (usize index = 0; index < left.components.Size(); ++index) {
        const VmComponentDraft& a = left.components[index];
        const VmComponentDraft& b = right.components[index];
        if (a.module != b.module || a.typeRef != b.typeRef || a.handle != b.handle ||
            a.refSlot != b.refSlot) {
            return false;
        }
    }

    for (usize index = 0; index < left.componentWrites.Size(); ++index) {
        const VmComponentWrite& a = left.componentWrites[index];
        const VmComponentWrite& b = right.componentWrites[index];
        if (a.draft != b.draft || a.ref != b.ref || a.local != b.local || a.bank != b.bank ||
            a.slots != b.slots) {
            return false;
        }

        for (uint32 slot = 0; slot < a.slots; ++slot) {
            const bool same =
                a.bank == static_cast<uint8>(BytecodeBank::Buf)
                    ? VmValuesSame(left.componentBuffers[a.at + slot],
                                   right.componentBuffers[b.at + slot], execution_)
                    : left.componentValues[a.at + slot] == right.componentValues[b.at + slot];
            if (!same) {
                return false;
            }
        }
    }

    return true;
}

Result<bool> VmSession::CaptureOnce(const VmLinkedModule& module, uint32 classIndex,
                                    VmInitialValues& values) noexcept {
    uint32 start[BytecodeBankCount] = {};
    if (!RegionStart(module, classIndex, start)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // 저장소는 instance와 같은 배치(기반 사슬 전체)다. 0·null로 시작한다.
    const BytecodeClass& entry = module.Module().classes[classIndex];
    if (auto resized = values.scalars.TryResize(start[0] + entry.slots[0]); !resized) {
        return Result<bool>::Failure(resized.Error());
    }

    if (auto resized = values.refs.TryResize(start[1] + entry.slots[1]); !resized) {
        return Result<bool>::Failure(resized.Error());
    }

    if (auto resized = values.buffers.TryResize(start[2] + entry.slots[2]); !resized) {
        return Result<bool>::Failure(resized.Error());
    }

    for (uint64& value : values.scalars) {
        value = 0;
    }

    for (uint64& value : values.refs) {
        value = 0;
    }

    for (VmBuffer*& value : values.buffers) {
        value = nullptr;
    }

    // 사슬 임시 저장소를 연다: 사슬 클래스의 필드 명령은 이 저장소를 쓰고, host 호출·캡처 불가
    // 언어 함수는 막힌다. 끝나면(실패 포함) 닫는다.
    staging_.module = &module;
    staging_.classIndex = classIndex;
    staging_.mode = StagingMode::Chain;
    staging_.scalars = values.scalars.Data();
    staging_.refs = values.refs.Data();
    staging_.buffers = values.buffers.Data();
    staging_.sizes[0] = static_cast<uint32>(values.scalars.Size());
    staging_.sizes[1] = static_cast<uint32>(values.refs.Size());
    staging_.sizes[2] = static_cast<uint32>(values.buffers.Size());
    capturing_ = true;
    capture_ = &values;
    struct CloseStaging {
        VmSession& session;
        ~CloseStaging() noexcept {
            session.staging_ = Staging();
            session.capturing_ = false;
            session.capture_ = nullptr;
        }
    } close{*this};
    const VmLinkedModule* modules[MaxBaseDepth] = {};
    uint32 classes[MaxBaseDepth] = {};
    const uint32 depth = ChainOf(module, classIndex, modules, classes);
    for (uint32 at = depth; at > 0; --at) {
        const BytecodeClass& link = modules[at - 1]->Module().classes[classes[at - 1]];
        if (link.initializer == NoBytecodeIndex) {
            continue;
        }

        // this는 0이다(엔진 객체 없음 — 사슬 필드는 임시 저장소).
        const uint64 self[] = {0};
        auto called = execution_.Call(*modules[at - 1], link.initializer, {},
                                      Span<const uint64>(self, 1), {}, FragmentLimits(false));
        if (!called) {
            return Result<bool>::Failure(called.Error());
        }

        const VmOutcome outcome = called.Value().outcome;
        execution_.ReleaseReturned();
        if (outcome != VmOutcome::Returned) {
            return Result<bool>::Success(false);
        }
    }

    // component 초안은 instance Ref 자리 정확히 하나에 놓여야 한다(EI2f9 f9-D3).
    return Result<bool>::Success(SealDrafts(values));
}

Result<VmCaptureOutcome> VmSession::CaptureInitialValues(const VmLinkedModule& module,
                                                         uint32 classIndex,
                                                         VmInitialValues& out) noexcept {
    using Out = Result<VmCaptureOutcome>;
    ReleaseInitialValues(out);
    if (closed_ || execution_.running_) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    bool known = false;
    for (const VmLinkedModule* existing : modules_) {
        known = known || existing == &module;
    }

    if (!known || classIndex >= module.Module().classes.Size()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto first = CaptureOnce(module, classIndex, out);
    if (!first || !first.Value()) {
        ReleaseInitialValues(out);
        return first ? Out::Success(VmCaptureOutcome::NeedsInit) : Out::Failure(first.Error());
    }

    // 두 번째 캡처와 값이 같아야 한다(비결정 검사 — Scalar·Ref 비트, Buf는 값 비교).
    VmInitialValues again(*allocator_);
    auto second = CaptureOnce(module, classIndex, again);
    bool same = second && second.Value() && again.scalars.Size() == out.scalars.Size() &&
                again.refs.Size() == out.refs.Size() && again.buffers.Size() == out.buffers.Size();
    for (usize at = 0; same && at < out.scalars.Size(); ++at) {
        same = out.scalars[at] == again.scalars[at];
    }

    for (usize at = 0; same && at < out.refs.Size(); ++at) {
        same = out.refs[at] == again.refs[at];
    }

    for (usize at = 0; same && at < out.buffers.Size(); ++at) {
        same = VmValuesSame(out.buffers[at], again.buffers[at], execution_);
    }

    same = same && SameDrafts(out, again);

    ReleaseInitialValues(again);
    if (!second) {
        ReleaseInitialValues(out);
        return Out::Failure(second.Error());
    }

    // instance 메모리 예산을 넘는 캡처는 생성 뒤 모든 Buf 쓰기가 BudgetExceeded가 되므로 받지
    // 않는다.
    uint64 bytes = 0;
    for (const VmBuffer* buffer : out.buffers) {
        bytes += VmBufferLogicalBytes(buffer);
    }

    if (!same || bytes > budgets_.instanceMemory) {
        ReleaseInitialValues(out);
        return Out::Success(VmCaptureOutcome::NeedsInit);
    }

    out.module = &module;
    out.classIndex = classIndex;
    return Out::Success(VmCaptureOutcome::Captured);
}

Result<uint32> VmSession::AttachInstance(uint64 handle, const VmLinkedModule& module,
                                         uint32 classIndex,
                                         const VmInitialValues* initial) noexcept {
    if (initial != nullptr && (initial->module != &module || initial->classIndex != classIndex)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    // 엔진 instance hook이 생성 중 객체(아직 살아 있지 않다)에 붙이므로 생존을 보지 않는다.
    auto created = NewInstance(handle, module, classIndex, false);
    if (!created || initial == nullptr) {
        return created;
    }

    // 캡처한 값으로 채운다(배치가 같아야 한다 — 다르면 다른 revision의 캡처다). Buf는 참조를 더해
    // 공유한다(VM 값은 COW — 쓰는 쪽이 먼저 복제한다).
    Instance& instance = instances_[created.Value()];
    if (instance.scalars.Size() != initial->scalars.Size() ||
        instance.refs.Size() != initial->refs.Size() ||
        instance.buffers.Size() != initial->buffers.Size()) {
        static_cast<void>(Detach(created.Value()));
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize at = 0; at < instance.scalars.Size(); ++at) {
        instance.scalars[at] = initial->scalars[at];
    }

    for (usize at = 0; at < instance.refs.Size(); ++at) {
        instance.refs[at] = initial->refs[at];
    }

    for (usize at = 0; at < instance.buffers.Size(); ++at) {
        execution_.Retain(initial->buffers[at]);
        instance.buffers[at] = initial->buffers[at];
    }

    return created;
}

Result<VmCallResult> VmSession::RunInit(uint32 instance) noexcept {
    if (closed_ || instance >= instances_.Size() || !instances_[instance].attached ||
        (execution_.running_ && !InOpenSpawn(instance))) {
        return Result<VmCallResult>::Failure(ErrorCode::InvalidArgument);
    }

    VmCallResult init;
    if (auto ran = RunInitializers(instance, init); !ran) {
        return Result<VmCallResult>::Failure(ran.Error());
    }

    return Result<VmCallResult>::Success(init);
}

bool VmSession::FieldLocation(const VmLinkedModule& module, uint32 classIndex, uint32 field,
                              VmFieldLocation& out,
                              Span<const VmReloadModule> pending) const noexcept {
    const BytecodeModule& bytecode = module.Module();
    if (classIndex >= bytecode.classes.Size()) {
        return false;
    }

    const BytecodeClass& entry = bytecode.classes[classIndex];
    uint32 start[BytecodeBankCount] = {};
    if (field < entry.firstField || field >= entry.firstField + entry.fieldCount ||
        !RegionStart(module, classIndex, start, pending)) {
        return false;
    }

    const BytecodeTypeField& slot = bytecode.classFields[field];
    if (slot.bank >= BytecodeBankCount) {
        return false;
    }

    out.bank = slot.bank;
    out.slots = slot.slots;
    out.at = start[slot.bank] + slot.offset;
    return true;
}

bool VmSession::InstanceBufferFits(uint32 instance, uint32 at,
                                   const VmBuffer* incoming) const noexcept {
    return instance < instances_.Size() && instances_[instance].attached &&
           FitsInstanceMemory(instance, at, incoming);
}

VmInstanceStorage VmSession::InstanceStorage(uint32 instance) noexcept {
    if (instance >= instances_.Size() || !instances_[instance].attached) {
        return VmInstanceStorage{};
    }

    Instance& entry = instances_[instance];
    return VmInstanceStorage{Span<uint64>(entry.scalars.Data(), entry.scalars.Size()),
                             Span<uint64>(entry.refs.Data(), entry.refs.Size()),
                             Span<VmBuffer*>(entry.buffers.Data(), entry.buffers.Size())};
}

} // namespace rocks::sparks
