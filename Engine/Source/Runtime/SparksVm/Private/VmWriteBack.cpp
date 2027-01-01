#include <SparksVm/Vm.h>
#include <SparksVm/VmSession.h>
#include "VmContainerLayout.h"
#include "VmLibrary.h"
#include "VmValues.h"

// 필드나 다른 값 안의 버퍼를 복제하지 않고 고쳐도 되는지의 판정이다(Docs/Design/ScriptRuntime
// 57장). `Items.Add(v)`는 필드를 레지스터로 읽어 고치고 되쓴다. 그 사이 필드와 레지스터가 같은
// 버퍼를 쥐므로 참조만 보면 매번 복제해야 한다. 뒤의 명령이 원래 자리에 되쓰는 것이 확실하면
// 다른 누구도 고치는 중의 값을 볼 수 없다.

namespace rocks::sparks {

namespace {

constexpr uint32 VmWriteBankScalar = static_cast<uint32>(BytecodeBank::Scalar);
constexpr uint32 VmWriteBankRef = static_cast<uint32>(BytecodeBank::Ref);
constexpr uint32 VmWriteBankBuf = static_cast<uint32>(BytecodeBank::Buf);

// 되쓰기를 찾아 읽는 명령 수의 상한이다. 컴파일러가 내는 사슬은 경로 한 마디에 많아야 넷이다.
constexpr uint32 VmWriteBackLimit = 32;

// key 묶음의 slot 상한(표지 5비트)이다.
constexpr uint32 VmWriteKeySlots = 32;

// 읽어 나가는 동안 값이 바뀐 레지스터다. 그런 레지스터는 지금 값으로 판단하지 못한다.
class VmChangedRegisters {
public:
    // first부터의 레지스터를 모두 바뀐 것으로 둔다(호출이 결과를 쓰는 창).
    void AddFrom(uint32 first) noexcept {
        from_ = first;
    }

    void Add(uint32 at) noexcept {
        bits_[at / WordBits] |= uint64(1) << (at % WordBits);
    }

    bool Has(uint32 at) const noexcept {
        return at >= from_ || (bits_[at / WordBits] & (uint64(1) << (at % WordBits))) != 0;
    }

private:
    static constexpr uint32 WordBits = 64;
    static constexpr uint32 Registers = 256; // 명령의 레지스터 칸은 8비트다

    uint64 bits_[Registers / WordBits] = {};
    uint32 from_ = Registers;
};

// 문장의 첫 명령인지다. 디버거는 그 앞에서만 멈춘다.
bool VmStartsStatement(const BytecodeModule& module, uint32 word) noexcept {
    usize low = 0;
    usize high = module.statements.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (module.statements[middle].word < word) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < module.statements.Size() && module.statements[low].word == word;
}

const uint64* VmWriteSlots(const VmBuffer* buffer) noexcept {
    return reinterpret_cast<const uint64*>(buffer->Bytes());
}

const VmBuffer* VmWriteChild(uint64 bits) noexcept {
    return reinterpret_cast<const VmBuffer*>(static_cast<usize>(bits));
}

} // namespace

bool VmExecution::StructFieldOf(uint32 ref, BytecodeTypeField& out) const noexcept {
    const uint32 detail = module_->refs[ref].detail;
    if (detail != NoBytecodeIndex) {
        out = module_->typeFields[detail];
        return true;
    }

    const VmHostBinding& host = link_->hosts_[ref];
    out.bank = host.bank;
    out.slots = host.slots;
    out.offset = host.offset;
    return host.slots != 0;
}

bool VmExecution::WritesBackInPlace(VmBuffer* const& slot, uint64 needed,
                                    const WriteInputs& inputs) noexcept {
    if (frames_.IsEmpty() || runSteps_ == nullptr || hostLimits_ == nullptr || HostCallsBlocked()) {
        return false;
    }

    const Frame& frame = frames_[frames_.Size() - 1];
    const BytecodeModule& module = *module_;
    const BytecodeFunction& function = module.functions[frame.function];
    const uint64* scalars = scalars_.Data() + frame.base[VmWriteBankScalar];
    const uint64* refs = refs_.Data() + frame.base[VmWriteBankRef];
    VmBuffer* const* buffers = buffers_.Data() + frame.base[VmWriteBankBuf];
    if (&slot < buffers || &slot >= buffers + function.frame[VmWriteBankBuf]) {
        return false;
    }

    // tracked는 고친 값을 쥔 레지스터 at의 버퍼, count는 고친 뒤의 원소 수, depth는 고친 뒤의 겹
    // 수다.
    const VmBuffer* tracked = slot;
    uint32 at = static_cast<uint32>(&slot - buffers);
    uint64 count = needed;
    uint32 depth = tracked->depth;
    for (const VmBuffer* input : inputs.buffers) {
        const uint32 held = input == nullptr ? 0 : uint32(input->depth) + 1;
        depth = held > depth ? held : depth;
    }

    VmChangedRegisters changed[BytecodeBankCount];
    if (inputs.window) {
        for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
            changed[bank].AddFrom(function.registers[bank]);
        }
    }

