#include <PlumeVm/PlumeVmProgram.h>

#include "PlumeVmAllocator.h"
#include "PlumeVmFormat.h"

#include <Core/Encoding/ByteReader.h>

// 프로그램 읽기·검증기·쓰기다(Docs/Design/Plume/07-PlumeVm.ko.md 7.10·7.11절).

namespace rocks {

namespace {

// 검증 중 첫 거부를 담는다.
struct LoadFailure {
    PlumeVmLoadError error = PlumeVmLoadError::None;
    uint32 offset = 0;
    ErrorCode code = ErrorCode::None;
};

LoadFailure Reject(PlumeVmLoadError error, usize offset,
                   ErrorCode code = ErrorCode::CorruptData) noexcept {
    return {error, static_cast<uint32>(offset), code};
}

bool IsConstantOperand(uint16 word) noexcept {
    return (word & PlumeVmConstantBit) != 0;
}

// 명령 단위 검증 상태다(7.11절 규칙 4–7).
class CodeVerifier {
public:
    CodeVerifier(uint16 registerCount, uint32 constantCount,
                 Span<const PlumeVmDataSetLayout> dataSets, uint32 externalCount, uint32 scopeCount,
                 Array<uint8>& written, Array<uint8>& outputSeen) noexcept
        : registerCount_(registerCount), constantCount_(constantCount), dataSets_(dataSets),
          externalCount_(externalCount), scopeCount_(scopeCount), written_(written),
          outputSeen_(outputSeen) {
        for (uint32 index = 0; index < dataSets.Size(); ++index) {
            outputBase_[index] = outputTotal_;
            for (const uint16 count : dataSets[index].outputs) {
                outputTotal_ += count;
            }
        }
    }

    uint32 OutputSlotCount() const noexcept {
        return outputTotal_;
    }

    // 상수이거나 이미 쓴 register인지 본다.
    bool Read(uint16 word, usize at, LoadFailure& failure) noexcept {
        if (IsConstantOperand(word)) {
            if ((word & ~PlumeVmConstantBit) >= constantCount_) {
                failure = Reject(PlumeVmLoadError::BadOperand, at);
                return false;
            }

            return true;
        }

        if (word >= registerCount_) {
            failure = Reject(PlumeVmLoadError::BadOperand, at);
            return false;
        }

        if (written_[word] == 0) {
            failure = Reject(PlumeVmLoadError::ReadBeforeWrite, at);
            return false;
        }

        return true;
    }

    bool Write(uint16 word, usize at, LoadFailure& failure) noexcept {
        if (IsConstantOperand(word) || word >= registerCount_) {
            failure = Reject(PlumeVmLoadError::BadOperand, at);
            return false;
        }

        written_[word] = 1;
        return true;
    }

    bool DataSet(uint16 word, usize at, LoadFailure& failure) noexcept {
        if (word >= dataSets_.Size()) {
            failure = Reject(PlumeVmLoadError::BadOperand, at);
            return false;
        }

        return true;
    }

