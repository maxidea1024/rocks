#include <PlumeVm/PlumeVmProgramBuilder.h>

#include "PlumeVmAllocator.h"
#include "PlumeVmFormat.h"

#include <Platform/Memory.h>

namespace rocks {

namespace {

// Uniform 표지다: 상수 bit + 0x4000 + index. Finish가 프로그램 상수 수를 더한 실제 slot으로 고친다.
constexpr uint16 UniformMarker = 0x4000;
constexpr uint16 UniformIndexMask = 0x3FFF;
static_assert(PlumeVmBuilderMaxLiterals == UniformMarker);
static_assert(PlumeVmBuilderMaxUniforms == UniformIndexMask);

bool IsUniformMarker(uint16 word) noexcept {
    return word != PlumeVmDiscardOperand && (word & PlumeVmConstantBit) != 0 &&
           (word & UniformMarker) != 0;
}

} // namespace

PlumeVmProgramBuilder::PlumeVmProgramBuilder() noexcept
    : literals_(detail::PlumeVmAllocator()), dataSets_(detail::PlumeVmAllocator()),
      externals_(detail::PlumeVmAllocator()), scopes_(detail::PlumeVmAllocator()),
      names_(detail::PlumeVmAllocator()), code_(detail::PlumeVmAllocator()),
      uniformFixups_(detail::PlumeVmAllocator()) {
}

uint16 PlumeVmProgramBuilder::AddRegister() noexcept {
    return AddRegisters(1);
}

uint16 PlumeVmProgramBuilder::AddRegisters(uint16 count) noexcept {
    const uint16 first = registerCount_;
    if (static_cast<uint32>(registerCount_) + count > UniformIndexMask) {
        overflow_ = true;
        return first;
    }

    registerCount_ = static_cast<uint16>(registerCount_ + count);
    return first;
}

uint16 PlumeVmProgramBuilder::LiteralBits(uint32 bits) noexcept {
    const usize index = literals_.Size();
    if (index >= UniformMarker) {
        overflow_ = true;
        return PlumeVmConstantBit;
    }

    failed_ |= !literals_.TryPushBack(bits);
    return static_cast<uint16>(PlumeVmConstantBit | index);
}

uint16 PlumeVmProgramBuilder::LiteralFloat(float value) noexcept {
    return LiteralBits(platform::BitCast<uint32>(value));
}

uint16 PlumeVmProgramBuilder::LiteralInt(int32 value) noexcept {
    return LiteralBits(static_cast<uint32>(value));
}

uint16 PlumeVmProgramBuilder::Uniform(uint16 index) noexcept {
    // 0x3FFF는 표지가 버림 피연산자(0xFFFF)와 같아져 쓸 수 없다.
    if (index >= UniformIndexMask) {
        overflow_ = true;
        index = 0;
    }

    if (index >= uniformCount_) {
        uniformCount_ = static_cast<uint16>(index + 1);
    }

    return static_cast<uint16>(PlumeVmConstantBit | UniformMarker | index);
}

void PlumeVmProgramBuilder::SetUniformCount(uint16 count) noexcept {
    if (count > uniformCount_) {
        uniformCount_ = count;
    }
}

uint16 PlumeVmProgramBuilder::AddDataSet(const PlumeVmDataSetLayout& layout) noexcept {
    const usize index = dataSets_.Size();
    failed_ |= !dataSets_.TryPushBack(layout);
    return static_cast<uint16>(index);
}

uint16 PlumeVmProgramBuilder::AddExternal(uint16 portSlot, StringView name, uint8 inputCount,
                                          uint8 outputCount, uint8 flags) noexcept {
    const usize index = externals_.Size();
    External entry{portSlot,
                   static_cast<uint32>(names_.Size()),
                   static_cast<uint16>(name.ByteCount()),
                   inputCount,
                   outputCount,
                   flags};
    overflow_ |= name.ByteCount() > 0xFFFF;
    for (usize byte = 0; byte < name.ByteCount(); ++byte) {
        failed_ |= !names_.TryPushBack(name.Data()[byte]);
    }

    failed_ |= !externals_.TryPushBack(entry);
    return static_cast<uint16>(index);
}

uint16 PlumeVmProgramBuilder::AddStatScope(StringView name) noexcept {
    const usize index = scopes_.Size();
    Scope entry{static_cast<uint32>(names_.Size()), static_cast<uint16>(name.ByteCount())};
    overflow_ |= name.ByteCount() > 0xFFFF;
    for (usize byte = 0; byte < name.ByteCount(); ++byte) {
        failed_ |= !names_.TryPushBack(name.Data()[byte]);
    }

    failed_ |= !scopes_.TryPushBack(entry);
    return static_cast<uint16>(index);
}

uint32 PlumeVmProgramBuilder::Emit(PlumeVmOp op, Span<const uint16> words) noexcept {
    const uint32 start = static_cast<uint32>(code_.Size());
    failed_ |= !code_.TryPushBack(static_cast<uint16>(op));
    // 꼴에서 피연산자 자리가 시작하는 word 번호다(앞쪽은 dataSet·component·외부 index 즉치값).
    const PlumeVmOpInfo& info = PlumeVmOpInfoOf(op);
    usize firstOperand = 0;
    switch (info.form) {
    case PlumeVmOpForm::Input:
    case PlumeVmOpForm::Output:
        firstOperand = 2;
        break;
    case PlumeVmOpForm::AcquireIndex:
    case PlumeVmOpForm::UpdateId:
    case PlumeVmOpForm::AcquireId:
    case PlumeVmOpForm::External:
        firstOperand = 1;
        break;
    case PlumeVmOpForm::EnterStat:
        firstOperand = words.Size();
        break;
    default:
        break;
    }

    for (usize index = 0; index < words.Size(); ++index) {
        if (index >= firstOperand && IsUniformMarker(words[index])) {
            failed_ |= !uniformFixups_.TryPushBack(static_cast<uint32>(code_.Size()));
        }

        failed_ |= !code_.TryPushBack(words[index]);
    }

    return start;
}

void PlumeVmProgramBuilder::EmitRaw(uint16 word) noexcept {
    failed_ |= !code_.TryPushBack(word);
}

void PlumeVmProgramBuilder::SetRegisterCount(uint16 count) noexcept {
    registerCount_ = count;
}

Result<void> PlumeVmProgramBuilder::Finish(Array<uint8>& out) const noexcept {
    if (failed_) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (overflow_ ||
        (uniformCount_ != 0 && literals_.Size() + uniformCount_ > PlumeVmMaxConstants)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Array<uint16> code(detail::PlumeVmAllocator());
    Array<detail::PlumeVmExternalPart> externals(detail::PlumeVmAllocator());
    Array<StringView> scopes(detail::PlumeVmAllocator());
    if (!code.TryAppend(code_.View()) || !externals.TryReserve(externals_.Size()) ||
        !scopes.TryReserve(scopes_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const uint32 position : uniformFixups_) {
        const uint16 index = static_cast<uint16>(code[position] & UniformIndexMask);
        code[position] = static_cast<uint16>(PlumeVmConstantBit | (literals_.Size() + index));
    }

    for (const External& entry : externals_) {
        static_cast<void>(externals.TryPushBack(
            {entry.portSlot, StringView(names_.Data() + entry.nameOffset, entry.nameBytes),
             entry.inputCount, entry.outputCount, entry.flags}));
    }

    for (const Scope& entry : scopes_) {
        static_cast<void>(
            scopes.TryPushBack(StringView(names_.Data() + entry.nameOffset, entry.nameBytes)));
    }

    detail::PlumeVmProgramParts parts;
    parts.registerCount = registerCount_;
    parts.uniformCount = uniformCount_;
    parts.literals = literals_.View();
    parts.dataSets = dataSets_.View();
    parts.externals = externals.View();
    parts.statScopes = scopes.View();
    parts.code = code.View();
    return detail::WritePlumeVmProgram(parts, out);
}

} // namespace rocks