    // 레지스터 outerAt의 바깥 버퍼가 추적 버퍼를 쥐고 있다. 바깥을 혼자 쥐었으면 끝이고, 바깥도
    // 다른 자리와 함께 쥐었으면 바깥을 이어서 좇는다.
    enum class Step : uint8 {
        Refused,
        Done,
        Next
    };
    auto outward = [&](const VmBuffer* outer, uint32 outerAt) noexcept {
        if (depth >= MaxBufferDepth || outer->references > 2) {
            return Step::Refused;
        }

        // 바깥을 자기 안에 넣는 쓰기는 복제해야 순환이 생기지 않는다.
        for (const VmBuffer* input : inputs.buffers) {
            if (input == outer) {
                return Step::Refused;
            }
        }

        if (outer->references == 1) {
            return Step::Done;
        }

        tracked = outer;
        at = outerAt;
        count = outer->count;
        depth = depth + 1 > outer->depth ? depth + 1 : outer->depth;
        return Step::Next;
    };

    const uint32 end = function.firstWord + function.wordCount;
    uint32 pc = nextWord_;
    for (uint32 step = 1; step <= VmWriteBackLimit && pc < end; ++step) {
        // 되쓰기까지 예산이 남아야 고친 뒤에 fault가 나지 않는다.
        if (*runSteps_ + step > hostLimits_->instructions ||
            (debugger_ != nullptr && VmStartsStatement(module, pc))) {
            return false;
        }

        const uint32 word = module.words[pc++];
        const uint32 a = DecodeA(word);
        const uint32 b = DecodeB(word);
        const uint32 c = DecodeC(word);
        Step result = Step::Refused;
        switch (DecodeOpcode(word)) {
        case Opcode::MovS:
            changed[VmWriteBankScalar].Add(a);
            continue;
        case Opcode::MovR:
        case Opcode::LoadNullR:
            changed[VmWriteBankRef].Add(a);
            continue;
        case Opcode::MovB:
            // 추적 버퍼의 이동만 지나간다. 다른 이동은 사슬의 바깥을 복사할 수 있다.
            if (b != at) {
                return false;
            }

            at = a;
            changed[VmWriteBankBuf].Add(a);
            continue;
        case Opcode::LoadNullB:
            if (a == at) {
                return false;
            }

            changed[VmWriteBankBuf].Add(a);
            continue;
        case Opcode::SetSFB: {
            BytecodeTypeField field;
            const VmBuffer* outer = buffers[a];
            if (b != at || c != 1 || changed[VmWriteBankBuf].Has(a) || outer == nullptr ||
                !StructFieldOf(DecodeAx(module.words[pc]), field) || field.bank != VmWriteBankBuf ||
                outer->kind != VmBufferKind::Struct || !detail::VmFieldFits(outer, field) ||
                VmWriteChild(VmWriteSlots(outer)[field.offset]) != tracked) {
                return false;
            }

            result = outward(outer, a);
            break;
        }
        case Opcode::SetE: {
            const detail::VmLayout layout = detail::VmDecodeMarker(DecodeAx(module.words[pc]));
            const VmBuffer* outer = buffers[a];
            if (c != at || changed[VmWriteBankBuf].Has(a) || outer == nullptr ||
                layout.valueBank != VmWriteBankBuf || layout.valueSlots != 1 ||
                layout.keyBank > VmWriteBankBuf || outer->capacity == 0 ||
                outer->valueBank != layout.valueBank || outer->valueSlots != layout.valueSlots) {
                return false;
            }

            uint64 key[VmWriteKeySlots] = {};
            for (uint32 part = 0; part < layout.keySlots; ++part) {
                if (changed[layout.keyBank].Has(b + part)) {
                    return false;
                }

                // key로 쓰는 버퍼는 문자열뿐이다. 다른 버퍼면 그 명령이 이 버퍼를 사슬의 바깥으로
                // 보고 복제할 수 있다.
                const VmBuffer* text =
                    layout.keyBank == VmWriteBankBuf ? buffers[b + part] : nullptr;
                if (text != nullptr && text->kind != VmBufferKind::String) {
                    return false;
                }

                key[part] = layout.keyBank == VmWriteBankScalar ? scalars[b + part]
                            : layout.keyBank == VmWriteBankRef
                                ? refs[b + part]
                                : static_cast<uint64>(reinterpret_cast<usize>(buffers[b + part]));
            }

            uint64 element = outer->count;
            if (VmIsList(outer->kind)) {
                element = layout.keyBank == VmWriteBankScalar && layout.keySlots == 1
                              ? key[0]
                              : uint64(outer->count);
            } else if (outer->kind == VmBufferKind::Map && outer->keyBank == layout.keyBank &&
                       outer->keySlots == layout.keySlots) {
                element = detail::VmContainerFind(outer, key);
            }

            const uint64 stride = uint64(outer->keySlots) + outer->valueSlots;
            if (element >= outer->count ||
                VmWriteChild(VmWriteSlots(outer)[element * stride + outer->keySlots]) != tracked) {
                return false;
            }

            result = outward(outer, a);
            break;
        }
        case Opcode::SetFB:
            if (b != at || c != 1 || changed[VmWriteBankRef].Has(a) ||
                !FieldTakesInPlace(DecodeAx(module.words[pc]), refs[a], tracked, count)) {
                return false;
            }

            // 사슬의 뒤 명령이 다시 판정할 때는 처음 고친 명령이 적은 것을 둔다.
            if (writtenInPlace_ == nullptr) {
                writtenInPlace_ = tracked;
                inPlaceChanged_ = true;
            }

            return true;
        default:
            return false;
        }

        if (result != Step::Next) {
            return result == Step::Done;
        }

        ++pc; // SETSF·SETE의 EXTRA
    }

