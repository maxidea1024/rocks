#include "PlumeVmFormat.h"

#include <Core/Encoding/ByteWriter.h>
#include <Base/NumericLimits.h>

namespace rocks::detail {

namespace {

constexpr usize MaxU16 = NumericLimits<uint16>::Max();

bool FitsU16(usize value) noexcept {
    return value <= MaxU16;
}

void WriteName(ByteWriter& writer, StringView name) noexcept {
    writer.WriteU16LE(static_cast<uint16>(name.ByteCount()));
    for (usize index = 0; index < name.ByteCount(); ++index) {
        writer.WriteU8(static_cast<uint8>(name.Data()[index]));
    }
}

} // namespace

Result<void> WritePlumeVmProgram(const PlumeVmProgramParts& parts, Array<uint8>& out) noexcept {
    if (!FitsU16(parts.literals.Size()) || !FitsU16(parts.dataSets.Size()) ||
        !FitsU16(parts.externals.Size()) || !FitsU16(parts.statScopes.Size()) ||
        parts.code.Size() > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (const PlumeVmExternalPart& external : parts.externals) {
        if (!FitsU16(external.name.ByteCount())) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    for (const StringView& name : parts.statScopes) {
        if (!FitsU16(name.ByteCount())) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    ByteWriter writer(out);
    writer.WriteU32LE(PlumeVmMagic);
    writer.WriteU32LE(PlumeVmFormatVersion);
    writer.WriteU32LE(PlumeVmOpTableVersion);
    writer.WriteU32LE(0);
    writer.WriteU16LE(parts.registerCount);
    writer.WriteU16LE(static_cast<uint16>(parts.literals.Size()));
    writer.WriteU16LE(parts.uniformCount);
    writer.WriteU16LE(static_cast<uint16>(parts.dataSets.Size()));
    writer.WriteU16LE(static_cast<uint16>(parts.externals.Size()));
    writer.WriteU16LE(static_cast<uint16>(parts.statScopes.Size()));
    writer.WriteU32LE(static_cast<uint32>(parts.code.Size()));
    for (const uint32 literal : parts.literals) {
        writer.WriteU32LE(literal);
    }

    for (const PlumeVmDataSetLayout& layout : parts.dataSets) {
        for (const uint16 count : layout.inputs) {
            writer.WriteU16LE(count);
        }

        for (const uint16 count : layout.outputs) {
            writer.WriteU16LE(count);
        }
    }

    for (const PlumeVmExternalPart& external : parts.externals) {
        writer.WriteU16LE(external.portSlot);
        WriteName(writer, external.name);
        writer.WriteU8(external.inputCount);
        writer.WriteU8(external.outputCount);
        writer.WriteU8(external.flags);
        writer.WriteU8(0);
    }

    for (const StringView& name : parts.statScopes) {
        WriteName(writer, name);
    }

    for (const uint16 word : parts.code) {
        writer.WriteU16LE(word);
    }

    return writer.Status();
}

} // namespace rocks::detail
