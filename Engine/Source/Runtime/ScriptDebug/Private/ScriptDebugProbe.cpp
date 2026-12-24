#include <ScriptDebug/ScriptDebugProbe.h>

#include <Core/Containers/Array.h>
#include <Core/Encoding/Base64.h>
#include <SparksVm/BytecodeFile.h>

namespace rocks {

Result<void> ScriptDebugProbe::Read(StringView text, StringBuilderBase& reason) noexcept {
    Array<uint8> bytes(allocator_);
    if (auto sized = bytes.TryResize(text.ByteCount() / 4 * 3); !sized) {
        return sized;
    }

    const auto decoded = TryBase64Decode(text, Span<uint8>(bytes.Data(), bytes.Size()));
    if (!decoded) {
        reason.Append("The compiled expression is not Base64");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    sparks::BytecodeRejection rejection;
    auto read = sparks::ReadBytecodeFile(Span<const uint8>(bytes.Data(), decoded.Value()), code_,
                                         rejection);
    if (!read && read.Error() == ErrorCode::CorruptData) {
        reason.AppendFormat("The compiled expression was rejected ({})",
                            sparks::BytecodeLoadErrorName(rejection.error));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return read;
}

Result<void> ScriptDebugProbe::Link(sparks::VmDebugger& debugger, uint32 stack, uint32 frame,
                                    StringBuilderBase& reason) noexcept {
    const sparks::VmLinkedModule* const target = debugger.FrameModule(stack, frame);
    if (target != nullptr && target_ == target && revision_ == debugger.Revision()) {
        return Result<void>::Success();
    }

    target_ = nullptr;
    if (auto linked = debugger.LinkProbe(stack, frame, code_, link_, reason); !linked) {
        return linked;
    }

    target_ = target;
    revision_ = debugger.Revision();
    return Result<void>::Success();
}

Result<void> ScriptDebugProbe::Evaluate(sparks::VmDebugger& debugger, uint32 stack, uint32 frame,
                                        sparks::VmValueView& value,
                                        StringBuilderBase& reason) noexcept {
    if (auto linked = Link(debugger, stack, frame, reason); !linked) {
        return linked;
    }

    sparks::VmDebugResult result;
    if (auto evaluated = debugger.Evaluate(stack, frame, link_, result, reason); !evaluated) {
        return evaluated;
    }

    sparks::VmDebugLocal local;
    local.type = result.type;
    local.bank = result.bank;
    local.available = true;
    local.values = result.values;
    local.buffers = result.buffers;
    if (!sparks::VmViewLocal(code_, local, value)) {
        reason.Append("The value of the expression is too large to show");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace rocks