    return false;
}

bool VmExecution::FieldTakesInPlace(uint32 ref, uint64 object, const VmBuffer* stored,
                                    uint64 count) noexcept {
    // CallHost의 SETF가 낼 수 있는 fault와 알림의 조건이다. 하나라도 어긋나면 복제하고 SETF에
    // 맡긴다.
    const VmLinkedModule::LocalField& local = link_->localFields_[ref];
    const VmLinkedModule* owner = link_->FieldOwner(ref);
    if (session_ == nullptr || link_->host_ == nullptr || local.classIndex == NoBytecodeIndex ||
        owner == nullptr || session_->capture_ != nullptr ||
        session_->IsStaging(*owner, local.classIndex) || link_->host_->WatchesFieldWrites() ||
        !Alive(object)) {
        return false;
    }

    uint64* values = nullptr;
    VmBuffer** buffers = nullptr;
    uint32 instance = NoBytecodeIndex;
    uint32 where = 0;
    if (!session_->FieldSlots(object, *owner, local.classIndex, VmWriteBankBuf, local.offset, 1,
                              values, buffers, instance, where) ||
        buffers[0] != stored) {
        return false;
    }

    // 조각의 첫 쓰기면 SETF가 필드의 지금 버퍼를 시작 값으로 남긴다. 그 전에 고치면 시작 값이
    // 바뀐다.
    if (!session_->HasStartValue(instance, VmWriteBankBuf, where)) {
        return false;
    }

    const bool grows = count > stored->count;
    if (grows && local.elementLimit != 0 && count > local.elementLimit) {
        return false;
    }

    const uint64 bytes =
        grows ? count * (uint64(stored->keySlots) + stored->valueSlots) * sizeof(uint64)
              : VmBufferLogicalBytes(stored);
    return session_->FitsInstanceMemory(instance, where, bytes);
}

} // namespace rocks::sparks