    bool Verify(Span<const uint16> code, Array<uint32>& instructions, LoadFailure& failure,
                uint32 (&masks)[5]) noexcept {
        usize position = 0;
        bool done = false;
        uint32 scopeDepth = 0;
        while (position < code.Size()) {
            if (done) {
                failure = Reject(PlumeVmLoadError::BadDone, position);
                return false;
            }

            const uint16 opWord = code[position];
            if (opWord >= PlumeVmOpCount) {
                failure = Reject(PlumeVmLoadError::BadOpcode, position);
                return false;
            }

            const PlumeVmOpInfo& info = PlumeVmOpInfoOf(static_cast<PlumeVmOp>(opWord));
            usize total = PlumeVmFixedWordCount(info);
            if (position + total > code.Size()) {
                failure = Reject(PlumeVmLoadError::BadOpcode, position);
                return false;
            }

            uint32 externalOperands = 0;
            if (info.form == PlumeVmOpForm::External) {
                const uint16 external = code[position + 1];
                if (external >= externalCount_) {
                    failure = Reject(PlumeVmLoadError::BadOperand, position + 1);
                    return false;
                }

                externalOperands = externalInputs_[external] + externalOutputs_[external];
                total += externalOperands;
                if (position + total > code.Size()) {
                    failure = Reject(PlumeVmLoadError::BadOpcode, position);
                    return false;
                }
            }

            if (!instructions.TryPushBack(static_cast<uint32>(position))) {
                failure = Reject(PlumeVmLoadError::None, position, ErrorCode::OutOfMemory);
                return false;
            }

            const uint16* words = code.Data() + position + 1;
            const usize at = position + 1;
            switch (info.form) {
            case PlumeVmOpForm::Compute:
                for (uint32 input = 0; input < info.inputCount; ++input) {
                    if (!Read(words[input], at + input, failure)) {
                        return false;
                    }
                }

                if (!Write(words[info.inputCount], at + info.inputCount, failure)) {
                    return false;
                }

                break;
            case PlumeVmOpForm::Input: {
                if (!DataSet(words[0], at, failure)) {
                    return false;
                }

                const uint32 kind = static_cast<uint32>(info.component);
                if (words[1] >= dataSets_[words[0]].inputs[kind]) {
                    failure = Reject(PlumeVmLoadError::BadOperand, at + 1);
                    return false;
                }

                if (!Write(words[2], at + 2, failure)) {
                    return false;
                }

                masks[info.noAdvance ? 4 : 3] |= 1u << words[0];
                break;
            }
            case PlumeVmOpForm::Output: {
                if (!DataSet(words[0], at, failure)) {
                    return false;
                }

                const uint32 kind = static_cast<uint32>(info.component);
                const PlumeVmDataSetLayout& layout = dataSets_[words[0]];
                if (words[1] >= layout.outputs[kind]) {
                    failure = Reject(PlumeVmLoadError::BadOperand, at + 1);
                    return false;
                }

                if (!Read(words[2], at + 2, failure)) {
                    return false;
                }

                if ((masks[0] >> words[0] & 1u) == 0) {
                    failure = Reject(PlumeVmLoadError::BadOutputOrder, position);
                    return false;
                }

                uint32 slot = outputBase_[words[0]] + words[1];
                for (uint32 before = 0; before < kind; ++before) {
                    slot += layout.outputs[before];
                }

                if (outputSeen_[slot] != 0) {
                    failure = Reject(PlumeVmLoadError::DuplicateOutput, position);
                    return false;
                }

                outputSeen_[slot] = 1;
                break;
            }
            case PlumeVmOpForm::AcquireIndex:
                if (!DataSet(words[0], at, failure) || !Read(words[1], at + 1, failure)) {
                    return false;
                }

                if ((masks[0] >> words[0] & 1u) != 0) {
                    failure = Reject(PlumeVmLoadError::BadOutputOrder, position);
                    return false;
                }

                masks[0] |= 1u << words[0];
                break;
            case PlumeVmOpForm::ExecIndex:
                if (!Write(words[0], at, failure)) {
                    return false;
                }

                break;
            case PlumeVmOpForm::External: {
                const uint16 external = words[0];
                const uint32 inputs = externalInputs_[external];
                for (uint32 operand = 0; operand < externalOperands; ++operand) {
                    const uint16 word = words[1 + operand];
                    const usize operandAt = at + 1 + operand;
                    if (operand < inputs) {
                        if (!Read(word, operandAt, failure)) {
                            return false;
                        }
                    } else if (word != PlumeVmDiscardOperand && !Write(word, operandAt, failure)) {
                        return false;
                    }
                }

                break;
            }
            case PlumeVmOpForm::UpdateId:
                if (!DataSet(words[0], at, failure) || !Read(words[1], at + 1, failure)) {
                    return false;
                }

                if ((masks[0] >> words[0] & 1u) == 0) {
                    failure = Reject(PlumeVmLoadError::BadOutputOrder, position);
                    return false;
                }

                // dataSet마다 한 번이다(두 번이면 같은 ID를 두 번 돌려준다).
                if ((masks[2] >> words[0] & 1u) != 0) {
                    failure = Reject(PlumeVmLoadError::DuplicateOutput, position);
                    return false;
                }

                masks[2] |= 1u << words[0];
                break;
            case PlumeVmOpForm::AcquireId:
                if (!DataSet(words[0], at, failure) || !Write(words[1], at + 1, failure) ||
                    !Write(words[2], at + 2, failure)) {
                    return false;
                }

                // dataSet마다 한 번이다(두 번이면 같은 free ID를 두 번 꺼낸다).
                if ((masks[1] >> words[0] & 1u) != 0) {
                    failure = Reject(PlumeVmLoadError::DuplicateOutput, position);
                    return false;
                }

                masks[1] |= 1u << words[0];
                break;
            case PlumeVmOpForm::EnterStat:
                if (words[0] >= scopeCount_) {
                    failure = Reject(PlumeVmLoadError::BadOperand, at);
                    return false;
                }

                if (scopeDepth >= PlumeVmMaxStatDepth) {
                    failure = Reject(PlumeVmLoadError::BadStatScope, position);
                    return false;
                }

                ++scopeDepth;
                break;
            case PlumeVmOpForm::ExitStat:
                if (scopeDepth == 0) {
                    failure = Reject(PlumeVmLoadError::BadStatScope, position);
                    return false;
                }

                --scopeDepth;
                break;
            case PlumeVmOpForm::Done:
                done = true;
                break;
            }

            position += total;
        }

        if (!done) {
            failure = Reject(PlumeVmLoadError::BadDone, code.Size());
            return false;
        }

        if (scopeDepth != 0) {
            failure = Reject(PlumeVmLoadError::BadStatScope, code.Size());
            return false;
        }

        return true;
    }

