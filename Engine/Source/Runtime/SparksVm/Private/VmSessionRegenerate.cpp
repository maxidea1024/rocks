#include <Core/Move.h>
#include <SparksVm/VmSession.h>
#include "VmReloadConvert.h"

// R3 재생성의 instance 값 보관·복원이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.40절 c4-D2):
// 옛 instance의 쓴 필드를 session 밖에 담고, 새 revision 클래스의 새 instance에 이름 대응으로
// 다시 쓴다(R2 보존 규칙 — 옮김·변환·손실).

namespace rocks::sparks {

namespace {

// 변환되는 필드 하나의 slot 상한이다(`E?` Scalar 2 — 그 밖은 1, VmSessionReload와 같다).
constexpr uint32 MaxRegenConvertedSlots = 2;

constexpr uint32 RegenScalarBank = static_cast<uint32>(BytecodeBank::Scalar);
constexpr uint32 RegenRefBank = static_cast<uint32>(BytecodeBank::Ref);
constexpr uint32 RegenBufBank = static_cast<uint32>(BytecodeBank::Buf);

// 문자열 번호의 글자다(NoIndex면 빈 글자).
StringView RegenText(const BytecodeModule& module, uint32 index) noexcept {
    return index == NoBytecodeIndex ? StringView() : module.String(index);
}

uint64 RegenBits(const VmBuffer* buffer) noexcept {
    return static_cast<uint64>(reinterpret_cast<usize>(buffer));
}

VmBuffer* RegenBuffer(uint64 bits) noexcept {
    return reinterpret_cast<VmBuffer*>(static_cast<usize>(bits));
}

// 보관 필드의 클래스 이름과 필드 이름이다.
StringView RegenSavedClass(const VmSavedField& saved) noexcept {
    const BytecodeModule& module = saved.module->Module();
    return module.String(module.classes[saved.classIndex].name);
}

StringView RegenSavedName(const VmSavedField& saved) noexcept {
    const BytecodeModule& module = saved.module->Module();
    return module.String(module.classFields[saved.field].name);
}

} // namespace

void VmSession::ReleaseSavedValues(VmSavedValues& saved) noexcept {
    for (const VmSavedField& field : saved.fields) {
        const BytecodeTypeField& declared = field.module->Module().classFields[field.field];
        if (declared.bank != RegenBufBank) {
            continue;
        }

        for (uint32 slot = 0; slot < declared.slots; ++slot) {
            execution_.Release(RegenBuffer(saved.values[field.first + slot]));
        }
    }

    saved.fields.Clear();
    saved.values.Clear();
    saved.held = 0;
}

Result<void> VmSession::SaveInstanceValues(uint32 instance, VmSavedValues& out) noexcept {
    ReleaseSavedValues(out);
    if (execution_.running_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (deferEventRemovals_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (closed_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (instance >= instances_.Size() || !instances_[instance].attached) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto fail = [&](ErrorCode error) noexcept {
        ReleaseSavedValues(out);
        return Result<void>::Failure(error);
    };
    const VmLinkedModule* chainModules[MaxBaseDepth] = {};
    uint32 chainClasses[MaxBaseDepth] = {};
    const uint32 depth = Chain(instance, chainModules, chainClasses);
    const Instance& entry = instances_[instance];
    for (uint32 at = 0; at < depth; ++at) {
        const VmLinkedModule& module = *chainModules[at];
        const BytecodeClass& owner = module.Module().classes[chainClasses[at]];
        for (uint32 field = owner.firstField; field < owner.firstField + owner.fieldCount;
             ++field) {
            VmFieldLocation location;
            if (!FieldLocation(module, chainClasses[at], field, location)) {
                return fail(ErrorCode::InvalidArgument);
            }

            bool written = false;
            for (uint32 slot = 0; slot < location.slots; ++slot) {
                written = written || FieldWritten(instance, location.bank, location.at + slot);
            }

            if (!written) {
                continue;
            }

            // 유지 자원은 옛 instance가 끝나며 멈춘다 — 옮길 값이 없다.
            if ((module.Module().classFields[field].flags & BytecodeFieldHeld) != 0) {
                ++out.held;
                continue;
            }

            if (!out.values.TryReserve(out.values.Size() + location.slots) ||
                !out.fields.TryPushBack(VmSavedField{&module, chainClasses[at], field,
                                                     static_cast<uint32>(out.values.Size())})) {
                return fail(ErrorCode::OutOfMemory);
            }

            for (uint32 slot = 0; slot < location.slots; ++slot) {
                const usize place = usize(location.at) + slot;
                uint64 value = 0;
                if (location.bank == RegenScalarBank) {
                    value = entry.scalars[place];
                } else if (location.bank == RegenRefBank) {
                    value = entry.refs[place];
                } else {
                    execution_.Retain(entry.buffers[place]);
                    value = RegenBits(entry.buffers[place]);
                }

                static_cast<void>(out.values.TryPushBack(value)); // 예약했다
            }
        }
    }

    return Result<void>::Success();
}

Result<void> VmSession::RestoreInstanceValues(uint32 instance, const VmSavedValues& saved,
                                              VmRestoreReport& report) noexcept {
    report = VmRestoreReport{};
    if (execution_.running_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (deferEventRemovals_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (closed_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (instance >= instances_.Size() || !instances_[instance].attached) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint8> used(*allocator_);
    if (!used.TryResize(saved.fields.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint8& mark : used) {
        mark = 0;
    }

    // 아직 쓰지 않은 보관 필드 중 이름이 name인 것(className이 비지 않으면 그 클래스만)이다.
    const auto findSaved = [&](StringView className, StringView name) noexcept {
        for (usize at = 0; at < saved.fields.Size(); ++at) {
            if (used[at] == 0 && RegenSavedName(saved.fields[at]) == name &&
                (className.IsEmpty() || RegenSavedClass(saved.fields[at]) == className)) {
                return at;
            }
        }

        return saved.fields.Size();
    };
    const VmLinkedModule* chainModules[MaxBaseDepth] = {};
    uint32 chainClasses[MaxBaseDepth] = {};
    const uint32 depth = Chain(instance, chainModules, chainClasses);
    for (uint32 at = 0; at < depth; ++at) {
        const VmLinkedModule& module = *chainModules[at];
        const BytecodeModule& after = module.Module();
        const BytecodeClass& owner = after.classes[chainClasses[at]];
        const StringView className = after.String(owner.name);
        for (uint32 field = owner.firstField; field < owner.firstField + owner.fieldCount;
             ++field) {
            const BytecodeTypeField& declared = after.classFields[field];
            if ((declared.flags & BytecodeFieldHeld) != 0) {
                continue;
            }

            // 원천: 같은 클래스의 같은 이름 → 사슬 어디서든 같은 이름 → `@formerly`(같은 클래스
            // 먼저).
            const StringView name = after.String(declared.name);
            usize source = findSaved(className, name);
            if (source == saved.fields.Size()) {
                source = findSaved(StringView(), name);
            }

            if (source == saved.fields.Size() && declared.formerName != NoBytecodeIndex) {
                const StringView former = after.String(declared.formerName);
                source = findSaved(className, former);
                if (source == saved.fields.Size()) {
                    source = findSaved(StringView(), former);
                }
            }

            if (source == saved.fields.Size()) {
                continue; // 새 필드(새 기본값)
            }

            used[source] = 1;
            const VmSavedField& origin = saved.fields[source];
            const BytecodeModule& before = origin.module->Module();
            const BytecodeTypeField& previous = before.classFields[origin.field];
            VmFieldLocation location;
            if (!FieldLocation(module, chainClasses[at], field, location)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const bool layout =
                RegenText(after, declared.type) == RegenText(before, previous.type) &&
                declared.bank == previous.bank && declared.slots == previous.slots;
            const bool same =
                layout && RegenText(after, declared.shape) == RegenText(before, previous.shape);
            Instance& entry = instances_[instance];
            if (same) {
                for (uint32 slot = 0; slot < declared.slots; ++slot) {
                    const usize place = usize(location.at) + slot;
                    const uint64 value = saved.values[origin.first + slot];
                    if (declared.bank == RegenScalarBank) {
                        entry.scalars[place] = value;
                    } else if (declared.bank == RegenRefBank) {
                        entry.refs[place] = value;
                    } else {
                        VmBuffer* const incoming = RegenBuffer(value);
                        execution_.Retain(incoming);
                        execution_.Release(entry.buffers[place]);
                        entry.buffers[place] = incoming;
                    }
                }

                SetWrittenBits(instance, location.bank, location.at, location.slots);
                ++report.moved;
                continue;
            }

            const bool scalar = declared.bank == RegenScalarBank;
            bool convertible = layout && (scalar || declared.bank == RegenBufBank) &&
                               declared.slots <= MaxRegenConvertedSlots;
            if (convertible) {
                const VmReloadConverter probe(execution_, before, module, *allocator_);
                convertible = probe.Convertible(RegenText(after, declared.type));
            }

            if (!convertible) {
                ++report.lost; // 형식이 바뀌었다(새 기본값)
                continue;
            }

            // 변환(32.18절 c-D3과 같다): 바탕은 새 instance의 지금 값(새 기본값)이고 결과 버퍼는
            // 참조 하나씩을 쥔다.
            uint64 oldValue[MaxRegenConvertedSlots] = {};
            uint64 baseValue[MaxRegenConvertedSlots] = {};
            uint64 newValue[MaxRegenConvertedSlots] = {};
            for (uint32 slot = 0; slot < declared.slots; ++slot) {
                const usize place = usize(location.at) + slot;
                oldValue[slot] = saved.values[origin.first + slot];
                baseValue[slot] = scalar ? entry.scalars[place] : RegenBits(entry.buffers[place]);
            }

            VmReloadConverter converter(execution_, before, module, *allocator_);
            if (!converter.Value(RegenText(after, declared.type), declared.bank, declared.slots,
                                 oldValue, baseValue, newValue)) {
                return Result<void>::Failure(converter.Error());
            }

            for (uint32 slot = 0; slot < declared.slots; ++slot) {
                const usize place = usize(location.at) + slot;
                if (scalar) {
                    entry.scalars[place] = newValue[slot];
                } else {
                    execution_.Release(entry.buffers[place]);
                    entry.buffers[place] = RegenBuffer(newValue[slot]);
                }
            }

            SetWrittenBits(instance, location.bank, location.at, location.slots);
            report.converted += converter.Lossy() ? 0 : 1;
            report.lost += converter.Lossy() ? 1 : 0;
        }
    }

    for (const uint8 mark : used) {
        report.unmatched += mark == 0 ? 1 : 0;
    }

    report.held = saved.held;
    return Result<void>::Success();
}

} // namespace rocks::sparks
