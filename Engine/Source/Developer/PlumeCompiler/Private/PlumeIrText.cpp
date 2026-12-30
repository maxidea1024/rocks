#include <PlumeCompiler/PlumeIrText.h>

#include <Platform/Memory.h>

namespace rocks {

namespace {

StringView IrTextComponentName(PlumeVmComponentKind kind) noexcept {
    switch (kind) {
    case PlumeVmComponentKind::Float:
        return "float";
    case PlumeVmComponentKind::Int32:
        return "int32";
    case PlumeVmComponentKind::Half:
        return "half";
    }

    return "float";
}

Result<void> IrTextTypeList(Span<const PlumeIrType> types, StringBuilderBase& out) noexcept {
    if (auto open = out.TryAppendAscii('('); !open) {
        return open;
    }

    for (usize index = 0; index < types.Size(); ++index) {
        if (index != 0) {
            if (auto space = out.TryAppendAscii(' '); !space) {
                return space;
            }
        }

        if (auto name = out.TryAppend(PlumeIrTypeName(types[index])); !name) {
            return name;
        }
    }

    return out.TryAppendAscii(')');
}

Result<void> IrTextOperands(const PlumeIrScript& script, const PlumeIrInstruction& instruction,
                            StringBuilderBase& out) noexcept {
    for (PlumeIrValue operand : script.Operands(instruction)) {
        if (auto written = out.TryAppendFormat(" %{}", operand.index); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

constexpr uint32 IrTextFloatExponentMask = 0x7F800000u;
constexpr uint32 IrTextFloatMantissaMask = 0x007FFFFFu;
constexpr uint32 IrTextHexDigits32 = 8;
constexpr uint32 IrTextHexDigits8 = 2;
constexpr uint32 IrTextNibbleBits = 4;
constexpr uint32 IrTextNibbleMask = 0xFu;
constexpr uint8 IrTextFirstPrintable = 0x20;
constexpr uint8 IrTextDeleteByte = 0x7F;

char IrTextHexDigit(uint32 nibble) noexcept {
    return "0123456789ABCDEF"[nibble & IrTextNibbleMask];
}

// count개 16진 숫자(대문자, 앞 0 채움)다.
Result<void> IrTextHex(uint32 value, uint32 count, StringBuilderBase& out) noexcept {
    for (uint32 digit = count; digit-- > 0;) {
        if (auto written = out.TryAppendAscii(IrTextHexDigit(value >> (digit * IrTextNibbleBits)));
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

// 따옴표 안 이름이다. '"'·'\\'는 앞에 '\\', 제어 byte(0x00–0x1F·0x7F)는 \xHH로 써서 서로 다른
// 이름이 같은 글이 되지 않게 한다. 바꾸는 byte는 모두 ASCII라 UTF-8 sequence 안에 오지 않으므로
// 그 사이 구간은 통째로 붙인다(이름은 IR 조립기가 UTF-8로 검사했다).
Result<void> IrTextQuoted(StringView name, StringBuilderBase& out) noexcept {
    if (auto open = out.TryAppendAscii('"'); !open) {
        return open;
    }

    usize runStart = 0;
    for (usize index = 0; index < name.ByteCount(); ++index) {
        const char byte = name.Data()[index];
        const uint8 code = static_cast<uint8>(byte);
        const bool quoted = byte == '"' || byte == '\\';
        const bool control = code < IrTextFirstPrintable || code == IrTextDeleteByte;
        if (!quoted && !control) {
            continue;
        }

        if (auto run = out.TryAppend(StringView(name.Data() + runStart, index - runStart)); !run) {
            return run;
        }

        runStart = index + 1;
        if (auto escape = out.TryAppendAscii('\\'); !escape) {
            return escape;
        }

        if (quoted) {
            if (auto written = out.TryAppendAscii(byte); !written) {
                return written;
            }

            continue;
        }

        if (auto marker = out.TryAppendAscii('x'); !marker) {
            return marker;
        }

        if (auto hex = IrTextHex(code, IrTextHexDigits8, out); !hex) {
            return hex;
        }
    }

    if (auto run = out.TryAppend(StringView(name.Data() + runStart, name.ByteCount() - runStart));
        !run) {
        return run;
    }

    return out.TryAppendAscii('"');
}

Result<void> IrTextConstant(const PlumeIrInstruction& instruction,
                            StringBuilderBase& out) noexcept {
    switch (instruction.type) {
    case PlumeIrType::Float: {
        const uint32 bits = instruction.immediate;
        // NaN은 payload마다 다른 값이라 bit를 그대로 쓴다(nan 0x7FC00000).
        if ((bits & IrTextFloatExponentMask) == IrTextFloatExponentMask &&
            (bits & IrTextFloatMantissaMask) != 0) {
            if (auto head = out.TryAppend("nan 0x"); !head) {
                return head;
            }

            return IrTextHex(bits, IrTextHexDigits32, out);
        }

        return out.TryAppendFormat("{}", platform::BitCast<float>(bits));
    }
    case PlumeIrType::Int:
        return out.TryAppendFormat("{}", static_cast<int32>(instruction.immediate));
    case PlumeIrType::Bool:
        return out.TryAppend(instruction.immediate != 0 ? StringView("true") : StringView("false"));
    }

    return Result<void>::Success();
}

// 명령 한 줄의 본문(줄 끝 제외)이다.
Result<void> IrTextInstruction(const PlumeIrScript& script, uint32 index,
                               const PlumeIrInstruction& instruction,
                               StringBuilderBase& out) noexcept {
    const StringView type = PlumeIrTypeName(instruction.type);
    switch (instruction.kind) {
    case PlumeIrKind::Constant: {
        if (auto head = out.TryAppendFormat("%{} = {} const ", index, type); !head) {
            return head;
        }

        return IrTextConstant(instruction, out);
    }
    case PlumeIrKind::Uniform:
        return out.TryAppendFormat("%{} = {} uniform {}", index, type, instruction.immediate);
    case PlumeIrKind::Compute: {
        const StringView name = PlumeVmOpInfoOf(instruction.op).name;
        if (auto head = out.TryAppendFormat("%{} = {} {}", index, type, name); !head) {
            return head;
        }

        return IrTextOperands(script, instruction, out);
    }
    case PlumeIrKind::Input:
        return out.TryAppendFormat(
            "%{} = {} {} {} {} {}", index, type,
            instruction.noAdvance ? StringView("input.noadvance") : StringView("input"),
            instruction.dataSet, IrTextComponentName(instruction.componentKind),
            instruction.immediate);
    case PlumeIrKind::ExecIndex:
        return out.TryAppendFormat("%{} = int execindex", index);
    case PlumeIrKind::ExternalCall: {
        if (auto head = out.TryAppendFormat("%{} = call {}", index, instruction.immediate); !head) {
            return head;
        }

        return IrTextOperands(script, instruction, out);
    }
    case PlumeIrKind::AcquireId:
        return out.TryAppendFormat("%{} = acquireid {}", index, instruction.dataSet);
    case PlumeIrKind::Project:
        return out.TryAppendFormat("%{} = {} project %{} {}", index, type,
                                   script.Operands(instruction)[0].index, instruction.immediate);
    case PlumeIrKind::AcquireIndex:
        return out.TryAppendFormat("acquireindex {} %{}", instruction.dataSet,
                                   script.Operands(instruction)[0].index);
    case PlumeIrKind::Output:
        return out.TryAppendFormat("output {} {} {} %{}", instruction.dataSet,
                                   IrTextComponentName(instruction.componentKind),
                                   instruction.immediate, script.Operands(instruction)[0].index);
    case PlumeIrKind::UpdateId:
        return out.TryAppendFormat("updateid {} %{}", instruction.dataSet,
                                   script.Operands(instruction)[0].index);
    case PlumeIrKind::EnterStat:
        return out.TryAppendFormat("enter {}", instruction.immediate);
    case PlumeIrKind::ExitStat:
        return out.TryAppend("exit");
    }

    return Result<void>::Success();
}

Result<void> IrTextDeclarations(const PlumeIrScript& script, StringBuilderBase& out) noexcept {
    const Span<const PlumeVmDataSetLayout> dataSets = script.DataSets();
    for (usize index = 0; index < dataSets.Size(); ++index) {
        const PlumeVmDataSetLayout& layout = dataSets[index];
        if (auto line =
                out.TryAppendFormat("dataset {} in f{} i{} h{} out f{} i{} h{}\n", index,
                                    layout.inputs[0], layout.inputs[1], layout.inputs[2],
                                    layout.outputs[0], layout.outputs[1], layout.outputs[2]);
            !line) {
            return line;
        }
    }

    const Span<const PlumeIrType> uniforms = script.Uniforms();
    for (usize index = 0; index < uniforms.Size(); ++index) {
        if (auto line =
                out.TryAppendFormat("uniform {} {}\n", index, PlumeIrTypeName(uniforms[index]));
            !line) {
            return line;
        }
    }

    for (uint32 index = 0; index < script.ExternalCount(); ++index) {
        const PlumeIrExternal external = script.External(index);
        if (auto head = out.TryAppendFormat("external {} slot {} ", index, external.portSlot);
            !head) {
            return head;
        }

        if (auto name = IrTextQuoted(external.name, out); !name) {
            return name;
        }

        if (auto space = out.TryAppendAscii(' '); !space) {
            return space;
        }

        if (auto inputs = IrTextTypeList(external.inputs, out); !inputs) {
            return inputs;
        }

        if (auto arrow = out.TryAppend(" -> "); !arrow) {
            return arrow;
        }

        if (auto outputs = IrTextTypeList(external.outputs, out); !outputs) {
            return outputs;
        }

        if (auto tail = out.TryAppendFormat(" flags {}\n", external.flags); !tail) {
            return tail;
        }
    }

    for (uint32 index = 0; index < script.StatScopeCount(); ++index) {
        if (auto head = out.TryAppendFormat("scope {} ", index); !head) {
            return head;
        }

        if (auto name = IrTextQuoted(script.StatScope(index), out); !name) {
            return name;
        }

        if (auto end = out.TryAppendAscii('\n'); !end) {
            return end;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> WritePlumeIrText(const PlumeIrScript& script, StringBuilderBase& out) noexcept {
    if (auto declarations = IrTextDeclarations(script, out); !declarations) {
        return declarations;
    }

    const Span<const PlumeIrInstruction> instructions = script.Instructions();
    for (usize index = 0; index < instructions.Size(); ++index) {
        if (auto line =
                IrTextInstruction(script, static_cast<uint32>(index), instructions[index], out);
            !line) {
            return line;
        }

        if (auto end = out.TryAppendAscii('\n'); !end) {
            return end;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