    void SetExternal(uint32 index, uint8 inputs, uint8 outputs) noexcept {
        externalInputs_[index] = inputs;
        externalOutputs_[index] = outputs;
    }

private:
    uint16 registerCount_;
    uint32 constantCount_;
    Span<const PlumeVmDataSetLayout> dataSets_;
    uint32 externalCount_;
    uint32 scopeCount_;
    Array<uint8>& written_;
    Array<uint8>& outputSeen_;
    uint32 outputBase_[PlumeVmMaxDataSets] = {};
    uint32 outputTotal_ = 0;
    uint8 externalInputs_[PlumeVmMaxExternals] = {};
    uint8 externalOutputs_[PlumeVmMaxExternals] = {};
};

// 이름 하나(u16 길이 + UTF-8 byte)를 names 끝에 붙인다. 비었거나 UTF-8이 아니면 false다.
bool ReadName(ByteReader& reader, Array<char>& names, uint32& offset, uint16& bytes,
              bool& outOfMemory) noexcept {
    bytes = reader.ReadU16LE();
    const Span<const uint8> raw = reader.Take(bytes);
    if (reader.Failed()) {
        return true; // 잘림은 호출자가 Failed()로 본다
    }

    const StringView name(reinterpret_cast<const char*>(raw.Data()), raw.Size());
    if (bytes == 0 || !name.IsValidUtf8()) {
        return false;
    }

    offset = static_cast<uint32>(names.Size());
    for (const uint8 byte : raw) {
        if (!names.TryPushBack(static_cast<char>(byte))) {
            outOfMemory = true;
            return true;
        }
    }

    return true;
}

} // namespace

const char* PlumeVmLoadErrorName(PlumeVmLoadError error) noexcept {
    switch (error) {
    case PlumeVmLoadError::None:
        return "None";
    case PlumeVmLoadError::Truncated:
        return "Truncated";
    case PlumeVmLoadError::TrailingBytes:
        return "TrailingBytes";
    case PlumeVmLoadError::BadMagic:
        return "BadMagic";
    case PlumeVmLoadError::UnsupportedFormatVersion:
        return "UnsupportedFormatVersion";
    case PlumeVmLoadError::OpTableVersionMismatch:
        return "OpTableVersionMismatch";
    case PlumeVmLoadError::BadFlags:
        return "BadFlags";
    case PlumeVmLoadError::LimitExceeded:
        return "LimitExceeded";
    case PlumeVmLoadError::BadOpcode:
        return "BadOpcode";
    case PlumeVmLoadError::BadDone:
        return "BadDone";
    case PlumeVmLoadError::BadOperand:
        return "BadOperand";
    case PlumeVmLoadError::ReadBeforeWrite:
        return "ReadBeforeWrite";
    case PlumeVmLoadError::BadOutputOrder:
        return "BadOutputOrder";
    case PlumeVmLoadError::DuplicateOutput:
        return "DuplicateOutput";
    case PlumeVmLoadError::BadStatScope:
        return "BadStatScope";
    case PlumeVmLoadError::BadExternal:
        return "BadExternal";
    }

    return "Unknown";
}

PlumeVmProgram::PlumeVmProgram() noexcept
    : literals_(detail::PlumeVmAllocator()), dataSets_(detail::PlumeVmAllocator()),
      externals_(detail::PlumeVmAllocator()), statScopes_(detail::PlumeVmAllocator()),
      names_(detail::PlumeVmAllocator()), code_(detail::PlumeVmAllocator()),
      instructions_(detail::PlumeVmAllocator()), outputWritten_(detail::PlumeVmAllocator()) {
}

void PlumeVmProgram::Clear() noexcept {
    registerCount_ = 0;
    uniformCount_ = 0;
    literals_.Reset();
    dataSets_.Reset();
    externals_.Reset();
    statScopes_.Reset();
    names_.Reset();
    code_.Reset();
    instructions_.Reset();
    outputWritten_.Reset();
    acquireIndexMask_ = 0;
    acquireIdMask_ = 0;
    updateIdMask_ = 0;
    inputRowsMask_ = 0;
    inputFirstRowMask_ = 0;
    requiresSerial_ = false;
    usesRandomCounter_ = false;
}

PlumeVmExternalDecl PlumeVmProgram::External(uint32 index) const noexcept {
    const ExternalEntry& entry = externals_[index];
    PlumeVmExternalDecl decl;
    decl.portSlot = entry.portSlot;
    decl.name = StringView(names_.Data() + entry.nameOffset, entry.nameBytes);
    decl.inputCount = entry.inputCount;
    decl.outputCount = entry.outputCount;
    decl.flags = entry.flags;
    return decl;
}

StringView PlumeVmProgram::StatScopeName(uint32 index) const noexcept {
    const ScopeEntry& entry = statScopes_[index];
    return StringView(names_.Data() + entry.nameOffset, entry.nameBytes);
}

bool PlumeVmProgram::WritesOutput(uint32 dataSet, PlumeVmComponentKind kind,
                                  uint32 component) const noexcept {
    // 검증기(CodeVerifier)와 같은 slot 배치다.
    uint32 slot = component;
    for (uint32 before = 0; before < dataSet; ++before) {
        const PlumeVmDataSetLayout& layout = dataSets_[before];
        slot += static_cast<uint32>(layout.outputs[0]) + layout.outputs[1] + layout.outputs[2];
    }

    const PlumeVmDataSetLayout& layout = dataSets_[dataSet];
    for (uint32 before = 0; before < static_cast<uint32>(kind); ++before) {
        slot += layout.outputs[before];
    }

    return outputWritten_[slot] != 0;
}

Result<void> PlumeVmProgram::Load(Span<const uint8> bytes, PlumeVmProgram& out,
                                  PlumeVmLoadRejection& rejection) noexcept {
    out.Clear();
    rejection = {};
    LoadFailure failure;
    auto fail = [&]() noexcept -> Result<void> {
        out.Clear();
        rejection.error = failure.error;
        rejection.offset = failure.offset;
        return Result<void>::Failure(failure.code);
    };

    ByteReader reader(bytes);
    const uint32 magic = reader.ReadU32LE();
    const uint32 formatVersion = reader.ReadU32LE();
    const uint32 opTableVersion = reader.ReadU32LE();
    const uint32 flags = reader.ReadU32LE();
    const uint16 registerCount = reader.ReadU16LE();
    const uint16 literalCount = reader.ReadU16LE();
    const uint16 uniformCount = reader.ReadU16LE();
    const uint16 dataSetCount = reader.ReadU16LE();
    const uint16 externalCount = reader.ReadU16LE();
    const uint16 scopeCount = reader.ReadU16LE();
    const uint32 codeWordCount = reader.ReadU32LE();
    if (bytes.Size() >= sizeof(uint32) && magic != PlumeVmMagic) {
        failure = Reject(PlumeVmLoadError::BadMagic, 0);
        return fail();
    }

    if (reader.Failed()) {
        failure = Reject(PlumeVmLoadError::Truncated, bytes.Size());
        return fail();
    }

    if (formatVersion != PlumeVmFormatVersion) {
        failure = Reject(PlumeVmLoadError::UnsupportedFormatVersion, 4, ErrorCode::Unsupported);
        return fail();
    }

    if (opTableVersion != PlumeVmOpTableVersion) {
        failure = Reject(PlumeVmLoadError::OpTableVersionMismatch, 8, ErrorCode::Unsupported);
        return fail();
    }

    if (flags != 0) {
        failure = Reject(PlumeVmLoadError::BadFlags, 12);
        return fail();
    }

    if (registerCount > PlumeVmMaxRegisters || dataSetCount > PlumeVmMaxDataSets ||
        externalCount > PlumeVmMaxExternals || scopeCount > PlumeVmMaxStatScopes ||
        codeWordCount > PlumeVmMaxCodeWords ||
        static_cast<uint32>(literalCount) + uniformCount > PlumeVmMaxConstants) {
        failure = Reject(PlumeVmLoadError::LimitExceeded, 16);
        return fail();
    }

    auto outOfMemory = [&]() noexcept -> Result<void> {
        failure = Reject(PlumeVmLoadError::None, reader.Position(), ErrorCode::OutOfMemory);
        return fail();
    };

    if (!out.literals_.TryReserve(literalCount) || !out.dataSets_.TryReserve(dataSetCount) ||
        !out.externals_.TryReserve(externalCount) || !out.statScopes_.TryReserve(scopeCount) ||
        !out.code_.TryReserve(codeWordCount)) {
        return outOfMemory();
    }

    for (uint32 index = 0; index < literalCount; ++index) {
        static_cast<void>(out.literals_.TryPushBack(reader.ReadU32LE()));
    }

    for (uint32 index = 0; index < dataSetCount; ++index) {
        PlumeVmDataSetLayout layout;
        for (uint16& count : layout.inputs) {
            count = reader.ReadU16LE();
        }

        for (uint16& count : layout.outputs) {
            count = reader.ReadU16LE();
        }

        static_cast<void>(out.dataSets_.TryPushBack(layout));
    }

    bool allocationFailed = false;
    for (uint32 index = 0; index < externalCount; ++index) {
        const usize start = reader.Position();
        ExternalEntry entry{};
        entry.portSlot = reader.ReadU16LE();
        const bool nameOk =
            ReadName(reader, out.names_, entry.nameOffset, entry.nameBytes, allocationFailed);
        entry.inputCount = reader.ReadU8();
        entry.outputCount = reader.ReadU8();
        entry.flags = reader.ReadU8();
        const uint8 reserved = reader.ReadU8();
        if (allocationFailed) {
            return outOfMemory();
        }

        if (reader.Failed()) {
            failure = Reject(PlumeVmLoadError::Truncated, bytes.Size());
            return fail();
        }

        if (!nameOk || reserved != 0 || (entry.flags & ~PlumeVmExternalKnownFlags) != 0) {
            failure = Reject(PlumeVmLoadError::BadExternal, start);
            return fail();
        }

        static_cast<void>(out.externals_.TryPushBack(entry));
    }

    for (uint32 index = 0; index < scopeCount; ++index) {
        const usize start = reader.Position();
        ScopeEntry entry{};
        const bool nameOk =
            ReadName(reader, out.names_, entry.nameOffset, entry.nameBytes, allocationFailed);
        if (allocationFailed) {
            return outOfMemory();
        }

        if (reader.Failed()) {
            failure = Reject(PlumeVmLoadError::Truncated, bytes.Size());
            return fail();
        }

        if (!nameOk) {
            failure = Reject(PlumeVmLoadError::BadStatScope, start);
            return fail();
        }

        static_cast<void>(out.statScopes_.TryPushBack(entry));
    }

    for (uint32 index = 0; index < codeWordCount; ++index) {
        static_cast<void>(out.code_.TryPushBack(reader.ReadU16LE()));
    }

    if (reader.Failed()) {
        failure = Reject(PlumeVmLoadError::Truncated, bytes.Size());
        return fail();
    }

    if (reader.Remaining() != 0) {
        failure = Reject(PlumeVmLoadError::TrailingBytes, reader.Position());
        return fail();
    }

    out.registerCount_ = registerCount;
    out.uniformCount_ = uniformCount;

    Array<uint8> written(detail::PlumeVmAllocator());
    CodeVerifier verifier(registerCount, static_cast<uint32>(literalCount) + uniformCount,
                          out.dataSets_.View(), externalCount, scopeCount, written,
                          out.outputWritten_);
    if (!written.TryResize(registerCount) ||
        !out.outputWritten_.TryResize(verifier.OutputSlotCount())) {
        return outOfMemory();
    }

    for (uint32 index = 0; index < externalCount; ++index) {
        const ExternalEntry& entry = out.externals_[index];
        verifier.SetExternal(index, entry.inputCount, entry.outputCount);
        out.requiresSerial_ |= (entry.flags & PlumeVmExternalRequiresSerial) != 0;
        out.usesRandomCounter_ |= (entry.flags & PlumeVmExternalUsesRandomCounter) != 0;
    }

    uint32 masks[5] = {};
    if (!verifier.Verify(out.code_.View(), out.instructions_, failure, masks)) {
        return fail();
    }

    out.acquireIndexMask_ = masks[0];
    out.acquireIdMask_ = masks[1];
    out.updateIdMask_ = masks[2];
    out.inputRowsMask_ = masks[3];
    out.inputFirstRowMask_ = masks[4];
    return Result<void>::Success();
}

Result<void> PlumeVmProgram::Save(Array<uint8>& out) const noexcept {
    Array<detail::PlumeVmExternalPart> externals(detail::PlumeVmAllocator());
    Array<StringView> scopes(detail::PlumeVmAllocator());
    if (!externals.TryReserve(externals_.Size()) || !scopes.TryReserve(statScopes_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < externals_.Size(); ++index) {
        const PlumeVmExternalDecl decl = External(index);
        static_cast<void>(externals.TryPushBack(
            {decl.portSlot, decl.name, decl.inputCount, decl.outputCount, decl.flags}));
    }

    for (uint32 index = 0; index < statScopes_.Size(); ++index) {
        static_cast<void>(scopes.TryPushBack(StatScopeName(index)));
    }

    detail::PlumeVmProgramParts parts;
    parts.registerCount = registerCount_;
    parts.uniformCount = uniformCount_;
    parts.literals = literals_.View();
    parts.dataSets = dataSets_.View();
    parts.externals = externals.View();
    parts.statScopes = scopes.View();
    parts.code = code_.View();
    return detail::WritePlumeVmProgram(parts, out);
}

} // namespace rocks
