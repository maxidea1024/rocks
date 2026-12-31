#include <SparksVm/BytecodeFile.h>

#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <SparksVm/VmSession.h>

// `.sparkc` 쓰기·읽기와 verifier다(Docs/Design/SparksBytecode.ko.md 5절, LC4c).

namespace rocks::sparks {

namespace {

constexpr uint8 Magic[] = {'S', 'P', 'K', 'C'};
constexpr usize TagBytes = 4;
constexpr uint8 ConstantsTag[TagBytes] = {'K', 'C', 'O', 'N'};
constexpr uint8 ReferencesTag[TagBytes] = {'R', 'E', 'F', 'S'};
constexpr uint8 TypesTag[TagBytes] = {'T', 'Y', 'P', 'E'};
constexpr uint8 FunctionsTag[TagBytes] = {'F', 'U', 'N', 'C'};
constexpr uint8 ClassesTag[TagBytes] = {'C', 'L', 'A', 'S'};
constexpr uint8 DebugTag[TagBytes] = {'D', 'B', 'U', 'G'};

// 표 원소의 최소 byte 수다(개수를 믿기 전에 남은 byte와 비교한다 — 큰 할당 막기).
constexpr usize ScalarBytes = 8;
constexpr usize StringHeaderBytes = 4;
constexpr usize RefBytes = 13 + 64; // 종류·이름·보조·인자 + id·owner·getter·setter(형식 10)
// 형식 12: TYPE 항목 표지·ID, TYPE 필드 타입 표기·ID·attribute·대상 둘.
constexpr usize TypeBytes = 4 + 1 + 4 + 4 + 2 * BytecodeBankCount + 1 + 16 + 4;
constexpr usize TypeFieldBytes = 4 + 1 + 1 + 4;
constexpr usize TypeEntryFieldBytes = TypeFieldBytes + 4 + 16 + 4 + 16 + 16;
// 형식 21: 엔진 재정의·interface 구현 표의 범위, 23: 클래스 interface 표의 범위.
constexpr usize ClassBytes = 4 * 11 + 2 * BytecodeBankCount + 4 + 16 + 16 + 4 + 4 + 4 + 4 + 4;
// 형식 14: `@tick` 표지·phase·interval·priority, 18: 재진입 정책.
constexpr usize HookBytes = 1 + 4 + 1 + 1 + 8 + 4 + 1;
// 형식 28: 원소 이벤트 종류.
constexpr usize HandlerBytes = 4 + 4 + 4 + 1 + 1 + 4 + 4 + 4 + 1;
constexpr usize HandlerPathBytes = 4;
// 형식 15: FieldId, 16: 매개변수 이름.
constexpr usize EventBytes = 4 + 4 + 16 + 4;
// 형식 19: 클래스·필드·이름·도움말, 종류·범위 표지, Min·Max, 기본값.
constexpr usize CVarBytes = 4 * 4 + 1 + 1 + 8 + 8 + 8;
// 형식 20: owner·종류·표지, 필드, Min·Max.
constexpr usize EditRangeBytes = 1 + 1 + 1 + 4 + 8 + 8;
// 형식 21: 종류·채움 3 byte, owner, function, body, 22: 서술자, 23: 구현 이름.
constexpr usize ClassNativeBytes = 1 + 3 + 16 + 16 + 4 + 4 + 4;
// 형식 23: 클래스 interface 표의 TypeId.
constexpr usize ClassInterfaceBytes = 16;
// 형식 26: 클래스, 함수, FunctionId.
constexpr usize EditorButtonBytes = 4 + 4 + 16;
// 형식 27: owner·조건·표지·범위 종류, 필드, 그룹, Min·Max, 정밀도, 상한 둘.
constexpr usize NetFieldBytes = 4 + 4 + 4 + 8 + 8 + 8 + 4 + 4;
// 형식 29: 클래스·함수, 대상·표지, burst, 초당 횟수, 검증 함수·서명, null 금지 bit.
constexpr usize RpcBytes = 4 + 4 + 1 + 1 + 4 + 8 + 4 + 4 + BytecodeFrameSlots / 8;
constexpr usize ClassNativePadding = 3;
constexpr usize FunctionBytes =
    4 * 3 + 2 * 3 * BytecodeBankCount + 2 + BytecodeHashBytes + 4 * 4 + 2 * 2 + 4 * 2;
constexpr usize WordBytes = 4;
// 형식 v4 표지 u8, v5 타입·옛 이름, v6 형태.
constexpr usize ClassFieldBytes = TypeFieldBytes + 1 + 4 + 4 + 4 + 16 + 4 + 16 + 16;
constexpr usize SwitchBytes = 12;
constexpr usize CaseBytes = 12;
constexpr usize AwaitBytes = 12;
constexpr usize LiveRangeBytes = 5;

// 대상 TypeId를 실을 수 있는 필드(CLAS 필드·TYPE struct 멤버)인지다: 객체 필드(Ref 1 slot), enum
// 필드(Scalar 1·2 slot — ScriptRuntime 12절 EI2f8b, 무엇의 대상인지는 host가 레코드 종류로
// 본다), struct·컨테이너 필드(Buf 1 slot)와 Soft 필드(Scalar 3 slot, 표기 `Soft<…>?` — EI2f8a)다
// (형식 9).
bool CarriesTarget(const BytecodeModule& module, const BytecodeTypeField& field,
                   usize strings) noexcept {
    return (field.bank == static_cast<uint8>(BytecodeBank::Ref) && field.slots == 1) ||
           (field.bank == static_cast<uint8>(BytecodeBank::Scalar) &&
            (field.slots == 1 || field.slots == 2)) ||
           (field.bank == static_cast<uint8>(BytecodeBank::Buf) && field.slots == 1) ||
           (field.bank == static_cast<uint8>(BytecodeBank::Scalar) && field.slots == 3 &&
            field.type < strings && module.String(field.type).StartsWith("Soft<") &&
            module.String(field.type).EndsWith(">?"));
}

// 값 대상 TypeId를 실을 수 있는 필드인지다: Map 필드(Buf 1 slot, 표기 `Map<…>`·`NetMap<…>` — 형식
// 11).
bool CarriesValueTarget(const BytecodeModule& module, const BytecodeTypeField& field,
                        usize strings) noexcept {
    return field.bank == static_cast<uint8>(BytecodeBank::Buf) && field.slots == 1 &&
           field.type < strings &&
           (module.String(field.type).StartsWith("Map<") ||
            module.String(field.type).StartsWith("NetMap<"));
}
constexpr usize LocationBytes = 8;
constexpr usize StatementBytes = 12;
constexpr usize LocalBytes = 4 * 5 + 2 + 1 + 1 + 1;

// profile 값의 상한(0 core, 1 full)이다.
constexpr uint8 MaxProfile = 1;

// 표시 종류의 마지막 값(Mat4)이다.
constexpr uint32 MaxDisplayKind = static_cast<uint32>(DisplayKind::Mat4);
// 컨테이너 표지의 slot 수 상한(값 하나의 slot 상한 18)이다.
constexpr uint32 MaxMarkerSlots = 18;
// 동기 호출 결과가 반환 값을 담는 칸 수는 반환 slot 상한과 같다(VmSession::CallSync).
static_assert(VmSyncMaxReturnSlots == MaxMarkerSlots);

bool Fits(usize count, usize elementBytes, usize remaining) noexcept {
    return elementBytes == 0 || count <= remaining / elementBytes;
}

void WriteSection(ByteWriter& writer, const uint8 (&tag)[TagBytes], auto&& body) noexcept {
    writer.WriteBytes(Span<const uint8>(tag, TagBytes));
    const usize lengthAt = writer.Size();
    writer.WriteU32LE(0);
    const usize start = writer.Size();
    body();
    const usize length = writer.Size() - start;
    writer.PatchLittleEndian<uint32>(lengthAt, static_cast<uint32>(length));
}

bool IsTerminatorOpcode(Opcode op) noexcept {
    return op == Opcode::Jmp || op == Opcode::Ret || op == Opcode::RetErrS ||
           op == Opcode::RetErrB || op == Opcode::EndExecS || op == Opcode::EndExecB ||
           op == Opcode::Fault;
}

// `@edit` 범위 필드의 타입 표기를 숫자 종류와 비트 폭으로 읽는다(형식 20 — 32.107절 f3b-D1,
// `int`·`float`는 64비트). 숫자 타입이 아니면 false다.
bool EditRangeFieldShape(StringView type, BytecodeEditNumberKind& kind, uint32& bits) noexcept {
    struct Entry {
        StringView name;
        BytecodeEditNumberKind kind;
        uint32 bits;
    };
    constexpr Entry Shapes[] = {{"int8", BytecodeEditNumberKind::Int, 8},
                                {"int16", BytecodeEditNumberKind::Int, 16},
                                {"int32", BytecodeEditNumberKind::Int, 32},
                                {"int64", BytecodeEditNumberKind::Int, 64},
                                {"int", BytecodeEditNumberKind::Int, 64},
                                {"uint8", BytecodeEditNumberKind::UInt, 8},
                                {"uint16", BytecodeEditNumberKind::UInt, 16},
                                {"uint32", BytecodeEditNumberKind::UInt, 32},
                                {"uint64", BytecodeEditNumberKind::UInt, 64},
                                {"float32", BytecodeEditNumberKind::Float, 32},
                                {"float64", BytecodeEditNumberKind::Float, 64},
                                {"float", BytecodeEditNumberKind::Float, 64}};
    for (const Entry& shape : Shapes) {
        if (shape.name == type) {
            kind = shape.kind;
            bits = shape.bits;
            return true;
        }
    }

    return false;
}

// `@edit` 범위 값 하나(raw bit)가 비트 폭 bits의 kind 필드에 드는지다(실수는 유한, float32는
// Float32RoundingLimit 미만의 크기).
bool EditRangeValueFits(BytecodeEditNumberKind kind, uint32 bits, uint64 raw) noexcept {
    switch (kind) {
    case BytecodeEditNumberKind::Int: {
        if (bits >= 64) {
            return true;
        }

        const int64 value = static_cast<int64>(raw);
        const int64 limit = int64(1) << (bits - 1);
        return value >= -limit && value < limit;
    }
    case BytecodeEditNumberKind::UInt:
        return bits >= 64 || raw < (uint64(1) << bits);
    default: {
        const double value = platform::BitCast<double>(raw);
        return math::IsFinite(value) &&
               (bits >= 64 || (value < Float32RoundingLimit && value > -Float32RoundingLimit));
    }
    }
}

// ASCII 식별자인지다(`@net` 그룹 이름 — 엔진 등록의 규칙).
bool IsAsciiIdentifier(StringView text) noexcept {
    for (usize at = 0; at < text.ByteCount(); ++at) {
        const char byte = text.Data()[at];
        const bool letter =
            (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') || byte == '_';
        if (!letter && (at == 0 || byte < '0' || byte > '9')) {
            return false;
        }
    }

    return !text.IsEmpty();
}

} // namespace

const char* BytecodeLoadErrorName(BytecodeLoadError error) noexcept {
    switch (error) {
    case BytecodeLoadError::None:
        return "none";
    case BytecodeLoadError::Truncated:
        return "truncated";
    case BytecodeLoadError::BadMagic:
        return "bad-magic";
    case BytecodeLoadError::UnsupportedVersion:
        return "unsupported-version";
    case BytecodeLoadError::BadSection:
        return "bad-section";
    case BytecodeLoadError::BadTable:
        return "bad-table";
    case BytecodeLoadError::BadFunction:
        return "bad-function";
    case BytecodeLoadError::BadOpcode:
        return "bad-opcode";
    case BytecodeLoadError::BadRegister:
        return "bad-register";
    case BytecodeLoadError::BadConstant:
        return "bad-constant";
    case BytecodeLoadError::BadReference:
        return "bad-reference";
    case BytecodeLoadError::BadBranch:
        return "bad-branch";
    case BytecodeLoadError::BadOperand:
        return "bad-operand";
    case BytecodeLoadError::BadEnd:
        return "bad-end";
    }

    return "?";
}

// ---- 쓰기 ----

Result<void> WriteBytecodeFile(const BytecodeModule& module, Array<uint8>& out) noexcept {
    if (module.words.Size() > NumericLimits<uint32>::Max() ||
        module.stringBytes.Size() > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    ByteWriter writer(out);
    writer.WriteBytes(Span<const uint8>(Magic, sizeof(Magic)));
    writer.WriteU32LE(BytecodeFormatVersion);
    writer.WriteU32LE(module.compiler);
    writer.WriteU32LE(module.path);
    writer.WriteBytes(Span<const uint8>(module.contentHash, BytecodeHashBytes));
    writer.WriteBytes(Span<const uint8>(module.interfaceHash, BytecodeHashBytes));
    writer.WriteU8(module.profile);
    WriteSection(writer, ConstantsTag, [&]() noexcept {
        writer.WriteU32LE(static_cast<uint32>(module.scalars.Size()));
        for (const uint64 value : module.scalars) {
            writer.WriteU64LE(value);
        }

        writer.WriteU32LE(static_cast<uint32>(module.stringOffsets.Size()));
        for (usize index = 0; index < module.stringOffsets.Size(); ++index) {
            const StringView text = module.String(static_cast<uint32>(index));
            writer.WriteU32LE(static_cast<uint32>(text.ByteCount()));
            writer.WriteBytes(
                Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
        }
    });
    WriteSection(writer, ReferencesTag, [&]() noexcept {
        writer.WriteU32LE(static_cast<uint32>(module.refs.Size()));
        for (const BytecodeRef& ref : module.refs) {
            writer.WriteU8(static_cast<uint8>(ref.kind));
            writer.WriteU32LE(ref.name);
            writer.WriteU32LE(ref.detail);
            writer.WriteU32LE(ref.arguments);
            writer.WriteU64LE(ref.id.high);
            writer.WriteU64LE(ref.id.low);
            writer.WriteU64LE(ref.owner.high);
            writer.WriteU64LE(ref.owner.low);
            writer.WriteU64LE(ref.getter.high);
            writer.WriteU64LE(ref.getter.low);
            writer.WriteU64LE(ref.setter.high);
            writer.WriteU64LE(ref.setter.low);
        }
    });
    WriteSection(writer, TypesTag, [&]() noexcept {
        writer.WriteU32LE(static_cast<uint32>(module.types.Size()));
        for (const BytecodeType& type : module.types) {
            writer.WriteU32LE(type.name);
            writer.WriteU8(static_cast<uint8>(type.kind));
            writer.WriteU32LE(type.firstField);
            writer.WriteU32LE(type.fieldCount);
            for (const uint16 slots : type.slots) {
                writer.WriteU16LE(slots);
            }

            writer.WriteU8(type.flags);
            writer.WriteU64LE(type.id.high);
            writer.WriteU64LE(type.id.low);
            writer.WriteU32LE(type.defaultFunction);
        }

        writer.WriteU32LE(static_cast<uint32>(module.typeFields.Size()));
        for (const BytecodeTypeField& field : module.typeFields) {
            writer.WriteU32LE(field.name);
            writer.WriteU8(field.bank);
            writer.WriteU8(field.slots);
            writer.WriteU32LE(field.offset);
            writer.WriteU32LE(field.type);
            writer.WriteU64LE(field.id.high);
            writer.WriteU64LE(field.id.low);
            writer.WriteU32LE(field.attributes);
            writer.WriteU64LE(field.targetId.high);
            writer.WriteU64LE(field.targetId.low);
            writer.WriteU64LE(field.valueTargetId.high);
            writer.WriteU64LE(field.valueTargetId.low);
        }
    });
    WriteSection(writer, ClassesTag, [&]() noexcept {
        writer.WriteU32LE(static_cast<uint32>(module.classes.Size()));
        for (const BytecodeClass& entry : module.classes) {
            const uint32 words[] = {entry.name,       entry.baseClass,    entry.baseName,
                                    entry.firstField, entry.fieldCount,   entry.firstHook,
                                    entry.hookCount,  entry.firstHandler, entry.handlerCount,
                                    entry.firstEvent, entry.eventCount};
            for (const uint32 word : words) {
                writer.WriteU32LE(word);
            }

            for (const uint16 slots : entry.slots) {
                writer.WriteU16LE(slots);
            }

            writer.WriteU32LE(entry.initializer);
            writer.WriteU64LE(entry.id.high);
            writer.WriteU64LE(entry.id.low);
            writer.WriteU64LE(entry.baseId.high);
            writer.WriteU64LE(entry.baseId.low);
            writer.WriteU32LE(entry.flags);
            writer.WriteU32LE(entry.firstNative);
            writer.WriteU32LE(entry.nativeCount);
            writer.WriteU32LE(entry.firstInterface);
            writer.WriteU32LE(entry.interfaceCount);
        }

        writer.WriteU32LE(static_cast<uint32>(module.classFields.Size()));
        for (const BytecodeTypeField& field : module.classFields) {
            writer.WriteU32LE(field.name);
            writer.WriteU8(field.bank);
            writer.WriteU8(field.slots);
            writer.WriteU32LE(field.offset);
            writer.WriteU8(field.flags);
            writer.WriteU32LE(field.type);
            writer.WriteU32LE(field.formerName);
            writer.WriteU32LE(field.shape);
            writer.WriteU64LE(field.id.high);
            writer.WriteU64LE(field.id.low);
            writer.WriteU32LE(field.attributes);
            writer.WriteU64LE(field.targetId.high);
            writer.WriteU64LE(field.targetId.low);
            writer.WriteU64LE(field.valueTargetId.high);
            writer.WriteU64LE(field.valueTargetId.low);
        }

        writer.WriteU32LE(static_cast<uint32>(module.hooks.Size()));
        for (const BytecodeHook& hook : module.hooks) {
            writer.WriteU8(static_cast<uint8>(hook.kind));
            writer.WriteU32LE(hook.function);
            writer.WriteU8(hook.tickFlags);
            writer.WriteU8(static_cast<uint8>(hook.tickPhase));
            writer.WriteF64LE(hook.tickInterval);
            writer.WriteU32LE(static_cast<uint32>(hook.tickPriority));
            writer.WriteU8(static_cast<uint8>(hook.reentry));
        }

        writer.WriteU32LE(static_cast<uint32>(module.handlers.Size()));
        for (const BytecodeHandler& handler : module.handlers) {
            writer.WriteU32LE(handler.path);
            writer.WriteU32LE(handler.event);
            writer.WriteU32LE(handler.function);
            writer.WriteU8(static_cast<uint8>(handler.reentry));
            writer.WriteU8(handler.awaits);
            writer.WriteU32LE(handler.firstPath);
            writer.WriteU32LE(handler.pathCount);
            writer.WriteU32LE(handler.eventRef);
            writer.WriteU8(static_cast<uint8>(handler.element));
        }

        writer.WriteU32LE(static_cast<uint32>(module.handlerPaths.Size()));
        for (const uint32 ref : module.handlerPaths) {
            writer.WriteU32LE(ref);
        }

        writer.WriteU32LE(static_cast<uint32>(module.events.Size()));
        for (const BytecodeEvent& event : module.events) {
            writer.WriteU32LE(event.name);
            writer.WriteU32LE(event.arguments);
            writer.WriteU64LE(event.id.high);
            writer.WriteU64LE(event.id.low);
            writer.WriteU32LE(event.parameters);
        }

        writer.WriteU32LE(static_cast<uint32>(module.cvars.Size()));
        for (const BytecodeCVar& cvar : module.cvars) {
            writer.WriteU32LE(cvar.classIndex);
            writer.WriteU32LE(cvar.field);
            writer.WriteU32LE(cvar.name);
            writer.WriteU32LE(cvar.help);
            writer.WriteU8(static_cast<uint8>(cvar.kind));
            writer.WriteU8(cvar.rangeFlags);
            writer.WriteF64LE(cvar.min);
            writer.WriteF64LE(cvar.max);
            writer.WriteU64LE(cvar.defaultValue);
        }

        writer.WriteU32LE(static_cast<uint32>(module.editRanges.Size()));
        for (const BytecodeEditRange& range : module.editRanges) {
            writer.WriteU8(static_cast<uint8>(range.owner));
            writer.WriteU8(static_cast<uint8>(range.kind));
            writer.WriteU8(range.flags);
            writer.WriteU32LE(range.field);
            writer.WriteU64LE(range.min);
            writer.WriteU64LE(range.max);
        }

        writer.WriteU32LE(static_cast<uint32>(module.classNatives.Size()));
        for (const BytecodeClassNative& native : module.classNatives) {
            writer.WriteU8(static_cast<uint8>(native.kind));
            for (usize pad = 0; pad < ClassNativePadding; ++pad) {
                writer.WriteU8(0);
            }

            writer.WriteU64LE(native.owner.high);
            writer.WriteU64LE(native.owner.low);
            writer.WriteU64LE(native.function.high);
            writer.WriteU64LE(native.function.low);
            writer.WriteU32LE(native.body);
            writer.WriteU32LE(native.descriptor);
            writer.WriteU32LE(native.member);
        }

        writer.WriteU32LE(static_cast<uint32>(module.classInterfaces.Size()));
        for (const BytecodeStableId& id : module.classInterfaces) {
            writer.WriteU64LE(id.high);
            writer.WriteU64LE(id.low);
        }

        writer.WriteU32LE(static_cast<uint32>(module.editorButtons.Size()));
        for (const BytecodeEditorButton& button : module.editorButtons) {
            writer.WriteU32LE(button.classIndex);
            writer.WriteU32LE(button.function);
            writer.WriteU64LE(button.id.high);
            writer.WriteU64LE(button.id.low);
        }

        writer.WriteU32LE(static_cast<uint32>(module.netFields.Size()));
        for (const BytecodeNetField& net : module.netFields) {
            writer.WriteU8(static_cast<uint8>(net.owner));
            writer.WriteU8(static_cast<uint8>(net.condition));
            writer.WriteU8(net.flags);
            writer.WriteU8(static_cast<uint8>(net.rangeKind));
            writer.WriteU32LE(net.field);
            writer.WriteU32LE(net.group);
            writer.WriteU64LE(net.min);
            writer.WriteU64LE(net.max);
            writer.WriteF64LE(net.precision);
            writer.WriteU32LE(net.maxCount);
            writer.WriteU32LE(net.maxElementBytes);
        }

        writer.WriteU32LE(static_cast<uint32>(module.rpcs.Size()));
        for (const BytecodeRpc& rpc : module.rpcs) {
            writer.WriteU32LE(rpc.classIndex);
            writer.WriteU32LE(rpc.function);
            writer.WriteU8(static_cast<uint8>(rpc.target));
            writer.WriteU8(rpc.flags);
            writer.WriteU32LE(rpc.burst);
            writer.WriteF64LE(rpc.rateLimit);
            writer.WriteU32LE(rpc.validator);
            writer.WriteU32LE(rpc.signature);
            for (const uint64 bits : rpc.requiredRefs) {
                writer.WriteU64LE(bits);
            }
        }
    });
    WriteSection(writer, FunctionsTag, [&]() noexcept {
        writer.WriteU32LE(static_cast<uint32>(module.functions.Size()));
        for (const BytecodeFunction& function : module.functions) {
            writer.WriteU32LE(function.name);
            writer.WriteU32LE(function.firstWord);
            writer.WriteU32LE(function.wordCount);
            for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
                writer.WriteU16LE(function.registers[bank]);
                writer.WriteU16LE(function.frame[bank]);
                writer.WriteU16LE(function.parameters[bank]);
            }

            writer.WriteU8(function.returnBank);
            writer.WriteU8(function.returnSlots);
            writer.WriteBytes(Span<const uint8>(function.bodyHash, BytecodeHashBytes));

            writer.WriteU32LE(function.firstSwitch);
            writer.WriteU32LE(function.switchCount);
            writer.WriteU32LE(function.firstAwait);
            writer.WriteU32LE(function.awaitCount);
            writer.WriteU16LE(function.heldFirst);
            writer.WriteU16LE(function.heldCount);
            writer.WriteU32LE(function.firstLine);
            writer.WriteU32LE(function.lastLine);
        }

        writer.WriteU32LE(static_cast<uint32>(module.words.Size()));
        for (const uint32 word : module.words) {
            writer.WriteU32LE(word);
        }

        writer.WriteU32LE(static_cast<uint32>(module.switches.Size()));
        for (const BytecodeSwitchTable& table : module.switches) {
            writer.WriteU32LE(table.firstCase);
            writer.WriteU32LE(table.caseCount);
            writer.WriteU32LE(table.defaultTarget);
        }

        writer.WriteU32LE(static_cast<uint32>(module.cases.Size()));
        for (const BytecodeSwitchCase& entry : module.cases) {
            writer.WriteU64LE(static_cast<uint64>(entry.value));
            writer.WriteU32LE(entry.target);
        }

        writer.WriteU32LE(static_cast<uint32>(module.awaits.Size()));
        for (const BytecodeAwaitPoint& point : module.awaits) {
            writer.WriteU32LE(point.address);
            writer.WriteU32LE(point.firstLive);
            writer.WriteU32LE(point.liveCount);
        }

        writer.WriteU32LE(static_cast<uint32>(module.liveRanges.Size()));
        for (const BytecodeLiveRange& range : module.liveRanges) {
            writer.WriteU8(static_cast<uint8>(range.bank));
            writer.WriteU16LE(range.first);
            writer.WriteU16LE(range.count);
        }
    });
    WriteSection(writer, DebugTag, [&]() noexcept {
        writer.WriteU32LE(static_cast<uint32>(module.locations.Size()));
        for (const BytecodeLocation& at : module.locations) {
            writer.WriteU32LE(at.line);
            writer.WriteU32LE(at.column);
        }

        writer.WriteU32LE(static_cast<uint32>(module.statements.Size()));
        for (const BytecodeStatement& statement : module.statements) {
            writer.WriteU32LE(statement.word);
            writer.WriteU32LE(statement.line);
            writer.WriteU32LE(statement.column);
        }

        writer.WriteU32LE(static_cast<uint32>(module.locals.Size()));
        for (const BytecodeLocal& local : module.locals) {
            writer.WriteU32LE(local.function);
            writer.WriteU32LE(local.name);
            writer.WriteU32LE(local.type);
            writer.WriteU32LE(local.firstAddress);
            writer.WriteU32LE(local.endAddress);
            writer.WriteU16LE(local.first);
            writer.WriteU8(local.slots);
            writer.WriteU8(static_cast<uint8>(local.bank));
            writer.WriteU8(local.flags);
        }
    });
    return writer.Status();
}

// ---- 읽기 ----

namespace {

class FileReader final {
public:
    FileReader(Span<const uint8> bytes, BytecodeModule& out, BytecodeRejection& rejection) noexcept
        : reader_(bytes), out_(out), rejection_(rejection) {
    }

    Result<void> Read() noexcept {
        const Span<const uint8> magic = reader_.Take(sizeof(Magic));
        if (reader_.Failed()) {
            return Reject(BytecodeLoadError::Truncated);
        }

        for (usize index = 0; index < sizeof(Magic); ++index) {
            if (magic[index] != Magic[index]) {
                return Reject(BytecodeLoadError::BadMagic);
            }
        }

        const uint32 version = reader_.ReadU32LE();
        if (reader_.Failed()) {
            return Reject(BytecodeLoadError::Truncated);
        }

        if (version != BytecodeFormatVersion) {
            return Reject(BytecodeLoadError::UnsupportedVersion);
        }

        out_.compiler = reader_.ReadU32LE();
        out_.path = reader_.ReadU32LE();
        static_cast<void>(reader_.ReadInto(Span<uint8>(out_.contentHash, BytecodeHashBytes)));
        static_cast<void>(reader_.ReadInto(Span<uint8>(out_.interfaceHash, BytecodeHashBytes)));
        out_.profile = reader_.ReadU8();
        if (reader_.Failed()) {
            return Reject(BytecodeLoadError::Truncated);
        }

        if (out_.profile > MaxProfile) {
            return Reject(BytecodeLoadError::BadTable);
        }

        if (auto read = Section(ConstantsTag, &FileReader::Constants); !read) {
            return read;
        }

        if (auto read = Section(ReferencesTag, &FileReader::References); !read) {
            return read;
        }

        if (auto read = Section(TypesTag, &FileReader::Types); !read) {
            return read;
        }

        if (auto read = Section(ClassesTag, &FileReader::Classes); !read) {
            return read;
        }

        if (auto read = Section(FunctionsTag, &FileReader::Functions); !read) {
            return read;
        }

        if (auto read = Section(DebugTag, &FileReader::Debug); !read) {
            return read;
        }

        if (reader_.Remaining() != 0) {
            return Reject(BytecodeLoadError::BadSection);
        }

        rejection_ = VerifyBytecode(out_);
        // 도구가 쓴 파일의 형식·verifier 거부는 읽은 byte의 손상이다(CorruptData — AssetSystem 19장
        // 규칙).
        return rejection_.error == BytecodeLoadError::None
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::CorruptData);
    }

private:
    Result<void> Reject(BytecodeLoadError error) noexcept {
        rejection_ = BytecodeRejection{error, NoBytecodeIndex, NoBytecodeIndex};
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Result<void> Section(const uint8 (&tag)[TagBytes],
                         Result<void> (FileReader::*body)(ByteReader&) noexcept) noexcept {
        const Span<const uint8> actual = reader_.Take(TagBytes);
        const uint32 length = reader_.ReadU32LE();
        if (reader_.Failed()) {
            return Reject(BytecodeLoadError::Truncated);
        }

        for (usize index = 0; index < TagBytes; ++index) {
            if (actual[index] != tag[index]) {
                return Reject(BytecodeLoadError::BadSection);
            }
        }

        if (length > reader_.Remaining()) {
            return Reject(BytecodeLoadError::Truncated);
        }

        ByteReader section = reader_.Sub(length);
        if (auto read = (this->*body)(section); !read) {
            return read;
        }

        if (section.Failed() || section.Remaining() != 0) {
            return Reject(BytecodeLoadError::BadSection);
        }

        return Result<void>::Success();
    }

    // 개수를 읽고 남은 byte가 그만큼 있는지 본다(없으면 잘린 구역).
    bool Count(ByteReader& reader, usize elementBytes, uint32& count) noexcept {
        count = reader.ReadU32LE();
        return !reader.Failed() && Fits(count, elementBytes, reader.Remaining());
    }

    template <typename T>
    bool Resize(Array<T>& array, usize count) noexcept {
        if (auto resized = array.TryResize(count); !resized) {
            error_ = resized.Error();
            return false;
        }

        return true;
    }

    Result<void> Failure() noexcept {
        return error_ != ErrorCode::None ? Result<void>::Failure(error_)
                                         : Reject(BytecodeLoadError::BadSection);
    }

    Result<void> Constants(ByteReader& reader) noexcept {
        uint32 count = 0;
        if (!Count(reader, ScalarBytes, count) || !Resize(out_.scalars, count)) {
            return Failure();
        }

        for (uint64& value : out_.scalars) {
            value = reader.ReadU64LE();
        }

        if (!Count(reader, StringHeaderBytes, count) || !Resize(out_.stringOffsets, count) ||
            !Resize(out_.stringLengths, count)) {
            return Failure();
        }

        for (uint32 index = 0; index < count; ++index) {
            const uint32 length = reader.ReadU32LE();
            const Span<const uint8> bytes = reader.Take(length);
            if (reader.Failed()) {
                return Reject(BytecodeLoadError::BadSection); // 구역 안의 불일치
            }

            out_.stringOffsets[index] = static_cast<uint32>(out_.stringBytes.Size());
            out_.stringLengths[index] = length;
            if (auto appended = out_.stringBytes.TryAppend(
                    Span<const char>(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
                !appended) {
                return appended;
            }
        }

        return Result<void>::Success();
    }

    Result<void> References(ByteReader& reader) noexcept {
        uint32 count = 0;
        if (!Count(reader, RefBytes, count) || !Resize(out_.refs, count)) {
            return Failure();
        }

        for (BytecodeRef& ref : out_.refs) {
            const uint8 kind = reader.ReadU8();
            if (kind > static_cast<uint8>(BytecodeRefKind::NativeBaseFunction)) {
                return Reject(BytecodeLoadError::BadTable);
            }

            ref.kind = static_cast<BytecodeRefKind>(kind);
            ref.name = reader.ReadU32LE();
            ref.detail = reader.ReadU32LE();
            ref.arguments = reader.ReadU32LE();
            ref.id.high = reader.ReadU64LE();
            ref.id.low = reader.ReadU64LE();
            ref.owner.high = reader.ReadU64LE();
            ref.owner.low = reader.ReadU64LE();
            ref.getter.high = reader.ReadU64LE();
            ref.getter.low = reader.ReadU64LE();
            ref.setter.high = reader.ReadU64LE();
            ref.setter.low = reader.ReadU64LE();
        }

        return Result<void>::Success();
    }

    Result<void> Types(ByteReader& reader) noexcept {
        uint32 count = 0;
        if (!Count(reader, TypeBytes, count) || !Resize(out_.types, count)) {
            return Failure();
        }

        for (BytecodeType& type : out_.types) {
            type.name = reader.ReadU32LE();
            const uint8 kind = reader.ReadU8();
            if (kind > static_cast<uint8>(BytecodeTypeKind::Enum)) {
                return Reject(BytecodeLoadError::BadTable);
            }

            type.kind = static_cast<BytecodeTypeKind>(kind);
            type.firstField = reader.ReadU32LE();
            type.fieldCount = reader.ReadU32LE();
            for (uint16& slots : type.slots) {
                slots = reader.ReadU16LE();
            }

            type.flags = reader.ReadU8();
            type.id.high = reader.ReadU64LE();
            type.id.low = reader.ReadU64LE();
            type.defaultFunction = reader.ReadU32LE();
        }

        if (!Count(reader, TypeEntryFieldBytes, count) || !Resize(out_.typeFields, count)) {
            return Failure();
        }

        for (BytecodeTypeField& field : out_.typeFields) {
            field.name = reader.ReadU32LE();
            field.bank = reader.ReadU8();
            field.slots = reader.ReadU8();
            field.offset = reader.ReadU32LE();
            field.type = reader.ReadU32LE();
            field.id.high = reader.ReadU64LE();
            field.id.low = reader.ReadU64LE();
            field.attributes = reader.ReadU32LE();
            field.targetId.high = reader.ReadU64LE();
            field.targetId.low = reader.ReadU64LE();
            field.valueTargetId.high = reader.ReadU64LE();
            field.valueTargetId.low = reader.ReadU64LE();
        }

        return Result<void>::Success();
    }

    Result<void> Classes(ByteReader& reader) noexcept {
        uint32 count = 0;
        if (!Count(reader, ClassBytes, count) || !Resize(out_.classes, count)) {
            return Failure();
        }

        for (BytecodeClass& entry : out_.classes) {
            uint32* words[] = {&entry.name,       &entry.baseClass,    &entry.baseName,
                               &entry.firstField, &entry.fieldCount,   &entry.firstHook,
                               &entry.hookCount,  &entry.firstHandler, &entry.handlerCount,
                               &entry.firstEvent, &entry.eventCount};
            for (uint32* word : words) {
                *word = reader.ReadU32LE();
            }

            for (uint16& slots : entry.slots) {
                slots = reader.ReadU16LE();
            }

            entry.initializer = reader.ReadU32LE();
            entry.id.high = reader.ReadU64LE();
            entry.id.low = reader.ReadU64LE();
            entry.baseId.high = reader.ReadU64LE();
            entry.baseId.low = reader.ReadU64LE();
            entry.flags = reader.ReadU32LE();
            entry.firstNative = reader.ReadU32LE();
            entry.nativeCount = reader.ReadU32LE();
            entry.firstInterface = reader.ReadU32LE();
            entry.interfaceCount = reader.ReadU32LE();
        }

        if (!Count(reader, ClassFieldBytes, count) || !Resize(out_.classFields, count)) {
            return Failure();
        }

        for (BytecodeTypeField& field : out_.classFields) {
            field.name = reader.ReadU32LE();
            field.bank = reader.ReadU8();
            field.slots = reader.ReadU8();
            field.offset = reader.ReadU32LE();
            field.flags = reader.ReadU8();
            field.type = reader.ReadU32LE();
            field.formerName = reader.ReadU32LE();
            field.shape = reader.ReadU32LE();
            field.id.high = reader.ReadU64LE();
            field.id.low = reader.ReadU64LE();
            field.attributes = reader.ReadU32LE();
            field.targetId.high = reader.ReadU64LE();
            field.targetId.low = reader.ReadU64LE();
            field.valueTargetId.high = reader.ReadU64LE();
            field.valueTargetId.low = reader.ReadU64LE();
        }

        if (!Count(reader, HookBytes, count) || !Resize(out_.hooks, count)) {
            return Failure();
        }

        for (BytecodeHook& hook : out_.hooks) {
            const uint8 kind = reader.ReadU8();
            if (kind >= static_cast<uint8>(BytecodeHookKind::Count)) {
                return Reject(BytecodeLoadError::BadTable);
            }

            hook.kind = static_cast<BytecodeHookKind>(kind);
            hook.function = reader.ReadU32LE();
            hook.tickFlags = reader.ReadU8();
            const uint8 phase = reader.ReadU8();
            if (phase >= static_cast<uint8>(BytecodeTickPhase::Count)) {
                return Reject(BytecodeLoadError::BadTable);
            }

            hook.tickPhase = static_cast<BytecodeTickPhase>(phase);
            hook.tickInterval = reader.ReadF64LE();
            hook.tickPriority = static_cast<int32>(reader.ReadU32LE());
            const uint8 reentry = reader.ReadU8();
            if (reentry > static_cast<uint8>(BytecodeReentry::Restart)) {
                return Reject(BytecodeLoadError::BadTable);
            }

            hook.reentry = static_cast<BytecodeReentry>(reentry);
        }

        if (!Count(reader, HandlerBytes, count) || !Resize(out_.handlers, count)) {
            return Failure();
        }

        for (BytecodeHandler& handler : out_.handlers) {
            handler.path = reader.ReadU32LE();
            handler.event = reader.ReadU32LE();
            handler.function = reader.ReadU32LE();
            const uint8 reentry = reader.ReadU8();
            if (reentry > static_cast<uint8>(BytecodeReentry::Restart)) {
                return Reject(BytecodeLoadError::BadTable);
            }

            handler.reentry = static_cast<BytecodeReentry>(reentry);
            handler.awaits = reader.ReadU8();
            handler.firstPath = reader.ReadU32LE();
            handler.pathCount = reader.ReadU32LE();
            handler.eventRef = reader.ReadU32LE();
            const uint8 element = reader.ReadU8();
            if (element >= static_cast<uint8>(BytecodeElementEvent::Count)) {
                return Reject(BytecodeLoadError::BadTable);
            }

            handler.element = static_cast<BytecodeElementEvent>(element);
        }

        if (!Count(reader, HandlerPathBytes, count) || !Resize(out_.handlerPaths, count)) {
            return Failure();
        }

        for (uint32& ref : out_.handlerPaths) {
            ref = reader.ReadU32LE();
        }

        if (!Count(reader, EventBytes, count) || !Resize(out_.events, count)) {
            return Failure();
        }

        for (BytecodeEvent& event : out_.events) {
            event.name = reader.ReadU32LE();
            event.arguments = reader.ReadU32LE();
            event.id.high = reader.ReadU64LE();
            event.id.low = reader.ReadU64LE();
            event.parameters = reader.ReadU32LE();
        }

        if (!Count(reader, CVarBytes, count) || !Resize(out_.cvars, count)) {
            return Failure();
        }

        for (BytecodeCVar& cvar : out_.cvars) {
            cvar.classIndex = reader.ReadU32LE();
            cvar.field = reader.ReadU32LE();
            cvar.name = reader.ReadU32LE();
            cvar.help = reader.ReadU32LE();
            const uint8 kind = reader.ReadU8();
            if (kind >= static_cast<uint8>(BytecodeCVarKind::Count)) {
                return Reject(BytecodeLoadError::BadTable);
            }

            cvar.kind = static_cast<BytecodeCVarKind>(kind);
            cvar.rangeFlags = reader.ReadU8();
            cvar.min = reader.ReadF64LE();
            cvar.max = reader.ReadF64LE();
            cvar.defaultValue = reader.ReadU64LE();
        }

        if (!Count(reader, EditRangeBytes, count) || !Resize(out_.editRanges, count)) {
            return Failure();
        }

        for (BytecodeEditRange& range : out_.editRanges) {
            const uint8 owner = reader.ReadU8();
            const uint8 kind = reader.ReadU8();
            if (owner >= static_cast<uint8>(BytecodeEditOwner::Count) ||
                kind >= static_cast<uint8>(BytecodeEditNumberKind::Count)) {
                return Reject(BytecodeLoadError::BadTable);
            }

            range.owner = static_cast<BytecodeEditOwner>(owner);
            range.kind = static_cast<BytecodeEditNumberKind>(kind);
            range.flags = reader.ReadU8();
            range.field = reader.ReadU32LE();
            range.min = reader.ReadU64LE();
            range.max = reader.ReadU64LE();
        }

        if (!Count(reader, ClassNativeBytes, count) || !Resize(out_.classNatives, count)) {
            return Failure();
        }

        for (BytecodeClassNative& native : out_.classNatives) {
            const uint8 kind = reader.ReadU8();
            uint8 padding = 0;
            for (usize pad = 0; pad < ClassNativePadding; ++pad) {
                padding |= reader.ReadU8();
            }

            if (kind >= static_cast<uint8>(BytecodeClassNativeKind::Count) || padding != 0) {
                return Reject(BytecodeLoadError::BadTable);
            }

            native.kind = static_cast<BytecodeClassNativeKind>(kind);
            native.owner.high = reader.ReadU64LE();
            native.owner.low = reader.ReadU64LE();
            native.function.high = reader.ReadU64LE();
            native.function.low = reader.ReadU64LE();
            native.body = reader.ReadU32LE();
            native.descriptor = reader.ReadU32LE();
            native.member = reader.ReadU32LE();
        }

        if (!Count(reader, ClassInterfaceBytes, count) || !Resize(out_.classInterfaces, count)) {
            return Failure();
        }

        for (BytecodeStableId& id : out_.classInterfaces) {
            id.high = reader.ReadU64LE();
            id.low = reader.ReadU64LE();
        }

        if (!Count(reader, EditorButtonBytes, count) || !Resize(out_.editorButtons, count)) {
            return Failure();
        }

        for (BytecodeEditorButton& button : out_.editorButtons) {
            button.classIndex = reader.ReadU32LE();
            button.function = reader.ReadU32LE();
            button.id.high = reader.ReadU64LE();
            button.id.low = reader.ReadU64LE();
        }

        if (!Count(reader, NetFieldBytes, count) || !Resize(out_.netFields, count)) {
            return Failure();
        }

        for (BytecodeNetField& net : out_.netFields) {
            const uint8 owner = reader.ReadU8();
            const uint8 condition = reader.ReadU8();
            net.flags = reader.ReadU8();
            const uint8 kind = reader.ReadU8();
            if (owner >= static_cast<uint8>(BytecodeEditOwner::Count) ||
                condition >= static_cast<uint8>(BytecodeNetCondition::Count) ||
                kind >= static_cast<uint8>(BytecodeEditNumberKind::Count)) {
                return Reject(BytecodeLoadError::BadTable);
            }

            net.owner = static_cast<BytecodeEditOwner>(owner);
            net.condition = static_cast<BytecodeNetCondition>(condition);
            net.rangeKind = static_cast<BytecodeEditNumberKind>(kind);
            net.field = reader.ReadU32LE();
            net.group = reader.ReadU32LE();
            net.min = reader.ReadU64LE();
            net.max = reader.ReadU64LE();
            net.precision = reader.ReadF64LE();
            net.maxCount = reader.ReadU32LE();
            net.maxElementBytes = reader.ReadU32LE();
        }

        if (!Count(reader, RpcBytes, count) || !Resize(out_.rpcs, count)) {
            return Failure();
        }

        for (BytecodeRpc& rpc : out_.rpcs) {
            rpc.classIndex = reader.ReadU32LE();
            rpc.function = reader.ReadU32LE();
            const uint8 target = reader.ReadU8();
            if (target >= static_cast<uint8>(BytecodeRpcTarget::Count)) {
                return Reject(BytecodeLoadError::BadTable);
            }

            rpc.target = static_cast<BytecodeRpcTarget>(target);
            rpc.flags = reader.ReadU8();
            rpc.burst = reader.ReadU32LE();
            rpc.rateLimit = reader.ReadF64LE();
            rpc.validator = reader.ReadU32LE();
            rpc.signature = reader.ReadU32LE();
            for (uint64& bits : rpc.requiredRefs) {
                bits = reader.ReadU64LE();
            }
        }

        return Result<void>::Success();
    }

    Result<void> Functions(ByteReader& reader) noexcept {
        uint32 count = 0;
        if (!Count(reader, FunctionBytes, count) || !Resize(out_.functions, count)) {
            return Failure();
        }

        for (BytecodeFunction& function : out_.functions) {
            function.name = reader.ReadU32LE();
            function.firstWord = reader.ReadU32LE();
            function.wordCount = reader.ReadU32LE();
            for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
                function.registers[bank] = reader.ReadU16LE();
                function.frame[bank] = reader.ReadU16LE();
                function.parameters[bank] = reader.ReadU16LE();
            }

            function.returnBank = reader.ReadU8();
            function.returnSlots = reader.ReadU8();
            static_cast<void>(reader.ReadInto(Span<uint8>(function.bodyHash, BytecodeHashBytes)));

            function.firstSwitch = reader.ReadU32LE();
            function.switchCount = reader.ReadU32LE();
            function.firstAwait = reader.ReadU32LE();
            function.awaitCount = reader.ReadU32LE();
            function.heldFirst = reader.ReadU16LE();
            function.heldCount = reader.ReadU16LE();
            function.firstLine = reader.ReadU32LE();
            function.lastLine = reader.ReadU32LE();
        }

        if (!Count(reader, WordBytes, count) || !Resize(out_.words, count)) {
            return Failure();
        }

        for (uint32& word : out_.words) {
            word = reader.ReadU32LE();
        }

        if (!Count(reader, SwitchBytes, count) || !Resize(out_.switches, count)) {
            return Failure();
        }

        for (BytecodeSwitchTable& table : out_.switches) {
            table.firstCase = reader.ReadU32LE();
            table.caseCount = reader.ReadU32LE();
            table.defaultTarget = reader.ReadU32LE();
        }

        if (!Count(reader, CaseBytes, count) || !Resize(out_.cases, count)) {
            return Failure();
        }

        for (BytecodeSwitchCase& entry : out_.cases) {
            entry.value = static_cast<int64>(reader.ReadU64LE());
            entry.target = reader.ReadU32LE();
        }

        if (!Count(reader, AwaitBytes, count) || !Resize(out_.awaits, count)) {
            return Failure();
        }

        for (BytecodeAwaitPoint& point : out_.awaits) {
            point.address = reader.ReadU32LE();
            point.firstLive = reader.ReadU32LE();
            point.liveCount = reader.ReadU32LE();
        }

        if (!Count(reader, LiveRangeBytes, count) || !Resize(out_.liveRanges, count)) {
            return Failure();
        }

        for (BytecodeLiveRange& range : out_.liveRanges) {
            const uint8 bank = reader.ReadU8();
            if (bank >= BytecodeBankCount) {
                return Reject(BytecodeLoadError::BadTable);
            }

            range.bank = static_cast<BytecodeBank>(bank);
            range.first = reader.ReadU16LE();
            range.count = reader.ReadU16LE();
        }

        return Result<void>::Success();
    }

    Result<void> Debug(ByteReader& reader) noexcept {
        uint32 count = 0;
        if (!Count(reader, LocationBytes, count) || !Resize(out_.locations, count)) {
            return Failure();
        }

        for (BytecodeLocation& at : out_.locations) {
            at.line = reader.ReadU32LE();
            at.column = reader.ReadU32LE();
        }

        if (!Count(reader, StatementBytes, count) || !Resize(out_.statements, count)) {
            return Failure();
        }

        for (BytecodeStatement& statement : out_.statements) {
            statement.word = reader.ReadU32LE();
            statement.line = reader.ReadU32LE();
            statement.column = reader.ReadU32LE();
        }

        if (!Count(reader, LocalBytes, count) || !Resize(out_.locals, count)) {
            return Failure();
        }

        for (BytecodeLocal& local : out_.locals) {
            local.function = reader.ReadU32LE();
            local.name = reader.ReadU32LE();
            local.type = reader.ReadU32LE();
            local.firstAddress = reader.ReadU32LE();
            local.endAddress = reader.ReadU32LE();
            local.first = reader.ReadU16LE();
            local.slots = reader.ReadU8();
            const uint8 bank = reader.ReadU8();
            local.flags = reader.ReadU8();
            if (bank >= BytecodeBankCount) {
                return Reject(BytecodeLoadError::BadTable);
            }

            local.bank = static_cast<BytecodeBank>(bank);
        }

        return Result<void>::Success();
    }

    ByteReader reader_;
    BytecodeModule& out_;
    BytecodeRejection& rejection_;
    ErrorCode error_ = ErrorCode::None;
};

// ---- verifier ----

class Verifier final {
public:
    explicit Verifier(const BytecodeModule& module) noexcept : module_(module) {
    }

    // struct 기본값 함수(형식 13 — ScriptRuntime 12절 EI2f8e3b)의 모양이다: 이 모듈이 선언한
    // struct만 (선언 표지 — 다른 모듈 struct 항목에 이 모듈 함수를 싣지 않는다), 함수 범위 안,
    // 매개변수 없음, 결과는 Buf 1 slot, 본문에 SL 상수식(§3.11 — 멤버 초기값)이 낼 수 없는
    // 명령(필드·문맥·호출· 이벤트·대기·형 변환 검사)이 없다. 상수식이 내는 host 조회 — 엔진 struct
    // 기본값(`NEWS` InitializeStruct), 검증 리터럴(`NEWLIT`), 언어 라이브러리(`CALLL` —
    // Math.Radians·Degrees)는 엔진 상태를 바꾸지 않는 조회라 받는다(host 등록이 부르는 함수 — 결과
    // 모양은 host가 TYPE과 대조한다).
    bool DefaultFunctionValid(const BytecodeType& type) const noexcept {
        if (type.defaultFunction == NoBytecodeIndex) {
            return true;
        }

        if (type.kind != BytecodeTypeKind::Struct || (type.flags & BytecodeTypeDeclared) == 0 ||
            type.defaultFunction >= module_.functions.Size()) {
            return false;
        }

        const BytecodeFunction& function = module_.functions[type.defaultFunction];
        for (const uint16 parameters : function.parameters) {
            if (parameters != 0) {
                return false;
            }
        }

        if (function.returnBank != static_cast<uint8>(BytecodeBank::Buf) ||
            function.returnSlots != 1 ||
            usize(function.firstWord) + function.wordCount > module_.words.Size()) {
            return false;
        }

        for (uint32 at = function.firstWord; at < function.firstWord + function.wordCount; ++at) {
            const uint32 op = module_.words[at] & 0xFF;
            if (op >= static_cast<uint32>(Opcode::Count)) {
                return false;
            }

            switch (static_cast<Opcode>(op)) {
            case Opcode::GetFS:
            case Opcode::GetFR:
            case Opcode::GetFB:
            case Opcode::SetFS:
            case Opcode::SetFR:
            case Opcode::SetFB:
            case Opcode::GetCtx:
            case Opcode::Call:
            case Opcode::CallV:
            case Opcode::CallN:
            case Opcode::CallRpc:
            case Opcode::CallW:
            case Opcode::CallD:
            case Opcode::Emit:
            case Opcode::Await:
            case Opcode::WaitEv:
            case Opcode::Cast:
                return false;
            default:
                break;
            }

            if (InfoOf(static_cast<Opcode>(op)).extra) {
                ++at; // EXTRA 단어는 명령이 아니다
            }
        }

        return true;
    }

    // 디버거 표(형식 25 — SparksDebugger 3절)다. 함수 표 검사 뒤에 부른다(함수의 단어는 모두 아는
    // 명령이다 — 함수 밖의 단어는 검사하지 않았으므로 읽지 않는다). 문장은 단어 번호가 커지는
    // 순서로 함수 안의 명령 시작이고, 지역 변수는 함수 안의 구간과 그 함수가 할당한 레지스터를
    // 가리키며 정해진 순서다.
    bool DebugTablesValid() const noexcept {
        const usize strings = module_.stringOffsets.Size();
        uint32 owner = 0; // 문장이 든 함수
        uint32 at = 0;    // 그 함수에서 지금까지 걸은 명령 시작
        for (const BytecodeStatement& statement : module_.statements) {
            if (statement.line == 0 || statement.column == 0) {
                return false;
            }

            while (owner < module_.functions.Size() &&
                   statement.word >=
                       module_.functions[owner].firstWord + module_.functions[owner].wordCount) {
                ++owner;
            }

            if (owner == module_.functions.Size()) {
                return false;
            }

            const uint32 first = module_.functions[owner].firstWord;
            at = at < first ? first : at;
            if (statement.word < at) {
                return false; // 함수 밖이거나 순서가 틀렸거나 같은 단어가 둘이다
            }

            while (at < statement.word) {
                at += InfoOf(DecodeOpcode(module_.words[at])).extra ? 2 : 1;
            }

            if (at != statement.word) {
                return false; // EXTRA 단어다
            }

            at += InfoOf(DecodeOpcode(module_.words[at])).extra ? 2 : 1; // 단어마다 하나까지다
        }

        const BytecodeLocal* before = nullptr;
        for (const BytecodeLocal& local : module_.locals) {
            if (local.function >= module_.functions.Size() || local.name >= strings ||
                local.type >= strings || (local.flags & ~BytecodeLocalFlagsMask) != 0 ||
                local.slots == 0 || local.firstAddress >= local.endAddress) {
                return false;
            }

            const BytecodeFunction& function = module_.functions[local.function];
            if (local.endAddress > function.wordCount ||
                usize(local.first) + local.slots >
                    function.registers[static_cast<uint32>(local.bank)]) {
                return false;
            }

            if (before != nullptr && !LocalBefore(*before, local)) {
                return false;
            }

            before = &local;
        }

        return true;
    }

    // 지역 변수 표의 순서다(함수, 시작 주소, bank, 레지스터 — 같은 자리는 하나다).
    static bool LocalBefore(const BytecodeLocal& left, const BytecodeLocal& right) noexcept {
        if (left.function != right.function) {
            return left.function < right.function;
        }

        if (left.firstAddress != right.firstAddress) {
            return left.firstAddress < right.firstAddress;
        }

        return left.bank != right.bank ? left.bank < right.bank : left.first < right.first;
    }

    BytecodeRejection Run() noexcept {
        const usize strings = module_.stringOffsets.Size();
        if (module_.stringLengths.Size() != strings ||
            (module_.compiler != NoBytecodeIndex && module_.compiler >= strings) ||
            (module_.path != NoBytecodeIndex && module_.path >= strings) ||
            module_.locations.Size() != module_.words.Size()) {
            return Reject(BytecodeLoadError::BadTable);
        }

        for (usize index = 0; index < strings; ++index) {
            if (usize(module_.stringOffsets[index]) + module_.stringLengths[index] >
                module_.stringBytes.Size()) {
                return Reject(BytecodeLoadError::BadTable);
            }

            // 이름·서술자·문자열 상수는 host의 문자열이 된다. 컴파일러는 바른 UTF-8만 쓴다.
            if (!module_.String(static_cast<uint32>(index)).IsValidUtf8()) {
                return Reject(BytecodeLoadError::BadTable);
            }
        }

        for (const BytecodeRef& ref : module_.refs) {
            // 보조 번호: 리터럴은 글자, 같은 모듈 함수는 함수 표, Type은 TYPE 표, StructField는
            // TYPE 필드 표(Sparks struct — 형식 버전 2), RPC는 매개변수 형태의 글(꼭 있다), 그
            // 밖(타입 인자를 단 호출)은 Type 참조다.
            const bool detailOk =
                ref.kind == BytecodeRefKind::StructField
                    ? ref.detail == NoBytecodeIndex || ref.detail < module_.typeFields.Size()
                : ref.kind == BytecodeRefKind::RpcFunction
                    ? ref.detail < strings
                    : ref.detail == NoBytecodeIndex ||
                          (ref.kind == BytecodeRefKind::Literal ? ref.detail < strings
                           : ref.kind == BytecodeRefKind::Function
                               ? ref.detail < module_.functions.Size()
                           : ref.kind == BytecodeRefKind::Type
                               ? ref.detail < module_.types.Size()
                               : ref.detail < module_.refs.Size() &&
                                     module_.refs[ref.detail].kind == BytecodeRefKind::Type);
            // 리터럴 인자 표·언어 함수·native·import·가상·RPC·필드 서술자(SparksVm 6a·6.1·6.5절)는
            // 문자열이다.
            const bool argumentsOk =
                ref.arguments == NoBytecodeIndex ||
                ((ref.kind == BytecodeRefKind::Literal ||
                  ref.kind == BytecodeRefKind::LanguageFunction ||
                  ref.kind == BytecodeRefKind::NativeFunction ||
                  ref.kind == BytecodeRefKind::NativeBaseFunction ||
                  ref.kind == BytecodeRefKind::ImportedFunction ||
                  ref.kind == BytecodeRefKind::VirtualFunction ||
                  ref.kind == BytecodeRefKind::RpcFunction || ref.kind == BytecodeRefKind::Event ||
                  ref.kind == BytecodeRefKind::Field || ref.kind == BytecodeRefKind::StructField) &&
                 ref.arguments < strings);
            // 같은 모듈 함수 참조는 함수 표 번호가 있어야 한다(CALL이 그 함수로 간다).
            const bool functionOk =
                ref.kind != BytecodeRefKind::Function || ref.detail != NoBytecodeIndex;
            // 엔진 선언 ID는 그 종류에만 있고 타입 참조에는 주인이 없다(형식 8 — ScriptRuntime
            // SR-D3). 리터럴 참조는 대상 타입 ID만 실을 수 있다(`Asset(...)` — ScriptRuntime 25장
            // 29.16절 a3c2-D1).
            const bool idsOk = BytecodeRefCarriesStableId(ref.kind)
                                   ? ref.kind != BytecodeRefKind::Type || ref.owner.IsZero()
                               : ref.kind == BytecodeRefKind::Literal
                                   ? ref.owner.IsZero()
                                   : ref.id.IsZero() && ref.owner.IsZero();
            // 계산 속성(형식 10 — ScriptRuntime 12절 EI2f7): getter·setter는 Field에만, setter는
            // getter와 함께, getter가 있으면 id는 0이고 owner가 있다.
            const bool computedOk =
                ref.kind == BytecodeRefKind::Field
                    ? (ref.setter.IsZero() || !ref.getter.IsZero()) &&
                          (ref.getter.IsZero() || (ref.id.IsZero() && !ref.owner.IsZero()))
                    : ref.getter.IsZero() && ref.setter.IsZero();
            if (ref.name >= strings || !detailOk || !argumentsOk || !functionOk || !idsOk ||
                !computedOk) {
                return Reject(BytecodeLoadError::BadTable);
            }
        }

        // TYPE 표: 필드 구간, struct 필드는 자기 bank 묶음 안(Scalar·Ref·Buf 순 — 절대 slot 위치).
        for (const BytecodeType& type : module_.types) {
            if (type.name >= strings || (type.flags & ~BytecodeTypeDeclared) != 0 ||
                usize(type.firstField) + type.fieldCount > module_.typeFields.Size()) {
                return Reject(BytecodeLoadError::BadTable);
            }

            uint32 groupStart[BytecodeBankCount] = {};
            for (uint32 bank = 1; bank < BytecodeBankCount; ++bank) {
                groupStart[bank] = groupStart[bank - 1] + type.slots[bank - 1];
            }

            for (uint32 at = type.firstField; at < type.firstField + type.fieldCount; ++at) {
                const BytecodeTypeField& field = module_.typeFields[at];
                if (field.name >= strings) {
                    return Reject(BytecodeLoadError::BadTable);
                }

                // enum case는 타입 표기·attribute·대상이 없다(형식 12).
                if (type.kind == BytecodeTypeKind::Enum) {
                    if (field.type != NoBytecodeIndex || field.attributes != 0 ||
                        !field.targetId.IsZero() || !field.valueTargetId.IsZero()) {
                        return Reject(BytecodeLoadError::BadTable);
                    }

                    continue;
                }

                // struct 멤버의 attribute·대상은 CLAS 필드와 같은 규칙이다(형식 12). 타입 표기 없음
                // (NoIndex — 손으로 만든 모듈)은 받고 host 등록이 판정한다.
                if ((field.type != NoBytecodeIndex && field.type >= strings) ||
                    (field.attributes & ~BytecodeFieldAttributes) != 0 ||
                    (!field.targetId.IsZero() && !CarriesTarget(module_, field, strings)) ||
                    (!field.valueTargetId.IsZero() &&
                     !CarriesValueTarget(module_, field, strings))) {
                    return Reject(BytecodeLoadError::BadTable);
                }

                if (field.bank >= BytecodeBankCount || field.slots == 0 ||
                    (field.bank != 0 && field.slots != 1) ||
                    field.offset < groupStart[field.bank] ||
                    usize(field.offset) + field.slots >
                        usize(groupStart[field.bank]) + type.slots[field.bank]) {
                    return Reject(BytecodeLoadError::BadTable);
                }
            }
        }

        for (const BytecodeSwitchTable& table : module_.switches) {
            if (usize(table.firstCase) + table.caseCount > module_.cases.Size()) {
                return Reject(BytecodeLoadError::BadTable);
            }
        }

        for (const BytecodeAwaitPoint& point : module_.awaits) {
            if (usize(point.firstLive) + point.liveCount > module_.liveRanges.Size()) {
                return Reject(BytecodeLoadError::BadTable);
            }
        }

        for (uint32 index = 0; index < module_.functions.Size(); ++index) {
            function_ = index;
            if (const BytecodeRejection rejection = Function(module_.functions[index]);
                rejection.error != BytecodeLoadError::None) {
                return rejection;
            }
        }

        if (!DebugTablesValid()) {
            return Reject(BytecodeLoadError::BadTable);
        }

        // TYPE struct 기본값 함수(형식 13 — 함수 검사 뒤: 함수 표의 사유가 먼저다).
        for (const BytecodeType& type : module_.types) {
            if (!DefaultFunctionValid(type)) {
                return Reject(BytecodeLoadError::BadTable);
            }
        }

        // CLASS 표(형식 버전 3 — 함수 검사 뒤: 함수 표의 사유가 먼저다) — SparksRuntime 2.1절):
        // 범위, 기반은 앞선 클래스, 필드는 자기 bank 구역 안, hook 종류는 클래스 안에서 하나, 함수
        // 번호, 초기화 함수는 this(Ref 1) 하나.
        uint32 natives = 0;
        uint32 interfaces = 0;
        for (uint32 index = 0; index < module_.classes.Size(); ++index) {
            const BytecodeClass& entry = module_.classes[index];
            const bool ranges =
                usize(entry.firstField) + entry.fieldCount <= module_.classFields.Size() &&
                usize(entry.firstHook) + entry.hookCount <= module_.hooks.Size() &&
                usize(entry.firstHandler) + entry.handlerCount <= module_.handlers.Size() &&
                usize(entry.firstEvent) + entry.eventCount <= module_.events.Size();
            const bool base =
                (entry.baseClass == NoBytecodeIndex || entry.baseClass < index) &&
                (entry.baseName == NoBytecodeIndex || entry.baseName < strings) &&
                (entry.baseClass == NoBytecodeIndex || entry.baseName == NoBytecodeIndex) &&
                // 기반이 없는 클래스는 기반 TypeId도 없다(형식 9).
                (entry.baseClass != NoBytecodeIndex || entry.baseName != NoBytecodeIndex ||
                 entry.baseId.IsZero());
            if (entry.name >= strings || !ranges || !base ||
                (entry.flags & ~BytecodeClassFlagsMask) != 0) {
                return Reject(BytecodeLoadError::BadTable);
            }

            if (entry.initializer != NoBytecodeIndex) {
                if (entry.initializer >= module_.functions.Size()) {
                    return Reject(BytecodeLoadError::BadTable);
                }

                const BytecodeFunction& init = module_.functions[entry.initializer];
                if (init.parameters[0] != 0 || init.parameters[1] != 1 || init.parameters[2] != 0 ||
                    init.returnSlots != 0) {
                    return Reject(BytecodeLoadError::BadTable);
                }
            }

            // 클래스 이름은 모듈 안에서 하나다(로컬 필드 묶음·기반 찾기가 첫 일치를 고르지 않게).
            for (uint32 before = 0; before < index; ++before) {
                if (module_.String(module_.classes[before].name) == module_.String(entry.name)) {
                    return Reject(BytecodeLoadError::BadTable);
                }
            }

            // 0이 아닌 안정 ID는 모듈 안에서 하나다(클래스·필드·이벤트 사이 포함 — 형식 8·15,
            // 모듈 사이는 host 등록이 본다).
            if (!UniqueStableIds(index)) {
                return Reject(BytecodeLoadError::BadTable);
            }

            // 엔진 재정의·interface 구현 표(형식 21 — ScriptRuntime 41장 33.8.2): 클래스 순서대로
            // 빈틈없이, 항목 규칙은 ValidClassNative.
            if (entry.firstNative != natives ||
                usize(entry.firstNative) + entry.nativeCount > module_.classNatives.Size()) {
                return Reject(BytecodeLoadError::BadTable);
            }

            natives += entry.nativeCount;
            for (uint32 at = entry.firstNative; at < entry.firstNative + entry.nativeCount; ++at) {
                if (!ValidClassNative(entry, at)) {
                    return Reject(BytecodeLoadError::BadTable);
                }
            }

            // 클래스 interface 표(형식 23 — ScriptRuntime 45장 33.11 e-D1): 클래스 순서대로
            // 빈틈없이, ID는 0이 아니고 클래스 안에서 하나다.
            if (entry.firstInterface != interfaces ||
                usize(entry.firstInterface) + entry.interfaceCount >
                    module_.classInterfaces.Size()) {
                return Reject(BytecodeLoadError::BadTable);
            }

            interfaces += entry.interfaceCount;
            for (uint32 at = entry.firstInterface; at < entry.firstInterface + entry.interfaceCount;
                 ++at) {
                const BytecodeStableId& id = module_.classInterfaces[at];
                if (id.IsZero()) {
                    return Reject(BytecodeLoadError::BadTable);
                }

                for (uint32 before = entry.firstInterface; before < at; ++before) {
                    const BytecodeStableId& other = module_.classInterfaces[before];
                    if (other.high == id.high && other.low == id.low) {
                        return Reject(BytecodeLoadError::BadTable);
                    }
                }
            }

            // 필드는 선언 순으로 bank마다 빈틈없이 놓이고, bank별 합이 클래스 slot 수다(LC6a 리뷰
            // S3 — 필드 없는 큰 slot 수로 instance 저장소를 부풀리지 못한다).
            uint32 running[BytecodeBankCount] = {};
            for (uint32 at = entry.firstField; at < entry.firstField + entry.fieldCount; ++at) {
                const BytecodeTypeField& field = module_.classFields[at];
                // held 표지는 Ref 1 slot 필드에만(형식 v4).
                const bool held = (field.flags & BytecodeFieldHeld) != 0;
                const bool targeted = CarriesTarget(module_, field, strings);
                const bool keyed = CarriesValueTarget(module_, field, strings);
                if (field.name >= strings || field.bank >= BytecodeBankCount || field.slots == 0 ||
                    (field.bank != 0 && field.slots != 1) || field.offset != running[field.bank] ||
                    (field.flags & ~BytecodeFieldHeld) != 0 || field.type >= strings ||
                    (field.attributes & ~BytecodeFieldAttributes) != 0 ||
                    (!field.targetId.IsZero() && !targeted) ||
                    (!field.valueTargetId.IsZero() && !keyed) ||
                    (field.formerName != NoBytecodeIndex && field.formerName >= strings) ||
                    field.shape >= strings ||
                    (held && field.bank != static_cast<uint8>(BytecodeBank::Ref))) {
                    return Reject(BytecodeLoadError::BadTable);
                }

                running[field.bank] += field.slots;
            }

            for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
                if (running[bank] != entry.slots[bank]) {
                    return Reject(BytecodeLoadError::BadTable);
                }
            }

            uint32 seen = 0;
            for (uint32 at = entry.firstHook; at < entry.firstHook + entry.hookCount; ++at) {
                const BytecodeHook& hook = module_.hooks[at];
                const uint32 bit = 1u << static_cast<uint32>(hook.kind);
                if (hook.function >= module_.functions.Size() || (seen & bit) != 0) {
                    return Reject(BytecodeLoadError::BadTable);
                }

                // `@tick`(형식 14): Tick 계열만, Phase는 Tick만, 표지 없는 칸은 0, interval은
                // 유한한 0 이상이다.
                const bool tickHook = hook.kind == BytecodeHookKind::Tick ||
                                      hook.kind == BytecodeHookKind::FixedTick ||
                                      hook.kind == BytecodeHookKind::LateTick;
                const uint8 flags = hook.tickFlags;
                const bool phaseSet = (flags & BytecodeTickPhaseSet) != 0;
                const bool intervalSet = (flags & BytecodeTickIntervalSet) != 0;
                const bool prioritySet = (flags & BytecodeTickPrioritySet) != 0;
                if ((flags & ~BytecodeTickFlagsMask) != 0 || (flags != 0 && !tickHook) ||
                    (phaseSet && hook.kind != BytecodeHookKind::Tick) ||
                    (!phaseSet && hook.tickPhase != BytecodeTickPhase::PrePhysics) ||
                    (!intervalSet && hook.tickInterval != 0.0) ||
                    (intervalSet &&
                     !(math::IsFinite(hook.tickInterval) && hook.tickInterval >= 0.0)) ||
                    (!prioritySet && hook.tickPriority != 0)) {
                    return Reject(BytecodeLoadError::BadTable);
                }

                // 재진입 정책(형식 18): 물리 hook만, await가 있는 함수만 표시한다.
                const bool physicsHook = hook.kind == BytecodeHookKind::TriggerEnter ||
                                         hook.kind == BytecodeHookKind::TriggerExit ||
                                         hook.kind == BytecodeHookKind::CollisionEnter ||
                                         hook.kind == BytecodeHookKind::CollisionExit;
                if (hook.reentry != BytecodeReentry::None &&
                    (!physicsHook || module_.functions[hook.function].awaitCount == 0)) {
                    return Reject(BytecodeLoadError::BadTable);
                }

                // hook 함수 모양(SL 5.1절): this(Ref) + 종류별 인자(최대), 반환 없음.
                const BytecodeFunction& function = module_.functions[hook.function];
                uint16 expected[BytecodeBankCount] = {0, 1, 0};
                switch (hook.kind) {
                case BytecodeHookKind::Tick:
                case BytecodeHookKind::FixedTick:
                case BytecodeHookKind::LateTick:
                    expected[0] = 1; // dt
                    break;
                case BytecodeHookKind::TriggerEnter:
                case BytecodeHookKind::TriggerExit:
                    expected[1] = 3; // other, trigger
                    break;
                case BytecodeHookKind::CollisionEnter:
                case BytecodeHookKind::CollisionExit:
                    expected[1] = 2; // other
                    expected[2] = 1; // hit(엔진 struct)
                    break;
                default:
                    break;
                }

                // 인자는 앞에서부터 필요한 만큼만 선언할 수 있다(this는 늘 있다).
                for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
                    if (function.parameters[bank] > expected[bank]) {
                        return Reject(BytecodeLoadError::BadTable);
                    }
                }

                if (function.parameters[1] == 0) {
                    return Reject(BytecodeLoadError::BadTable);
                }

                if (function.returnSlots != 0) {
                    return Reject(BytecodeLoadError::BadTable);
                }

                seen |= bit;
            }

            for (uint32 at = entry.firstHandler; at < entry.firstHandler + entry.handlerCount;
                 ++at) {
                const BytecodeHandler& handler = module_.handlers[at];
                if (handler.path >= strings || handler.event >= strings ||
                    handler.function >= module_.functions.Size() || handler.awaits > 1 ||
                    (handler.reentry != BytecodeReentry::None && handler.awaits == 0) ||
                    usize(handler.firstPath) + handler.pathCount > module_.handlerPaths.Size() ||
                    (handler.eventRef != NoBytecodeIndex &&
                     (handler.eventRef >= module_.refs.Size() ||
                      module_.refs[handler.eventRef].kind != BytecodeRefKind::Event))) {
                    return Reject(BytecodeLoadError::BadTable);
                }

                // 경로 마디는 필드·문맥 참조다.
                for (uint32 step = handler.firstPath; step < handler.firstPath + handler.pathCount;
                     ++step) {
                    const uint32 ref = module_.handlerPaths[step];
                    if (ref >= module_.refs.Size() ||
                        (module_.refs[ref].kind != BytecodeRefKind::Field &&
                         module_.refs[ref].kind != BytecodeRefKind::Context)) {
                        return Reject(BytecodeLoadError::BadTable);
                    }
                }

                if (!ValidElementHandler(handler)) {
                    return Reject(BytecodeLoadError::BadTable);
                }
            }

            for (uint32 at = entry.firstEvent; at < entry.firstEvent + entry.eventCount; ++at) {
                const BytecodeEvent& event = module_.events[at];
                // 인자와 이름은 함께 있거나 함께 없다(형식 16).
                if (event.name >= strings ||
                    (event.arguments != NoBytecodeIndex && event.arguments >= strings) ||
                    (event.parameters != NoBytecodeIndex && event.parameters >= strings) ||
                    (event.arguments == NoBytecodeIndex) != (event.parameters == NoBytecodeIndex)) {
                    return Reject(BytecodeLoadError::BadTable);
                }
            }
        }

        // `@cvar` 표(형식 19 — ScriptRuntime 21장 25.9절 d4-D2): 필드는 그 클래스 범위 안의
        // BytecodeFieldCVar 필드이고 그런 필드마다 항목이 하나(필드 순)다. 이름·도움말은 비지 않은
        // 문자열, 범위는 숫자 종류만(유한, Min ≤ Max), 표지 없는 칸은 0, 기본값은 종류에 맞는다.
        uint32 nextCVar = 0;
        for (uint32 at = 0; at < module_.classFields.Size(); ++at) {
            if ((module_.classFields[at].attributes & BytecodeFieldCVar) == 0) {
                continue;
            }

            if (nextCVar >= module_.cvars.Size() || module_.cvars[nextCVar].field != at) {
                return Reject(BytecodeLoadError::BadTable);
            }

            ++nextCVar;
        }

        if (nextCVar != module_.cvars.Size()) {
            return Reject(BytecodeLoadError::BadTable);
        }

        // 엔진 재정의·interface 구현 표와 클래스 interface 표는 클래스 범위가 모두 덮는다(남는
        // 항목 없음).
        if (natives != module_.classNatives.Size() ||
            interfaces != module_.classInterfaces.Size()) {
            return Reject(BytecodeLoadError::BadTable);
        }

        for (const BytecodeCVar& cvar : module_.cvars) {
            if (!ValidCVar(cvar, strings)) {
                return Reject(BytecodeLoadError::BadTable);
            }
        }

        // `@edit` 범위 표(형식 20 — ScriptRuntime 35장 32.107절 f3b-D1): owner 다음 필드 번호
        // 오름차순(중복 없음), 필드는 `@edit` bit가 있는 클래스 필드나 이 모듈이 선언한 struct의
        // 멤버, 표지는 하나 이상, 표지 없는 칸은 0, 종류는 필드 타입과 같고 값은 그 타입에
        // 든다(실수는 유한), Min ≤ Max.
        for (usize at = 0; at < module_.editRanges.Size(); ++at) {
            const BytecodeEditRange& range = module_.editRanges[at];
            if (at > 0) {
                const BytecodeEditRange& before = module_.editRanges[at - 1];
                if (static_cast<uint8>(before.owner) > static_cast<uint8>(range.owner) ||
                    (before.owner == range.owner && before.field >= range.field)) {
                    return Reject(BytecodeLoadError::BadTable);
                }
            }

            if (!ValidEditRange(range)) {
                return Reject(BytecodeLoadError::BadTable);
            }
        }

        // `@editorButton` 함수 표(형식 26 — ScriptRuntime 55장 55.4절): 클래스 번호, 함수 번호
        // 오름차순(중복 없음)이고 같은 FunctionId가 둘일 수 없다(발급 대기 0 제외).
        for (usize at = 0; at < module_.editorButtons.Size(); ++at) {
            const BytecodeEditorButton& button = module_.editorButtons[at];
            for (usize before = 0; before < at; ++before) {
                const BytecodeEditorButton& other = module_.editorButtons[before];
                if (!button.id.IsZero() && other.id.high == button.id.high &&
                    other.id.low == button.id.low) {
                    return Reject(BytecodeLoadError::BadTable);
                }
            }

            const BytecodeEditorButton* last = at > 0 ? &module_.editorButtons[at - 1] : nullptr;
            if (last != nullptr &&
                (last->classIndex > button.classIndex ||
                 (last->classIndex == button.classIndex && last->function >= button.function))) {
                return Reject(BytecodeLoadError::BadTable);
            }

            if (!ValidEditorButton(button)) {
                return Reject(BytecodeLoadError::BadTable);
            }
        }

        if (!ValidNetFields() || !ValidRpcs()) {
            return Reject(BytecodeLoadError::BadTable);
        }

        return BytecodeRejection{};
    }

private:
    // 클래스 owner의 엔진 재정의·interface 구현 항목 at의 규칙이다(형식 21 — ScriptRuntime 41장
    // 33.8.2): owner·function은 0이 아니고(엔진 ID는 발급 대기가 없다), body는 그 클래스의
    // 메서드(이름 `<클래스>.`로 시작)이며 Interface만 NoBytecodeIndex(물려받은 구현)일 수 있고,
    // 같은 클래스 안에서 function은 종류와 상관없이 하나다(e10-D12 — Override와 Interface가 같은
    // ID를 갖지 않는다). descriptor는 문자열 표 안이다(Override 형식 22 — 44장 33.10.2 d-D3a,
    // Interface 형식 23 — 45장 33.11 e-D1). member는 Interface면 문자열 표 안, Override면
    // NoBytecodeIndex다(형식 23).
    bool ValidClassNative(const BytecodeClass& owner, uint32 at) const noexcept {
        const BytecodeClassNative& native = module_.classNatives[at];
        if (native.kind >= BytecodeClassNativeKind::Count || native.owner.IsZero() ||
            native.function.IsZero()) {
            return false;
        }

        if (native.descriptor >= module_.stringOffsets.Size() ||
            (native.kind == BytecodeClassNativeKind::Override
                 ? native.member != NoBytecodeIndex
                 : native.member >= module_.stringOffsets.Size())) {
            return false;
        }

        if (native.body == NoBytecodeIndex) {
            if (native.kind != BytecodeClassNativeKind::Interface) {
                return false;
            }
        } else if (!IsMethodOf(owner, native.body)) {
            return false;
        }

        for (uint32 before = owner.firstNative; before < at; ++before) {
            const BytecodeStableId& other = module_.classNatives[before].function;
            if (other.high == native.function.high && other.low == native.function.low) {
                return false;
            }
        }

        return true;
    }

    // function이 owner의 메서드(이름 `<클래스>.`로 시작)인지다. 같은 접두를 가진 초기화·hook·
    // handler 본문은 메서드가 아니다. owner의 hook·handler 범위는 부르는 쪽이 먼저 봤다.
    bool IsMethodOf(const BytecodeClass& owner, uint32 function) const noexcept {
        if (function >= module_.functions.Size() || function == owner.initializer) {
            return false;
        }

        const StringView className = module_.String(owner.name);
        const StringView name = module_.String(module_.functions[function].name);
        if (name.ByteCount() <= className.ByteCount() + 1 ||
            StringView(name.Data(), className.ByteCount()) != className ||
            name.Data()[className.ByteCount()] != '.') {
            return false;
        }

        for (uint32 hook = owner.firstHook; hook < owner.firstHook + owner.hookCount; ++hook) {
            if (module_.hooks[hook].function == function) {
                return false;
            }
        }

        for (uint32 handler = owner.firstHandler; handler < owner.firstHandler + owner.handlerCount;
             ++handler) {
            if (module_.handlers[handler].function == function) {
                return false;
            }
        }

        return true;
    }

    // 복제 필드 표(형식 27 — ScriptRuntime 56장 7b-D5)다: owner 다음 필드 번호 오름차순(중복
    // 없음)이고, `@net` bit가 있는 클래스 필드·선언 struct 멤버와 하나씩 짝이 맞는다. 항목마다 그
    // bit를 보므로 수까지 같으면 짝이 맞는 것이다.
    bool ValidNetFields() const noexcept {
        for (usize at = 0; at < module_.netFields.Size(); ++at) {
            const BytecodeNetField& net = module_.netFields[at];
            const BytecodeNetField* last = at > 0 ? &module_.netFields[at - 1] : nullptr;
            if (last != nullptr &&
                (static_cast<uint8>(last->owner) > static_cast<uint8>(net.owner) ||
                 (last->owner == net.owner && last->field >= net.field))) {
                return false;
            }

            if (!ValidNetField(net)) {
                return false;
            }
        }

        usize marked = 0;
        for (const BytecodeTypeField& field : module_.classFields) {
            marked += (field.attributes & BytecodeFieldNet) != 0 ? 1 : 0;
        }

        for (const BytecodeType& type : module_.types) {
            if (type.kind != BytecodeTypeKind::Struct || (type.flags & BytecodeTypeDeclared) == 0) {
                continue;
            }

            for (uint32 at = type.firstField; at < type.firstField + type.fieldCount; ++at) {
                marked += (module_.typeFields[at].attributes & BytecodeFieldNet) != 0 ? 1 : 0;
            }
        }

        return marked == module_.netFields.Size();
    }

    // RPC 표(형식 29 — ScriptRuntime 58장 rp-D11)다: 클래스 번호, 함수 번호 오름차순(중복
    // 없음)이다.
    bool ValidRpcs() const noexcept {
        for (usize at = 0; at < module_.rpcs.Size(); ++at) {
            const BytecodeRpc& rpc = module_.rpcs[at];
            const BytecodeRpc* last = at > 0 ? &module_.rpcs[at - 1] : nullptr;
            if (last != nullptr &&
                (last->classIndex > rpc.classIndex ||
                 (last->classIndex == rpc.classIndex && last->function >= rpc.function))) {
                return false;
            }

            if (!ValidRpc(rpc)) {
                return false;
            }
        }

        return true;
    }

    // RPC 항목 하나의 규칙이다. 컴파일러의 `@rpc` 인자 검사와 같다.
    bool ValidRpc(const BytecodeRpc& rpc) const noexcept {
        constexpr uint32 ScalarBank = static_cast<uint32>(BytecodeBank::Scalar);
        constexpr uint32 RefBank = static_cast<uint32>(BytecodeBank::Ref);
        constexpr uint32 WordBits = 64;
        if (rpc.classIndex >= module_.classes.Size() || rpc.target >= BytecodeRpcTarget::Count ||
            (rpc.flags & ~BytecodeRpcFlagMask) != 0 ||
            !IsMethodOf(module_.classes[rpc.classIndex], rpc.function) ||
            rpc.signature >= module_.stringOffsets.Size()) {
            return false;
        }

        // 본문은 this와 매개변수를 받고 돌려주는 값이 없다. 정지하지 않는다.
        const BytecodeFunction& body = module_.functions[rpc.function];
        if (body.returnSlots != 0 || body.awaitCount != 0 || body.parameters[RefBank] == 0 ||
            body.parameters[ScalarBank] > BytecodeFrameSlots ||
            body.parameters[RefBank] > BytecodeFrameSlots) {
            return false;
        }

        for (uint32 at = body.parameters[RefBank] - 1u; at < BytecodeFrameSlots; ++at) {
            if (((rpc.requiredRefs[at / WordBits] >> (at % WordBits)) & 1u) != 0) {
                return false;
            }
        }

        const bool server = rpc.target == BytecodeRpcTarget::Server;
        const bool limited = rpc.rateLimit != 0.0;
        const bool checks = rpc.validator != NoBytecodeIndex;
        if ((rpc.flags & BytecodeRpcSkipOwner) != 0 &&
            rpc.target != BytecodeRpcTarget::AllClients) {
            return false;
        }

        return (server || (!limited && !checks)) &&
               (!limited || (math::IsFinite(rpc.rateLimit) && rpc.rateLimit > 0.0)) &&
               (limited || rpc.burst == 0) && rpc.burst <= uint32(NumericLimits<int32>::Max()) &&
               (!checks || (rpc.validator < module_.stringOffsets.Size() &&
                            IsAsciiIdentifier(module_.String(rpc.validator))));
    }

    // 복제 필드 항목 하나의 규칙이다. 컴파일러의 `@net` 인자 검사와 같다(7b-D1·D2·D10).
    bool ValidNetField(const BytecodeNetField& net) const noexcept {
        const bool member = net.owner == BytecodeEditOwner::StructMember;
        if (net.owner >= BytecodeEditOwner::Count || net.condition >= BytecodeNetCondition::Count ||
            net.rangeKind >= BytecodeEditNumberKind::Count ||
            (net.flags & ~BytecodeNetFlagMask) != 0 ||
            (member ? !DeclaredStructMember(net.field) : net.field >= module_.classFields.Size())) {
            return false;
        }

        const BytecodeTypeField& field =
            member ? module_.typeFields[net.field] : module_.classFields[net.field];
        if ((field.attributes & BytecodeFieldNet) == 0 ||
            field.type >= module_.stringOffsets.Size()) {
            return false;
        }

        const bool predicted = (net.flags & BytecodeNetPredicted) != 0;
        const bool ranged = (net.flags & BytecodeNetRange) != 0;
        const bool grouped = net.group != NoBytecodeIndex;
        if (grouped && (net.group >= module_.stringOffsets.Size() ||
                        !IsAsciiIdentifier(module_.String(net.group)))) {
            return false;
        }

        if (predicted && (grouped || (net.condition != BytecodeNetCondition::None &&
                                      net.condition != BytecodeNetCondition::OwnerOnly))) {
            return false;
        }

        if (member &&
            (predicted || grouped || net.condition != BytecodeNetCondition::None ||
             (!ranged && net.precision == 0.0 && net.maxCount == 0 && net.maxElementBytes == 0))) {
            return false;
        }

        // `T?`는 `T`의 규칙이다.
        StringView type = module_.String(field.type);
        if (type.EndsWith("?")) {
            type = StringView(type.Data(), type.ByteCount() - 1);
        }

        return ValidNetNumber(net, type, ranged) && ValidNetLimits(net, type);
    }

    static bool ValidNetNumber(const BytecodeNetField& net, StringView type, bool ranged) noexcept {
        BytecodeEditNumberKind kind = BytecodeEditNumberKind::Count;
        uint32 bits = 0;
        const bool number = EditRangeFieldShape(type, kind, bits);
        const bool real = number && kind == BytecodeEditNumberKind::Float;
        if (!math::IsFinite(net.precision) || net.precision < 0.0 ||
            (net.precision != 0.0 && !real && type != "vec3")) {
            return false;
        }

        if (!ranged) {
            return net.rangeKind == BytecodeEditNumberKind::Int && net.min == 0 && net.max == 0;
        }

        if (!number || kind != net.rangeKind || !EditRangeValueFits(kind, bits, net.min) ||
            !EditRangeValueFits(kind, bits, net.max)) {
            return false;
        }

        switch (kind) {
        case BytecodeEditNumberKind::Int:
            return static_cast<int64>(net.min) < static_cast<int64>(net.max);
        case BytecodeEditNumberKind::UInt:
            return net.min < net.max;
        default:
            return BytecodeNetRangeFits(platform::BitCast<double>(net.min),
                                        platform::BitCast<double>(net.max), net.precision);
        }
    }

    static bool ValidNetLimits(const BytecodeNetField& net, StringView type) noexcept {
        const BytecodeNetContainer kind = BytecodeNetContainerOf(type);
        const bool map = type.StartsWith("Map<") || kind == BytecodeNetContainer::Map;
        const bool container = map || kind != BytecodeNetContainer::None ||
                               type.StartsWith("Array<") || type.StartsWith("Set<");
        const bool holdsText =
            container &&
            (type.EndsWith("<string>") ||
             (map && (type.StartsWith("Map<string, ") || type.StartsWith("NetMap<string, ") ||
                      type.EndsWith(", string>"))));
        return net.maxCount <= BytecodeNetMaxCount && net.maxElementBytes <= BytecodeNetMaxCount &&
               (net.maxCount == 0 || container || type == "string") &&
               (net.maxElementBytes == 0 || holdsText);
    }

    // 원소 이벤트 handler의 규칙이다(형식 28 — ScriptRuntime 56장 7b-D27). 부르는 쪽이 문자열·참조
    // 번호를 봤다. 다른 모듈의 필드는 LinkImports가, 엔진 필드는 LinkModule이 거부한다.
    bool ValidElementHandler(const BytecodeHandler& handler) const noexcept {
        if (handler.element == BytecodeElementEvent::None) {
            return true;
        }

        if (handler.element >= BytecodeElementEvent::Count || handler.eventRef != NoBytecodeIndex ||
            handler.awaits != 0 || handler.reentry != BytecodeReentry::None ||
            handler.pathCount == 0 ||
            module_.String(handler.event) !=
                StringView(BytecodeElementEventName(handler.element))) {
            return false;
        }

        const BytecodeRef& watched =
            module_.refs[module_.handlerPaths[handler.firstPath + handler.pathCount - 1]];
        if (watched.kind != BytecodeRefKind::Field) {
            return false;
        }

        const StringView name = module_.String(watched.name);
        for (const BytecodeClass& owner : module_.classes) {
            const StringView className = module_.String(owner.name);
            for (uint32 at = owner.firstField; at < owner.firstField + owner.fieldCount; ++at) {
                const BytecodeTypeField& field = module_.classFields[at];
                const StringView fieldName = module_.String(field.name);
                if (name.ByteCount() != className.ByteCount() + 1 + fieldName.ByteCount() ||
                    !name.StartsWith(className) || name.Data()[className.ByteCount()] != '.' ||
                    !name.EndsWith(fieldName)) {
                    continue;
                }

                return BytecodeHasElementEvent(module_.String(field.type), handler.element);
            }
        }

        return true;
    }

    // `@editorButton` 항목 하나의 규칙이다(순서와 ID 중복은 부르는 쪽이 본다). 돌려주는 값의 모양은
    // 없음이거나 `Result<void>`(Scalar 1 slot)다.
    bool ValidEditorButton(const BytecodeEditorButton& button) const noexcept {
        if (button.classIndex >= module_.classes.Size() ||
            !IsMethodOf(module_.classes[button.classIndex], button.function)) {
            return false;
        }

        const BytecodeFunction& function = module_.functions[button.function];
        const bool returns = function.returnSlots == 0 ||
                             (function.returnSlots == 1 &&
                              function.returnBank == static_cast<uint8>(BytecodeBank::Scalar));
        return returns && function.awaitCount == 0 &&
               function.parameters[static_cast<uint32>(BytecodeBank::Scalar)] == 0 &&
               function.parameters[static_cast<uint32>(BytecodeBank::Ref)] == 1 &&
               function.parameters[static_cast<uint32>(BytecodeBank::Buf)] == 0;
    }

    // `@edit` 범위 항목 하나의 규칙이다(순서는 부르는 쪽이 본다).
    bool ValidEditRange(const BytecodeEditRange& range) const noexcept {
        if (range.flags == 0 || (range.flags & ~BytecodeEditRangeMask) != 0 ||
            range.owner >= BytecodeEditOwner::Count ||
            range.kind >= BytecodeEditNumberKind::Count) {
            return false;
        }

        const bool minSet = (range.flags & BytecodeEditMinSet) != 0;
        const bool maxSet = (range.flags & BytecodeEditMaxSet) != 0;
        if ((!minSet && range.min != 0) || (!maxSet && range.max != 0)) {
            return false;
        }

        if (range.owner == BytecodeEditOwner::ClassField ? range.field >= module_.classFields.Size()
                                                         : !DeclaredStructMember(range.field)) {
            return false;
        }

        // 필드는 `@edit`이고 숫자 타입이며 종류가 같고, 쓴 값은 그 타입에 든다.
        const BytecodeTypeField& field = range.owner == BytecodeEditOwner::ClassField
                                             ? module_.classFields[range.field]
                                             : module_.typeFields[range.field];
        BytecodeEditNumberKind fieldKind = BytecodeEditNumberKind::Count;
        uint32 bits = 0;
        if ((field.attributes & BytecodeFieldEdit) == 0 ||
            field.type >= module_.stringOffsets.Size() ||
            !EditRangeFieldShape(module_.String(field.type), fieldKind, bits) ||
            fieldKind != range.kind ||
            (minSet && !EditRangeValueFits(range.kind, bits, range.min)) ||
            (maxSet && !EditRangeValueFits(range.kind, bits, range.max))) {
            return false;
        }

        switch (range.kind) {
        case BytecodeEditNumberKind::Int:
            return !(minSet && maxSet) ||
                   static_cast<int64>(range.min) <= static_cast<int64>(range.max);
        case BytecodeEditNumberKind::UInt:
            return !(minSet && maxSet) || range.min <= range.max;
        default:
            return !(minSet && maxSet) ||
                   platform::BitCast<double>(range.min) <= platform::BitCast<double>(range.max);
        }
    }

    // typeFields 번호가 이 모듈이 선언한 struct의 멤버인지다.
    bool DeclaredStructMember(uint32 field) const noexcept {
        for (const BytecodeType& type : module_.types) {
            if (field >= type.firstField && field - type.firstField < type.fieldCount) {
                return type.kind == BytecodeTypeKind::Struct &&
                       (type.flags & BytecodeTypeDeclared) != 0;
            }
        }

        return false;
    }

    // `@cvar` 항목 하나의 규칙이다(필드 대응은 부르는 쪽이 본다).
    bool ValidCVar(const BytecodeCVar& cvar, usize strings) const noexcept {
        if (cvar.classIndex >= module_.classes.Size() || cvar.name >= strings ||
            cvar.help >= strings || module_.String(cvar.name).IsEmpty() ||
            module_.String(cvar.help).IsEmpty() ||
            (cvar.rangeFlags & ~BytecodeCVarRangeMask) != 0) {
            return false;
        }

        const BytecodeClass& owner = module_.classes[cvar.classIndex];
        if (cvar.field < owner.firstField || cvar.field >= owner.firstField + owner.fieldCount) {
            return false;
        }

        const bool numeric =
            cvar.kind == BytecodeCVarKind::Int || cvar.kind == BytecodeCVarKind::Float;
        const bool minSet = (cvar.rangeFlags & BytecodeCVarMinSet) != 0;
        const bool maxSet = (cvar.rangeFlags & BytecodeCVarMaxSet) != 0;
        if ((cvar.rangeFlags != 0 && !numeric) || (!minSet && cvar.min != 0.0) ||
            (!maxSet && cvar.max != 0.0) || (minSet && !math::IsFinite(cvar.min)) ||
            (maxSet && !math::IsFinite(cvar.max)) || (minSet && maxSet && cvar.min > cvar.max)) {
            return false;
        }

        switch (cvar.kind) {
        case BytecodeCVarKind::Bool:
            return cvar.defaultValue <= 1;
        case BytecodeCVarKind::Float:
            return math::IsFinite(platform::BitCast<double>(cvar.defaultValue));
        case BytecodeCVarKind::String:
            return cvar.defaultValue < strings;
        default:
            return true;
        }
    }

    static bool SameId(const BytecodeStableId& left, const BytecodeStableId& right) noexcept {
        return !left.IsZero() && left.high == right.high && left.low == right.low;
    }

    // 클래스 하나의 안정 ID를 차례로(클래스, 필드, 이벤트) visit에 넘긴다. visit가 false면 멈추고
    // false를 돌려준다.
    template <typename Visit>
    bool EachStableId(const BytecodeClass& owner, Visit&& visit) const noexcept {
        if (!visit(owner.id)) {
            return false;
        }

        for (uint32 at = owner.firstField; at < owner.firstField + owner.fieldCount; ++at) {
            if (!visit(module_.classFields[at].id)) {
                return false;
            }
        }

        for (uint32 at = owner.firstEvent; at < owner.firstEvent + owner.eventCount; ++at) {
            if (!visit(module_.events[at].id)) {
                return false;
            }
        }

        return true;
    }

    // index 클래스의 0이 아닌 ID(클래스·필드·이벤트 — 형식 8·15)가 앞선 클래스의 ID와도, 같은
    // 클래스의 앞선 ID와도 겹치지 않는지다.
    bool UniqueStableIds(uint32 index) const noexcept {
        const BytecodeClass& entry = module_.classes[index];
        usize position = 0;
        return EachStableId(entry, [&](const BytecodeStableId& id) noexcept {
            const usize mine = position++;
            if (id.IsZero()) {
                return true;
            }

            auto differs = [&](const BytecodeStableId& other) noexcept {
                return !SameId(id, other);
            };
            for (uint32 before = 0; before < index; ++before) {
                if (!EachStableId(module_.classes[before], differs)) {
                    return false;
                }
            }

            usize seen = 0;
            return EachStableId(entry, [&](const BytecodeStableId& other) noexcept {
                return seen++ >= mine || !SameId(id, other);
            });
        });
    }

    BytecodeRejection Reject(BytecodeLoadError error, uint32 address = NoBytecodeIndex) noexcept {
        return BytecodeRejection{
            error, error == BytecodeLoadError::BadTable ? NoBytecodeIndex : function_, address};
    }

    bool Register(OperandBank bank, uint32 number, uint32 count = 1) const noexcept {
        if (bank == OperandBank::None) {
            return true;
        }

        const uint32 index = static_cast<uint32>(bank) - 1;
        return number + count <= frame_[index];
    }

    bool Ref(uint32 index, BytecodeRefKind kind) const noexcept {
        return index < module_.refs.Size() && module_.refs[index].kind == kind;
    }

    bool CallRef(Opcode op, uint32 index) const noexcept {
        if (index >= module_.refs.Size()) {
            return false;
        }

        const BytecodeRefKind kind = module_.refs[index].kind;
        switch (op) {
        case Opcode::Call:
        case Opcode::CallW:
        case Opcode::CallD:
            return kind == BytecodeRefKind::Function || kind == BytecodeRefKind::ImportedFunction;
        case Opcode::CallV:
            return kind == BytecodeRefKind::VirtualFunction;
        case Opcode::CallN:
            return kind == BytecodeRefKind::NativeFunction ||
                   kind == BytecodeRefKind::NativeBaseFunction;
        case Opcode::CallL:
            return kind == BytecodeRefKind::LanguageFunction;
        case Opcode::CallRpc:
            return kind == BytecodeRefKind::RpcFunction;
        default:
            return kind == BytecodeRefKind::Event;
        }
    }

    bool Marker(uint32 marker) const noexcept {
        // Ref·Buf 묶음은 slot 하나다(값 하나 — VM은 그 자리를 하나의 handle·버퍼로 다룬다).
        const uint32 valueBank = (marker >> 5) & 0x3;
        const uint32 keyBank = (marker >> 13) & 0x3;
        const uint32 valueSlots = marker & 0x1F;
        const uint32 keySlots = (marker >> 8) & 0x1F;
        return valueBank < BytecodeBankCount && keyBank < BytecodeBankCount &&
               valueSlots <= MaxMarkerSlots && keySlots <= MaxMarkerSlots &&
               (valueBank == 0 || valueSlots <= 1) && (keyBank == 0 || keySlots <= 1) &&
               (marker >> 15) == 0;
    }

    BytecodeRejection Function(const BytecodeFunction& function) noexcept {
        if (function.name >= module_.stringOffsets.Size() ||
            usize(function.firstWord) + function.wordCount > module_.words.Size() ||
            function.wordCount == 0 || function.wordCount > MaxFunctionWords ||
            usize(function.firstSwitch) + function.switchCount > module_.switches.Size() ||
            usize(function.firstAwait) + function.awaitCount > module_.awaits.Size() ||
            function.returnBank >= BytecodeBankCount || function.returnSlots > MaxMarkerSlots ||
            function.firstLine > function.lastLine ||
            (function.firstLine == 0 && function.lastLine != 0) ||
            (function.heldCount != 0 &&
             (function.heldFirst < function.parameters[1] ||
              (function.returnBank == static_cast<uint8>(BytecodeBank::Ref) &&
               function.heldFirst < function.returnSlots) ||
              uint32(function.heldFirst) + function.heldCount > function.registers[1]))) {
            return Reject(BytecodeLoadError::BadFunction);
        }

        for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
            if (function.parameters[bank] > function.registers[bank] ||
                function.registers[bank] > function.frame[bank] ||
                function.frame[bank] > MaxBankRegisters) {
                return Reject(BytecodeLoadError::BadFunction);
            }

            frame_[bank] = function.frame[bank];
        }

        // 반환 값은 frame 0번부터 돌려준다.
        if (function.returnSlots > function.frame[function.returnBank]) {
            return Reject(BytecodeLoadError::BadFunction);
        }

        current_ = &function;

        // 명령 시작 표(EXTRA 단어는 시작이 아니다).
        const uint32* words = module_.words.Data() + function.firstWord;
        for (uint64& bits : starts_) {
            bits = 0;
        }

        for (uint64& bits : awaited_) {
            bits = 0;
        }

        uint32 last = 0;
        for (uint32 address = 0; address < function.wordCount; ++address) {
            const uint32 op = words[address] & 0xFF;
            if (op >= static_cast<uint32>(Opcode::Count) ||
                static_cast<Opcode>(op) == Opcode::Extra) {
                return Reject(BytecodeLoadError::BadOpcode, address);
            }

            starts_[address / StartBits] |= uint64(1) << (address % StartBits);
            last = address;
            if (InfoOf(static_cast<Opcode>(op)).extra) {
                if (address + 1 >= function.wordCount ||
                    DecodeOpcode(words[address + 1]) != Opcode::Extra) {
                    return Reject(BytecodeLoadError::BadOpcode, address);
                }

                ++address;
            }
        }

        if (!IsTerminatorOpcode(DecodeOpcode(words[last]))) {
            return Reject(BytecodeLoadError::BadEnd, last);
        }

        auto target = [&](int64 address) noexcept {
            return address >= 0 && address < function.wordCount && IsStart(address);
        };

        // await 표: 주소마다 AWAIT·AWAITEV 시작이고 한 번만 나온다(생존 구간은 할당 수 안).
        for (uint32 index = function.firstAwait; index < function.firstAwait + function.awaitCount;
             ++index) {
            const BytecodeAwaitPoint& point = module_.awaits[index];
            if (!target(point.address) || DecodeOpcode(words[point.address]) != Opcode::Await ||
                IsAwaited(point.address)) {
                return Reject(BytecodeLoadError::BadBranch, point.address);
            }

            awaited_[point.address / StartBits] |= uint64(1) << (point.address % StartBits);
            for (uint32 at = point.firstLive; at < point.firstLive + point.liveCount; ++at) {
                const BytecodeLiveRange& range = module_.liveRanges[at];
                if (static_cast<uint32>(range.bank) >= BytecodeBankCount ||
                    range.first + range.count >
                        function.registers[static_cast<uint32>(range.bank)]) {
                    return Reject(BytecodeLoadError::BadRegister, point.address);
                }
            }
        }

        for (uint32 address = 0; address < function.wordCount; ++address) {
            const uint32 word = words[address];
            const OpcodeInfo& info = InfoOf(DecodeOpcode(word));
            const uint32 extra = info.extra ? words[address + 1] : 0;
            if (const BytecodeLoadError error = Instruction(info, word, extra, address, target);
                error != BytecodeLoadError::None) {
                return Reject(error, address);
            }

            // 정지 명령은 모두 await 표에 있어야 한다(정지 중 보존할 레지스터).
            if (info.op == Opcode::Await && !IsAwaited(address)) {
                return Reject(BytecodeLoadError::BadBranch, address);
            }

            address += info.extra ? 1 : 0;
        }

        for (uint32 index = function.firstSwitch;
             index < function.firstSwitch + function.switchCount; ++index) {
            const BytecodeSwitchTable& table = module_.switches[index];
            if (!target(table.defaultTarget)) {
                return Reject(BytecodeLoadError::BadBranch);
            }

            for (uint32 at = table.firstCase; at < table.firstCase + table.caseCount; ++at) {
                if (!target(module_.cases[at].target)) {
                    return Reject(BytecodeLoadError::BadBranch);
                }
            }
        }

        return BytecodeRejection{};
    }

    // 피연산자가 A·B인 명령 가운데 C에 slot 수를 적는 것이다(필드 명령·TOSTR).
    static bool CountsInC(Opcode op) noexcept {
        return op == Opcode::ToStr || (op >= Opcode::GetFS && op <= Opcode::SetSFB);
    }

    // 호출 창(frame의 할당 수 위)에 bank마다 count slot이 들어가는지다.
    bool Window(uint32 bank, uint32 count) const noexcept {
        return current_->registers[bank] + count <= current_->frame[bank];
    }

    // bank 번호(0–2)로 본 레지스터 묶음이 frame 안인지다. 묶음 slot 수가 0이면 거부한다.
    bool Tuple(uint32 bank, uint32 first, uint32 slots) const noexcept {
        return bank < BytecodeBankCount && slots >= 1 && slots <= MaxMarkerSlots &&
               first + slots <= frame_[bank];
    }

    // NEWLIT 인자 표(`이름=bank 글자[종류];…`)의 항목 수와 bank별 수다. 종류는 소문자·숫자 낱말이다
    // (`Loc`의 값 종류 — host가 읽는다, ScriptRuntime 23.2절 b-D3). 형식이 틀리면 false.
    bool LiteralArguments(uint32 arguments, uint32 (&perBank)[BytecodeBankCount],
                          uint32& count) const noexcept {
        for (uint32& value : perBank) {
            value = 0;
        }

        count = 0;
        if (arguments == NoBytecodeIndex) {
            return true;
        }

        const StringView text = module_.String(arguments);
        usize at = 0;
        while (at < text.ByteCount()) {
            usize equals = at;
            while (equals < text.ByteCount() && text.Data()[equals] != '=') {
                ++equals;
            }

            if (equals == at || equals + 1 >= text.ByteCount()) {
                return false;
            }

            const char letter = text.Data()[equals + 1];
            const uint32 bank = letter == 's' ? 0 : letter == 'r' ? 1 : letter == 'b' ? 2 : 3;
            if (bank >= BytecodeBankCount) {
                return false;
            }

            ++perBank[bank];
            ++count;
            at = equals + 2;
            while (at < text.ByteCount() && text.Data()[at] != ';') {
                const char kind = text.Data()[at];
                if (static_cast<uint8>(kind - 'a') > 25 && static_cast<uint8>(kind - '0') > 9) {
                    return false;
                }

                ++at;
            }

            if (at < text.ByteCount()) {
                if (text.Data()[at] != ';') {
                    return false;
                }

                ++at;
            }
        }

        return true;
    }

    template <typename Target>
    BytecodeLoadError Instruction(const OpcodeInfo& info, uint32 word, uint32 extra, uint32 address,
                                  Target&& target) noexcept {
        const uint32 a = DecodeA(word);
        const uint32 b = DecodeB(word);
        const uint32 c = DecodeC(word);
        const uint32 bx = DecodeBx(word);
        const uint32 ax = DecodeAx(extra);
        const int64 next = static_cast<int64>(address) + 1;
        constexpr uint32 S = 0;
        constexpr uint32 R = 1;
        constexpr uint32 B = 2;
        auto bankOf = [](OperandBank bank) noexcept { return static_cast<uint32>(bank) - 1; };
        auto ok = [](bool condition, BytecodeLoadError error) noexcept {
            return condition ? BytecodeLoadError::None : error;
        };
        // 쓰지 않는 칸은 0이다. VM은 산술 명령을 한 모양으로 읽는다(부호 바꾸기도 C 레지스터를
        // 읽는다).
        if ((info.form == OperandForm::A && (b != 0 || c != 0)) ||
            (info.form == OperandForm::AB && c != 0 && !CountsInC(info.op))) {
            return BytecodeLoadError::BadOperand;
        }

        switch (info.op) {
        case Opcode::LoadK:
            return !Tuple(S, a, 1)                ? BytecodeLoadError::BadRegister
                   : bx >= module_.scalars.Size() ? BytecodeLoadError::BadConstant
                                                  : BytecodeLoadError::None;
        case Opcode::LoadStr:
            return !Tuple(B, a, 1)                      ? BytecodeLoadError::BadRegister
                   : bx >= module_.stringOffsets.Size() ? BytecodeLoadError::BadConstant
                                                        : BytecodeLoadError::None;
        case Opcode::Jmp:
            return a != 0                           ? BytecodeLoadError::BadOperand
                   : target(next + DecodeSBx(word)) ? BytecodeLoadError::None
                                                    : BytecodeLoadError::BadBranch;
        case Opcode::Brt:
        case Opcode::Brf:
            return !Tuple(S, a, 1)                   ? BytecodeLoadError::BadRegister
                   : !target(next + DecodeSBx(word)) ? BytecodeLoadError::BadBranch
                                                     : BytecodeLoadError::None;
        case Opcode::Switch:
            return !Tuple(S, a, 1) ? BytecodeLoadError::BadRegister
                   : bx < current_->firstSwitch ||
                           bx >= current_->firstSwitch + current_->switchCount
                       ? BytecodeLoadError::BadBranch
                       : BytecodeLoadError::None;
        case Opcode::Ret:
            // 반환 모양은 함수 표와 같다(값 없음은 A·B·C 모두 0).
            if (b == 0) {
                return ok(a == 0 && c == 0 && current_->returnSlots == 0,
                          BytecodeLoadError::BadOperand);
            }

            return b != current_->returnSlots || c != current_->returnBank
                       ? BytecodeLoadError::BadOperand
                       : ok(Tuple(c, a, b), BytecodeLoadError::BadRegister);
        case Opcode::RetErrS:
            return current_->returnSlots == 0 || b == 0
                       ? BytecodeLoadError::BadOperand
                       : ok(Tuple(S, a, b), BytecodeLoadError::BadRegister);
        case Opcode::RetErrB:
            return current_->returnSlots == 0 ? BytecodeLoadError::BadOperand
                                              : ok(Tuple(B, a, 1), BytecodeLoadError::BadRegister);
        case Opcode::EndExecS:
            return b == 0 ? BytecodeLoadError::BadOperand
                          : ok(Tuple(S, a, b), BytecodeLoadError::BadRegister);
        case Opcode::EndExecB:
            return ok(Tuple(B, a, 1), BytecodeLoadError::BadRegister);
        case Opcode::Conv: {
            // 숫자 타입 사이의 변환만이다(I8…F64).
            const uint32 from = c >> 4;
            const uint32 to = c & 0xF;
            const bool numeric = from >= static_cast<uint32>(ScalarKind::I8) &&
                                 from <= static_cast<uint32>(ScalarKind::F64) &&
                                 to >= static_cast<uint32>(ScalarKind::I8) &&
                                 to <= static_cast<uint32>(ScalarKind::F64);
            return !numeric ? BytecodeLoadError::BadOperand
                            : ok(Tuple(S, a, 1) && Tuple(S, b, 1), BytecodeLoadError::BadRegister);
        }
        case Opcode::GetCtx:
            return !Tuple(R, a, 1)                      ? BytecodeLoadError::BadRegister
                   : !Ref(bx, BytecodeRefKind::Context) ? BytecodeLoadError::BadReference
                                                        : BytecodeLoadError::None;
        case Opcode::NewS:
            // TYPE이 있으면 struct여야 한다(배치로 0·null 버퍼를 만든다). 엔진 struct·TagSet은
            // TYPE이 없다(host 배치 — LC5d, VM은 그때까지 ContractViolation).
            return !Tuple(B, a, 1)                   ? BytecodeLoadError::BadRegister
                   : !Ref(bx, BytecodeRefKind::Type) ? BytecodeLoadError::BadReference
                   : module_.refs[bx].detail != NoBytecodeIndex &&
                           module_.types[module_.refs[bx].detail].kind != BytecodeTypeKind::Struct
                       ? BytecodeLoadError::BadReference
                       : BytecodeLoadError::None;
        case Opcode::NewC:
        case Opcode::NewA:
        case Opcode::NewSet:
        case Opcode::NewM:
        case Opcode::NewNa:
            return !Tuple(bankOf(info.a), a, 1)      ? BytecodeLoadError::BadRegister
                   : !Ref(bx, BytecodeRefKind::Type) ? BytecodeLoadError::BadReference
                                                     : BytecodeLoadError::None;
        case Opcode::Call:
        case Opcode::CallW:
        case Opcode::CallD:
        case Opcode::CallV:
        case Opcode::CallN:
        case Opcode::CallL:
        case Opcode::CallRpc:
        case Opcode::Emit: {
            if (a != 0) {
                return BytecodeLoadError::BadOperand;
            }

            if (!CallRef(info.op, bx)) {
                return BytecodeLoadError::BadReference;
            }

            // 수신자·대상이 있는 호출은 Ref 창 0번이 있어야 한다. 같은 모듈 함수는 그 매개변수가
            // 창에 들어가야 한다.
            // CALLW는 하위 대기 handle을 Ref 창 0번에 둔다(LC6c2 리뷰 B4).
            // CALLD는 this를 Ref 창 0번에 둔다(dl-D5).
            if ((info.op == Opcode::Emit || info.op == Opcode::CallV || info.op == Opcode::CallW ||
                 info.op == Opcode::CallD) &&
                !Window(R, 1)) {
                return BytecodeLoadError::BadRegister;
            }

            const BytecodeRef& ref = module_.refs[bx];
            if (ref.kind == BytecodeRefKind::Function) {
                const BytecodeFunction& callee = module_.functions[ref.detail];
                // 떼어 낸 실행의 대상은 결과가 없고 this(Ref 0번)가 있다(dl-D5).
                if (info.op == Opcode::CallD &&
                    (callee.returnSlots != 0 ||
                     callee.parameters[static_cast<uint32>(BytecodeBank::Ref)] == 0)) {
                    return BytecodeLoadError::BadReference;
                }

                for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
                    if (!Window(bank, callee.parameters[bank])) {
                        return BytecodeLoadError::BadRegister;
                    }
                }
            }

            return BytecodeLoadError::None;
        }
        case Opcode::Concat:
            return ok(Tuple(B, a, 1) && (c == 0 || Tuple(B, b, c)), BytecodeLoadError::BadRegister);
        case Opcode::EqN:
        case Opcode::NeN:
        case Opcode::EqNF:
        case Opcode::NeNF:
            return ax == 0 || ax > MaxMarkerSlots
                       ? BytecodeLoadError::BadOperand
                       : ok(Tuple(S, a, 1) && Tuple(S, b, ax) && Tuple(S, c, ax),
                            BytecodeLoadError::BadRegister);
        case Opcode::TryS:
            // 원본 Result 묶음 c slot(앞이 오류 코드), 결과 값 c - 1 slot.
            return !target(static_cast<int64>(address) + 2 + DecodeSAx(extra))
                       ? BytecodeLoadError::BadBranch
                   : c == 0 ? BytecodeLoadError::BadOperand
                            : ok(Tuple(S, b, c) && (c == 1 || Tuple(S, a, c - 1)),
                                 BytecodeLoadError::BadRegister);
        case Opcode::TryB:
            return !target(static_cast<int64>(address) + 2 + DecodeSAx(extra))
                       ? BytecodeLoadError::BadBranch
                   : (c >> 5) >= BytecodeBankCount || ((c >> 5) != 0 && (c & 0x1F) > 1)
                       ? BytecodeLoadError::BadOperand
                       : ok(Tuple(B, b, 1) && ((c & 0x1F) == 0 || Tuple(c >> 5, a, c & 0x1F)),
                            BytecodeLoadError::BadRegister);
        case Opcode::MulQ:
        case Opcode::MulM: {
            const uint32 slots = info.op == Opcode::MulQ ? 4 : 16;
            return ok(Tuple(S, a, slots) && Tuple(S, b, slots) && Tuple(S, c, slots),
                      BytecodeLoadError::BadRegister);
        }
        case Opcode::GetFS:
        case Opcode::GetFR:
        case Opcode::GetFB:
        case Opcode::GetSFS:
        case Opcode::GetSFR:
        case Opcode::GetSFB:
        case Opcode::SetFS:
        case Opcode::SetFR:
        case Opcode::SetFB:
        case Opcode::SetSFS:
        case Opcode::SetSFR:
        case Opcode::SetSFB: {
            // C는 필드 값의 slot 수다(Ref·Buf 값은 1).
            const bool get = info.op <= Opcode::GetFB ||
                             (info.op >= Opcode::GetSFS && info.op <= Opcode::GetSFB);
            const bool structField = info.op >= Opcode::GetSFS;
            const uint32 valueBank = bankOf(get ? info.a : info.b);
            if (c == 0 || (valueBank != S && c != 1)) {
                return BytecodeLoadError::BadOperand;
            }

            // 자기 자신을 필드에 넣으면 순환이 된다(다른 레지스터에 있는 같은 버퍼는 참조가 둘이라
            // 복제된다 — 순환이 아니다).
            if (info.op == Opcode::SetSFB && a == b) {
                return BytecodeLoadError::BadOperand;
            }

            const bool registers = get ? Tuple(valueBank, a, c) && Tuple(bankOf(info.b), b, 1)
                                       : Tuple(bankOf(info.a), a, 1) && Tuple(valueBank, b, c);
            if (!registers) {
                return BytecodeLoadError::BadRegister;
            }

            if (!Ref(ax, structField ? BytecodeRefKind::StructField : BytecodeRefKind::Field)) {
                return BytecodeLoadError::BadReference;
            }

            // Sparks struct 필드는 TYPE 필드의 bank·slot 수와 맞아야 한다(엔진 struct 필드는 TYPE에
            // 없다 — 바인딩 검사, LC5d).
            if (structField && module_.refs[ax].detail != NoBytecodeIndex) {
                const BytecodeTypeField& field = module_.typeFields[module_.refs[ax].detail];
                if (field.bank != valueBank || field.slots != c) {
                    return BytecodeLoadError::BadOperand;
                }
            }

            return BytecodeLoadError::None;
        }
        case Opcode::WaitEv:
            return !Tuple(R, a, 1) || !Tuple(R, b, 1) ? BytecodeLoadError::BadRegister
                   : !Ref(ax, BytecodeRefKind::Event) ? BytecodeLoadError::BadReference
                                                      : BytecodeLoadError::None;
        case Opcode::Cast:
            return !Tuple(R, a, 1) || !Tuple(R, b, 1) ? BytecodeLoadError::BadRegister
                   : !Ref(ax, BytecodeRefKind::Type)  ? BytecodeLoadError::BadReference
                                                      : BytecodeLoadError::None;
        case Opcode::ToStr: {
            // 원본 묶음 C slot이 표시 종류와 맞아야 한다(스칼라 1, 수학 타입은 성분 수).
            constexpr uint32 VectorSlots[] = {2, 3, 4, 4, 3, 4, 10, 16};
            const uint32 display = ax >> 16;
            if (display > MaxDisplayKind || (display > static_cast<uint32>(ScalarKind::AssetHi) &&
                                             display < static_cast<uint32>(DisplayKind::Vec2))) {
                return BytecodeLoadError::BadOperand;
            }

            const uint32 expected =
                display >= static_cast<uint32>(DisplayKind::Vec2)
                    ? VectorSlots[display - static_cast<uint32>(DisplayKind::Vec2)]
                    : 1;
            if (c != expected ||
                (display != static_cast<uint32>(ScalarKind::Enum) && (ax & MaxBx) != 0)) {
                return BytecodeLoadError::BadOperand;
            }

            // enum 표시의 Type 참조는 TYPE이 있으면 enum이어야 한다(엔진 enum은 host 이름 표 —
            // LC5d).
            if (display == static_cast<uint32>(ScalarKind::Enum) &&
                (!Ref(ax & MaxBx, BytecodeRefKind::Type) ||
                 (module_.refs[ax & MaxBx].detail != NoBytecodeIndex &&
                  module_.types[module_.refs[ax & MaxBx].detail].kind != BytecodeTypeKind::Enum))) {
                return BytecodeLoadError::BadReference;
            }

            return ok(Tuple(B, a, 1) && Tuple(S, b, c), BytecodeLoadError::BadRegister);
        }
        case Opcode::NewLit: {
            const uint32 literal = ax & MaxBx;
            const uint32 count = (ax >> 16) & 0x3F;
            const uint32 bank = ax >> 22;
            if (!Ref(literal, BytecodeRefKind::Literal)) {
                return BytecodeLoadError::BadReference;
            }

            uint32 perBank[BytecodeBankCount] = {};
            uint32 entries = 0;
            if (bank >= BytecodeBankCount ||
                !LiteralArguments(module_.refs[literal].arguments, perBank, entries) ||
                entries != count) {
                return BytecodeLoadError::BadOperand;
            }

            for (uint32 at = 0; at < BytecodeBankCount; ++at) {
                if (!Window(at, perBank[at])) {
                    return BytecodeLoadError::BadRegister;
                }
            }

            return ok(Tuple(bank, a, 1), BytecodeLoadError::BadRegister);
        }
        case Opcode::GetE:
        case Opcode::SetE:
        case Opcode::GetKey:
        case Opcode::GetVal:
        case Opcode::Append:
        case Opcode::Put: {
            // 컨테이너 표지: 값(bank·slot)과 key(bank·slot). 쓰지 않는 bit는 0이다.
            if (!Marker(ax) || ((ax >> 7) & 1) != 0) {
                return BytecodeLoadError::BadOperand;
            }

            const uint32 valueBank = (ax >> 5) & 0x3;
            const uint32 valueSlots = ax & 0x1F;
            const uint32 keyBank = (ax >> 13) & 0x3;
            const uint32 keySlots = (ax >> 8) & 0x1F;
            // 자기 자신을 원소·key로 넣으면 순환이 된다(SETSF.B와 같다).
            const uint32 value = info.op == Opcode::Append ? b : c;
            const bool stores =
                info.op == Opcode::Append || info.op == Opcode::Put || info.op == Opcode::SetE;
            if (stores && ((valueBank == B && value == a) ||
                           (info.op != Opcode::Append && keyBank == B && b == a))) {
                return BytecodeLoadError::BadOperand;
            }

            bool registers = false;
            switch (info.op) {
            case Opcode::GetE:
                registers = Tuple(valueBank, a, valueSlots) && Tuple(B, b, 1) &&
                            Tuple(keyBank, c, keySlots);
                break;
            case Opcode::SetE:
            case Opcode::Put:
                registers = Tuple(B, a, 1) && Tuple(keyBank, b, keySlots) &&
                            Tuple(valueBank, c, valueSlots);
                break;
            case Opcode::Append:
                registers = Tuple(B, a, 1) && Tuple(valueBank, b, valueSlots);
                break;
            default: // GetKey·GetVal
                registers = Tuple(valueBank, a, valueSlots) && Tuple(B, b, 1) && Tuple(S, c, 1);
                break;
            }

            return ok(registers, BytecodeLoadError::BadRegister);
        }
        case Opcode::Await: {
            // EXTRA: 결과 bank << 8 | slot 수, bit 16은 "대기가 요청을 쥔다"(LC6d5).
            const uint32 resultBank = (ax >> 8) & 0xFF;
            const uint32 slots = ax & 0xFF;
            return resultBank >= BytecodeBankCount || slots > MaxMarkerSlots || (ax >> 17) != 0
                       ? BytecodeLoadError::BadOperand
                       : ok(Tuple(R, b, 1) && (slots == 0 || Tuple(resultBank, a, slots)),
                            BytecodeLoadError::BadRegister);
        }
        case Opcode::Ok: {
            const uint32 valueBank = ax >> 8;
            const uint32 slots = ax & 0xFF;
            return valueBank >= BytecodeBankCount || slots > MaxMarkerSlots ||
                           (valueBank != 0 && slots > 1)
                       ? BytecodeLoadError::BadOperand
                       : ok(Tuple(B, a, 1) && (slots == 0 || Tuple(valueBank, b, slots)),
                            BytecodeLoadError::BadRegister);
        }
        case Opcode::Fault:
            return BytecodeLoadError::None;
        case Opcode::Release: {
            // 유지 자원 지역 구간 안만(LC6d1 리뷰 — 손상된 모듈이 this 등을 멈추지 못하게).
            const BytecodeFunction& owner = module_.functions[function_];
            return a >= owner.heldFirst && a < uint32(owner.heldFirst) + owner.heldCount
                       ? BytecodeLoadError::None
                       : BytecodeLoadError::BadRegister;
        }
        default:
            break;
        }

        // 그 밖: 정해진 bank의 A·B·C 레지스터(slot 하나).
        const bool usesB = info.form == OperandForm::AB || info.form == OperandForm::ABC;
        const bool fits = (info.form == OperandForm::None || info.form == OperandForm::Ax ||
                           info.a == OperandBank::None || Tuple(bankOf(info.a), a, 1)) &&
                          (!usesB || info.b == OperandBank::None || Tuple(bankOf(info.b), b, 1)) &&
                          (info.form != OperandForm::ABC || info.c == OperandBank::None ||
                           Tuple(bankOf(info.c), c, 1));
        return ok(fits, BytecodeLoadError::BadRegister);
    }

    bool IsAwaited(int64 address) const noexcept {
        return (awaited_[address / StartBits] >> (address % StartBits)) & 1;
    }

    bool IsStart(int64 address) const noexcept {
        return (starts_[address / StartBits] >> (address % StartBits)) & 1;
    }

    static constexpr uint32 StartBits = 64;

    const BytecodeModule& module_;
    uint32 function_ = NoBytecodeIndex;
    uint32 frame_[BytecodeBankCount] = {};
    // 함수 명령 시작 표와 await 표에 있는 주소(비트 — 함수 하나는 MaxFunctionWords 단어까지).
    uint64 starts_[MaxFunctionWords / StartBits + 1] = {};
    uint64 awaited_[MaxFunctionWords / StartBits + 1] = {};
    const BytecodeFunction* current_ = nullptr;
};

} // namespace

Result<void> ReadBytecodeFile(Span<const uint8> bytes, BytecodeModule& out,
                              BytecodeRejection& rejection) noexcept {
    rejection = BytecodeRejection{};
    return FileReader(bytes, out, rejection).Read();
}

BytecodeRejection VerifyBytecode(const BytecodeModule& module) noexcept {
    return Verifier(module).Run();
}

} // namespace rocks::sparks
