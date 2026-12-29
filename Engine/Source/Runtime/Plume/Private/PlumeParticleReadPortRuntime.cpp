#include "PlumeLog.h"
#include "PlumeParticleReadChecks.h"
#include "PlumeParticleReadInstance.h"
#include "PlumeParticleReadPortNames.h"
#include "PlumeParticleReadPortRuntime.h"

#include <Base/PlacementNew.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Float16.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeEmitterBindingResolve.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEngineEmitterFrame.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeSimTarget.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeVm/PlumeVmExternal.h>

// ParticleRead 포트 실행 객체와 VM 함수다(Docs/Design/Plume/09-DataPorts/
// 09.16-Pu8f5ParticleRead.ko.md 9.16.4·9.16.5절 — UE UNiagaraDataInterfaceParticleRead).
namespace rocks {

namespace {

// 같은 모듈의 다른 파일과 unity 빌드에서 이름이 겹치지 않게 묶는다.
namespace particle_read {

namespace names = plume_particle_read_port;

// VM bool 표현이다(5장 — 참 = 모든 비트, 거짓 = 0).
constexpr int32 VmTrue = -1;
constexpr int32 VmFalse = 0;
// 출력 0번은 Valid다(속성 함수와 Get ID At Spawn Index·From ID Table). 값은 1번부터다.
constexpr uint32 ValidOutput = 0;
constexpr uint32 ValueOutput = 1;
// id 입력은 int 두 성분(index, acquireTag)이다.
constexpr uint32 IdIndexInput = 0;
constexpr uint32 IdTagInput = 1;
constexpr uint32 IdComponents = 2;
// 입력·출력이 하나인 함수(수·공간·색인)의 그 슬롯 번호와 수다.
constexpr uint32 OnlyInput = 0;
constexpr uint32 OnlyOutput = 0;
constexpr uint32 NoInputs = 0;
constexpr uint32 OneInput = 1;
constexpr uint32 OneOutput = 1;
// ID가 없는 행·찾지 못한 행의 index다(UE INDEX_NONE).
constexpr int32 NoIndex = -1;

// 함수가 하는 일이다.
enum class ReadKind : uint8 {
    LocalSpace,
    NumSpawned,
    IdAtSpawnIndex,
    NumParticles,
    ParticleIndex,
    IndexFromIdTable,
    ById,
    ByIndex,
};

// 속성 함수의 값 타입이다(속성 없는 함수는 None).
enum class ReadValue : uint8 {
    None,
    Int,
    Bool,
    Float,
    Vec2,
    Vec3,
    Position,
    Vec4,
    Color,
    Quat,
    Id,
};

constexpr uint32 ComponentCount(ReadValue value) noexcept {
    switch (value) {
    case ReadValue::None:
        return 0;
    case ReadValue::Int:
    case ReadValue::Bool:
    case ReadValue::Float:
        return 1;
    case ReadValue::Vec2:
    case ReadValue::Id:
        return 2;
    case ReadValue::Vec3:
    case ReadValue::Position:
        return 3;
    case ReadValue::Vec4:
    case ReadValue::Color:
    case ReadValue::Quat:
        return 4;
    }

    return 0;
}

constexpr bool IsIntValue(ReadValue value) noexcept {
    return value == ReadValue::Int || value == ReadValue::Bool || value == ReadValue::Id;
}

// 읽지 못한 행의 값 성분이다(9.16.5절 — color 흰색, quat 항등, id (−1, −1), 나머지 0).
constexpr float DefaultFloat(ReadValue value, uint32 component) noexcept {
    if (value == ReadValue::Color) {
        return 1.0f;
    }

    constexpr uint32 QuatW = 3;
    return value == ReadValue::Quat && component == QuatW ? 1.0f : 0.0f;
}

constexpr int32 DefaultInt(ReadValue value) noexcept {
    return value == ReadValue::Id ? NoIndex : 0;
}

const PlumeParticleReadEntry& EntryOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const PlumeParticleReadEntry*>(context.UserData());
}

// 읽을 현재 버퍼다. 이미터가 없거나 버퍼가 없거나 비면 null이다("자료 없음" — 9.16.5절).
const ParticleBuffer* ReadableBuffer(const PlumeParticleReadEntry& entry) noexcept {
    if (entry.emitter == nullptr) {
        return nullptr;
    }

    const ParticleBuffer* buffer = entry.emitter->Particles().CurrentData();
    return buffer != nullptr && buffer->InstanceCount() > 0 ? buffer : nullptr;
}

// 행 row가 입력 (index, tag)와 같은 ID를 가지는가.
bool RowHasId(const ParticleBuffer& buffer, int32 idStart, int32 row, int32 index,
              int32 tag) noexcept {
    const uint32 start = static_cast<uint32>(idStart);
    return buffer.Int32Component(start)[row] == index &&
           buffer.Int32Component(start + 1)[row] == tag;
}

// 입력 ID의 행이다. 표 밖·빈 자리·인스턴스 수 밖·ID 불일치면 −1이다.
int32 RowOfId(const ParticleBuffer& buffer, int32 idStart, int32 index, int32 tag) noexcept {
    const Span<const int32> table = buffer.IdToIndex();
    if (index < 0 || static_cast<usize>(index) >= table.Size()) {
        return NoIndex;
    }

    const int32 row = table[static_cast<usize>(index)];
    if (row < 0 || row >= buffer.InstanceCount()) {
        return NoIndex;
    }

    return RowHasId(buffer, idStart, row, index, tag) ? row : NoIndex;
}

template <ReadValue Value>
void WriteDefaultRow(const PlumeVmExternalContext& context, int32 row) noexcept {
    context.SetOutputInt(ValidOutput, row, VmFalse);
    for (uint32 component = 0; component < ComponentCount(Value); ++component) {
        if constexpr (IsIntValue(Value)) {
            context.SetOutputInt(ValueOutput + component, row, DefaultInt(Value));
        } else {
            context.SetOutputFloat(ValueOutput + component, row, DefaultFloat(Value, component));
        }
    }
}

// 원천 행 source의 값을 출력 행 row에 쓴다(half 열은 float로, bool은 VM 참·거짓으로).
template <ReadValue Value>
void WriteValueRow(const PlumeVmExternalContext& context, int32 row, const ParticleBuffer& buffer,
                   const PlumeParticleReadColumn& column, int32 source) noexcept {
    context.SetOutputInt(ValidOutput, row, VmTrue);
    for (uint32 component = 0; component < ComponentCount(Value); ++component) {
        const uint32 at = column.start + component;
        if constexpr (IsIntValue(Value)) {
            int32 value = buffer.Int32Component(at)[source];
            if constexpr (Value == ReadValue::Bool) {
                value = value != 0 ? VmTrue : VmFalse;
            }

            context.SetOutputInt(ValueOutput + component, row, value);
        } else if (column.kind == PlumeParticleReadColumnKind::Half) {
            context.SetOutputFloat(ValueOutput + component, row,
                                   Float16::FromBits(buffer.HalfComponent(at)[source]).ToFloat());
        } else {
            context.SetOutputFloat(ValueOutput + component, row, buffer.FloatComponent(at)[source]);
        }
    }
}

template <ReadValue Value>
ErrorCode ByIdRows(const PlumeVmExternalContext& context) noexcept {
    const PlumeParticleReadEntry& entry = EntryOf(context);
    const ParticleBuffer* buffer = ReadableBuffer(entry);
    const bool readable = buffer != nullptr && !buffer->IdToIndex().IsEmpty() &&
                          entry.column.kind != PlumeParticleReadColumnKind::None &&
                          entry.idStart >= 0;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 source =
            readable ? RowOfId(*buffer, entry.idStart, context.InputInt(IdIndexInput, row),
                               context.InputInt(IdTagInput, row))
                     : NoIndex;
        if (source == NoIndex) {
            WriteDefaultRow<Value>(context, row);
        } else {
            WriteValueRow<Value>(context, row, *buffer, entry.column, source);
        }
    }

    return ErrorCode::None;
}

template <ReadValue Value>
ErrorCode ByIndexRows(const PlumeVmExternalContext& context) noexcept {
    const PlumeParticleReadEntry& entry = EntryOf(context);
    const ParticleBuffer* buffer = ReadableBuffer(entry);
    const bool readable =
        buffer != nullptr && entry.column.kind != PlumeParticleReadColumnKind::None;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 source = context.InputInt(OnlyInput, row);
        if (readable && source >= 0 && source < buffer->InstanceCount()) {
            WriteValueRow<Value>(context, row, *buffer, entry.column, source);
        } else {
            WriteDefaultRow<Value>(context, row);
        }
    }

    return ErrorCode::None;
}

ErrorCode LocalSpaceRows(const PlumeVmExternalContext& context) noexcept {
    const int32 value = EntryOf(context).localSpace ? VmTrue : VmFalse;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(OnlyOutput, row, value);
    }

    return ErrorCode::None;
}

ErrorCode NumSpawnedRows(const PlumeVmExternalContext& context) noexcept {
    const ParticleBuffer* buffer = ReadableBuffer(EntryOf(context));
    const int32 value = buffer != nullptr ? buffer->SpawnedCount() : 0;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(OnlyOutput, row, value);
    }

    return ErrorCode::None;
}

// 이번 프레임에 지금까지 얻은 ID다(UE 그대로 — 범위 밖은 (거짓, (0, 0))).
ErrorCode IdAtSpawnIndexRows(const PlumeVmExternalContext& context) noexcept {
    const PlumeParticleReadEntry& entry = EntryOf(context);
    Span<const int32> ids;
    int32 tag = 0;
    if (entry.emitter != nullptr && entry.idStart >= 0) {
        ids = entry.emitter->Particles().SpawnedIds();
        tag = entry.emitter->Particles().AcquireTag();
    }

    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 index = context.InputInt(OnlyInput, row);
        const bool valid = index >= 0 && static_cast<usize>(index) < ids.Size();
        context.SetOutputInt(ValidOutput, row, valid ? VmTrue : VmFalse);
        context.SetOutputInt(ValueOutput + IdIndexInput, row,
                             valid ? ids[static_cast<usize>(index)] : 0);
        context.SetOutputInt(ValueOutput + IdTagInput, row, valid ? tag : 0);
    }

    return ErrorCode::None;
}

ErrorCode NumParticlesRows(const PlumeVmExternalContext& context) noexcept {
    const ParticleBuffer* buffer = ReadableBuffer(EntryOf(context));
    const int32 value = buffer != nullptr ? buffer->InstanceCount() : 0;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(OnlyOutput, row, value);
    }

    return ErrorCode::None;
}

ErrorCode ParticleIndexRows(const PlumeVmExternalContext& context) noexcept {
    const PlumeParticleReadEntry& entry = EntryOf(context);
    const ParticleBuffer* buffer = ReadableBuffer(entry);
    const bool readable = buffer != nullptr && entry.idStart >= 0;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 index =
            readable ? RowOfId(*buffer, entry.idStart, context.InputInt(IdIndexInput, row),
                               context.InputInt(IdTagInput, row))
                     : NoIndex;
        context.SetOutputInt(OnlyOutput, row, index);
    }

    return ErrorCode::None;
}

ErrorCode IndexFromIdTableRows(const PlumeVmExternalContext& context) noexcept {
    const ParticleBuffer* buffer = ReadableBuffer(EntryOf(context));
    const Span<const int32> table = buffer != nullptr ? buffer->IdToIndex() : Span<const int32>();
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 index = context.InputInt(OnlyInput, row);
        const int32 value = index >= 0 && static_cast<usize>(index) < table.Size()
                                ? table[static_cast<usize>(index)]
                                : NoIndex;
        context.SetOutputInt(ValidOutput, row, value != NoIndex ? VmTrue : VmFalse);
        context.SetOutputInt(ValueOutput, row, value);
    }

    return ErrorCode::None;
}

struct FunctionShape {
    StringView name;
    ReadKind kind;
    ReadValue value;
    uint32 inputs;
    uint32 outputs;
    // 원천 영속 ID가 있어야 뜻이 있는 함수다(9.16.4절 5 — PUD320).
    bool needsIds;
    PlumeVmExternalFunction function;
};

constexpr FunctionShape ById(StringView name, ReadValue value,
                             PlumeVmExternalFunction function) noexcept {
    return FunctionShape{
        name, ReadKind::ById, value, IdComponents, ValueOutput + ComponentCount(value),
        true, function};
}

constexpr FunctionShape ByIndex(StringView name, ReadValue value,
                                PlumeVmExternalFunction function) noexcept {
    return FunctionShape{
        name,  ReadKind::ByIndex, value, OneInput, ValueOutput + ComponentCount(value),
        false, function};
}

// 9.16.2절 표 차례다(항목의 function 번호).
constexpr FunctionShape Functions[] = {
    {names::GetLocalSpace, ReadKind::LocalSpace, ReadValue::None, NoInputs, OneOutput, false,
     &LocalSpaceRows},
    {names::GetNumSpawnedParticles, ReadKind::NumSpawned, ReadValue::None, NoInputs, OneOutput,
     false, &NumSpawnedRows},
    {names::GetIdAtSpawnIndex, ReadKind::IdAtSpawnIndex, ReadValue::None, OneInput,
     ValueOutput + IdComponents, true, &IdAtSpawnIndexRows},
    {names::GetNumParticles, ReadKind::NumParticles, ReadValue::None, NoInputs, OneOutput, false,
     &NumParticlesRows},
    {names::GetParticleIndex, ReadKind::ParticleIndex, ReadValue::None, IdComponents, OneOutput,
     true, &ParticleIndexRows},
    {names::GetParticleIndexFromIdTable, ReadKind::IndexFromIdTable, ReadValue::None, OneInput,
     ValueOutput + OneOutput, true, &IndexFromIdTableRows},
    ById(names::GetIntById, ReadValue::Int, &ByIdRows<ReadValue::Int>),
    ById(names::GetBoolById, ReadValue::Bool, &ByIdRows<ReadValue::Bool>),
    ById(names::GetFloatById, ReadValue::Float, &ByIdRows<ReadValue::Float>),
    ById(names::GetVector2DById, ReadValue::Vec2, &ByIdRows<ReadValue::Vec2>),
    ById(names::GetVectorById, ReadValue::Vec3, &ByIdRows<ReadValue::Vec3>),
    ById(names::GetPositionById, ReadValue::Position, &ByIdRows<ReadValue::Position>),
    ById(names::GetVector4ById, ReadValue::Vec4, &ByIdRows<ReadValue::Vec4>),
    ById(names::GetColorById, ReadValue::Color, &ByIdRows<ReadValue::Color>),
    ById(names::GetQuaternionById, ReadValue::Quat, &ByIdRows<ReadValue::Quat>),
    ById(names::GetIdById, ReadValue::Id, &ByIdRows<ReadValue::Id>),
    ByIndex(names::GetIntByIndex, ReadValue::Int, &ByIndexRows<ReadValue::Int>),
    ByIndex(names::GetBoolByIndex, ReadValue::Bool, &ByIndexRows<ReadValue::Bool>),
    ByIndex(names::GetFloatByIndex, ReadValue::Float, &ByIndexRows<ReadValue::Float>),
    ByIndex(names::GetVector2DByIndex, ReadValue::Vec2, &ByIndexRows<ReadValue::Vec2>),
    ByIndex(names::GetVectorByIndex, ReadValue::Vec3, &ByIndexRows<ReadValue::Vec3>),
    ByIndex(names::GetVector4ByIndex, ReadValue::Vec4, &ByIndexRows<ReadValue::Vec4>),
    ByIndex(names::GetPositionByIndex, ReadValue::Position, &ByIndexRows<ReadValue::Position>),
    ByIndex(names::GetColorByIndex, ReadValue::Color, &ByIndexRows<ReadValue::Color>),
    ByIndex(names::GetQuaternionByIndex, ReadValue::Quat, &ByIndexRows<ReadValue::Quat>),
    ByIndex(names::GetIdByIndex, ReadValue::Id, &ByIndexRows<ReadValue::Id>),
};

constexpr usize FunctionCount = sizeof(Functions) / sizeof(Functions[0]);
static_assert(FunctionCount == names::FunctionCount, "the function table matches the names");

// 이름이 name인 함수 번호다(대소문자 그대로 — 결합과 같다). 없으면 −1이다.
int32 FunctionIndex(StringView name) noexcept {
    for (usize index = 0; index < FunctionCount; ++index) {
        if (Functions[index].name == name) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

// 선언의 속성 값이다(key Attribute 하나면 그 값, 아니면 빈 글 — 결합 검사는 Bind가 한다).
StringView DeclarationAttribute(Span<const PlumeCompiledSpecifierData> specifiers) noexcept {
    if (specifiers.Size() == 1 && specifiers[0].key.View() == names::AttributeSpecifier) {
        return specifiers[0].value.View();
    }

    return StringView();
}

// 이 근원의 외부 함수 선언을 (스크립트, 선언) 차례로 돈다. visit(function 번호, 속성 값)이
// 거짓을 돌려주면 멈추고 거짓을 돌려준다.
template <typename Visit>
bool ForEachDeclaration(const PlumeCompiledSystemData& compiled, uint32 source,
                        Visit&& visit) noexcept {
    for (int32 script = 0;; ++script) {
        const PlumeCompiledScriptData* data = PlumeCompiledScriptAt(compiled, script);
        if (data == nullptr) {
            return true;
        }

        for (const PlumeCompiledExternalData& external : data->externals) {
            if (external.port >= data->ports.Size() ||
                data->ports[external.port].source != source) {
                continue;
            }

            const int32 function = FunctionIndex(external.function.View());
            if (function < 0) {
                continue;
            }

            const Span<const PlumeCompiledSpecifierData> specifiers(external.specifiers.Data(),
                                                                    external.specifiers.Size());
            if (!visit(static_cast<uint32>(function), DeclarationAttribute(specifiers))) {
                return false;
            }
        }
    }
}

// 서로 다른 (함수, 속성 값 byte) 수다.
usize CountEntries(const PlumeCompiledSystemData& compiled, uint32 source) noexcept {
    usize count = 0;
    usize position = 0;
    ForEachDeclaration(compiled, source, [&](uint32 function, StringView attribute) noexcept {
        usize earlier = 0;
        bool seen = false;
        ForEachDeclaration(compiled, source, [&](uint32 other, StringView value) noexcept {
            if (earlier == position) {
                return false;
            }

            ++earlier;
            seen = other == function && value == attribute;
            return !seen;
        });
        count += seen ? 0 : 1;
        ++position;
        return true;
    });
    return count;
}

const PlumeParticleReadEntry* FindEntry(const PlumeParticleReadInstance& state, uint32 function,
                                        StringView attribute) noexcept {
    for (const PlumeParticleReadEntry& entry : state.entries) {
        if (entry.function == function && entry.attribute.View() == attribute) {
            return &entry;
        }
    }

    return nullptr;
}

StringView ModeName(PlumeEmitterBindingMode mode) noexcept {
    return mode == PlumeEmitterBindingMode::Self ? StringView("Self") : StringView("Other");
}

// 풀린 원천이다. layout이 null이면 함수는 모두 기본값이다(결합 못 풂·꺼짐·CPU 아님).
struct ReadSource {
    const PlumeEmitterInstance* emitter = nullptr;
    const PlumeDataSetLayout* layout = nullptr;
    StringView name;
    int32 idStart = -1;
    bool localSpace = false;
};

// 함수 값 타입이 받는 속성 타입이면 열을 준다(9.16.4절 표). 아니면 None이다. alternate는
// position 함수가 vec3 속성을 받은 경우다(값은 읽고 경고 — PUD324).
PlumeParticleReadColumn ColumnFor(ReadValue value, const PlumeDataSetVariable& variable,
                                  bool& alternate) noexcept {
    alternate = false;
    const PlumeTypeId type = variable.type;
    const PlumeParticleReadColumn floats{PlumeParticleReadColumnKind::Float, variable.floatStart};
    const PlumeParticleReadColumn halves{PlumeParticleReadColumnKind::Half, variable.halfStart};
    const PlumeParticleReadColumn ints{PlumeParticleReadColumnKind::Int32, variable.int32Start};
    switch (value) {
    case ReadValue::None:
        break;
    case ReadValue::Int:
        return type == PlumeTypes::Int ? ints : PlumeParticleReadColumn();
    case ReadValue::Bool:
        return type == PlumeTypes::Bool ? ints : PlumeParticleReadColumn();
    case ReadValue::Id:
        return type == PlumeTypes::Id ? ints : PlumeParticleReadColumn();
    case ReadValue::Float:
        return type == PlumeTypes::Float  ? floats
               : type == PlumeTypes::Half ? halves
                                          : PlumeParticleReadColumn();
    case ReadValue::Vec2:
        return type == PlumeTypes::Vec2       ? floats
               : type == PlumeTypes::HalfVec2 ? halves
                                              : PlumeParticleReadColumn();
    case ReadValue::Vec3:
        return type == PlumeTypes::Position || type == PlumeTypes::Vec3 ? floats
               : type == PlumeTypes::HalfVec3                           ? halves
                                                                        : PlumeParticleReadColumn();
    case ReadValue::Position:
        alternate = type == PlumeTypes::Vec3;
        return type == PlumeTypes::Position || type == PlumeTypes::Vec3 ? floats
               : type == PlumeTypes::HalfVec3                           ? halves
                                                                        : PlumeParticleReadColumn();
    case ReadValue::Vec4:
        return type == PlumeTypes::Vec4       ? floats
               : type == PlumeTypes::HalfVec4 ? halves
                                              : PlumeParticleReadColumn();
    case ReadValue::Color:
        return type == PlumeTypes::Color      ? floats
               : type == PlumeTypes::HalfVec4 ? halves
                                              : PlumeParticleReadColumn();
    case ReadValue::Quat:
        return type == PlumeTypes::Quat       ? floats
               : type == PlumeTypes::HalfVec4 ? halves
                                              : PlumeParticleReadColumn();
    }

    return PlumeParticleReadColumn();
}

// 항목의 값 열을 풀고 경고한다(9.16.4절 4·5). 오류: 할당 실패(찾을 이름을 만들 때).
Result<void> ResolveEntry(Allocator& allocator, PlumeParticleReadEntry& entry,
                          const ReadSource& source, StringView system) noexcept {
    const FunctionShape& shape = Functions[entry.function];
    if (source.layout == nullptr) {
        return Result<void>::Success();
    }

    if (shape.needsIds && !source.layout->RequiresPersistentIds()) {
        Log::Warning(LogPlume,
                     "Plume port {Class} function {Function} of system {System} needs persistent "
                     "IDs on emitter {Emitter}; it returns defaults",
                     names::Type, shape.name, system, source.name);
    }

    if (shape.value == ReadValue::None) {
        return Result<void>::Success();
    }

    if (entry.attribute.IsEmpty()) {
        Log::Warning(LogPlume,
                     "Plume port {Class} function {Function} of system {System} has no attribute "
                     "name; it returns defaults",
                     names::Type, shape.name, system);
        return Result<void>::Success();
    }

    String name(allocator);
    if (auto appended = name.TryAppend(names::ParticlesNamespace); !appended) {
        return appended;
    }

    if (auto appended = name.TryAppend(entry.attribute.View()); !appended) {
        return appended;
    }

    bool alternate = false;
    const Result<int32> found = source.layout->FindVariable(name.View());
    if (found) {
        entry.column = ColumnFor(shape.value, source.layout->Variable(found.Value()), alternate);
    }

    if (entry.column.kind == PlumeParticleReadColumnKind::None) {
        Log::Warning(LogPlume,
                     "Plume port {Class} function {Function} of system {System} could not read "
                     "attribute {Attribute} of emitter {Emitter}; check that the attribute is "
                     "named correctly",
                     names::Type, shape.name, system, entry.attribute.View(), source.name);
    } else if (alternate) {
        Log::Warning(LogPlume,
                     "Plume port {Class} function {Function} of system {System} reads vec3 "
                     "attribute {Attribute} of emitter {Emitter} as a position",
                     names::Type, shape.name, system, entry.attribute.View(), source.name);
    }

    return Result<void>::Success();
}

// 결합을 풀고 원천 경고를 낸다(9.16.4절 1·5).
ReadSource ResolveSource(PlumeEmitterBindingMode mode, StringView emitterName,
                         const PlumePortInstanceContext& context) noexcept {
    ReadSource source;
    const PlumeCompiledSystemData& compiled = *context.compiled;
    const StringView system = context.instance->SystemName();
    const int32 slot = PlumeResolveEmitterBinding(mode, emitterName, compiled, context.source);
    if (slot < 0) {
        Log::Warning(LogPlume,
                     "Plume port {Class} of system {System} could not resolve emitter binding "
                     "{Mode} {Name}; its functions return defaults",
                     names::Type, system, ModeName(mode), emitterName);
        return source;
    }

    const usize index = static_cast<usize>(slot);
    // 풀이는 compiled 이미터 slot이고, 묶음은 인스턴스마다 같은 수의 이미터를 만든다. 다르면 묶음
    // 내부 불변식이 깨진 것이다(사용자 결합 문제로 가리지 않는다).
    if (index >= context.instance->EmitterCount() || index >= compiled.emitters.Size()) {
        platform::Fatal("Plume particle read port resolved a slot outside the instance");
    }

    const PlumeEmitterInstance& emitter = context.instance->Emitter(index);
    const PlumeCompiledEmitterData& data = compiled.emitters[index];
    source.name = data.name.View();
    source.localSpace = emitter.Frame().localSpace;
    if (!data.enabled || emitter.ExecutionState() == PlumeExecutionState::Disabled) {
        Log::Warning(LogPlume,
                     "Plume port {Class} of system {System} reads emitter {Emitter}, which is "
                     "disabled; its functions return defaults",
                     names::Type, system, source.name);
        return source;
    }

    if (data.particleLayout.SimTarget() != PlumeSimTarget::Cpu) {
        Log::Warning(LogPlume,
                     "Plume port {Class} of system {System} reads emitter {Emitter}, which does "
                     "not simulate on the CPU; its functions return defaults",
                     names::Type, system, source.name);
        return source;
    }

    source.emitter = &emitter;
    source.layout = &data.particleLayout;
    if (source.layout->RequiresPersistentIds()) {
        // 영속 ID layout은 늘 id 타입 Particles.ID를 쥔다(6.12.11절 PU4e2 2단계). 없으면 컴파일
        // 결과 불변식이 깨진 것이라 조용히 무효를 주지 않는다.
        const Result<int32> id = source.layout->FindVariable(names::IdAttribute);
        if (!id || source.layout->Variable(id.Value()).type != PlumeTypes::Id) {
            platform::Fatal("Plume particle read port found a persistent ID layout without an "
                            "ID attribute");
        }

        source.idStart = static_cast<int32>(source.layout->Variable(id.Value()).int32Start);
    }

    return source;
}

} // namespace particle_read

} // namespace

PlumeParticleReadPortRuntime::PlumeParticleReadPortRuntime(Allocator& allocator,
                                                           PlumeEmitterBindingMode mode,
                                                           String emitterName) noexcept
    : allocator_(&allocator), mode_(mode), emitterName_(Move(emitterName)) {
}

Result<void>
PlumeParticleReadPortRuntime::InitInstance(void* data,
                                           const PlumePortInstanceContext& context) const noexcept {
    namespace read = particle_read;
    PlumeParticleReadInstance* state = ConstructAt<PlumeParticleReadInstance>(data, *allocator_);
    auto fail = [state](ErrorCode error) noexcept {
        DestroyAt(state);
        return Result<void>::Failure(error);
    };

    const read::ReadSource source = read::ResolveSource(mode_, emitterName_.View(), context);
    const usize count = read::CountEntries(*context.compiled, context.source);
    if (count == 0) {
        return Result<void>::Success();
    }

    if (auto reserved = state->entries.TryReserve(count); !reserved) {
        return fail(reserved.Error());
    }

    const StringView system = context.instance->SystemName();
    ErrorCode failure = ErrorCode::None;
    read::ForEachDeclaration(
        *context.compiled, context.source, [&](uint32 function, StringView attribute) noexcept {
            if (read::FindEntry(*state, function, attribute) != nullptr) {
                return true;
            }

            PlumeParticleReadEntry entry(*allocator_);
            entry.function = function;
            entry.emitter = source.emitter;
            entry.idStart = source.idStart;
            entry.localSpace = source.localSpace;
            if (auto assigned = entry.attribute.TryAssign(attribute); !assigned) {
                failure = assigned.Error();
                return false;
            }

            if (auto resolved = read::ResolveEntry(*allocator_, entry, source, system); !resolved) {
                failure = resolved.Error();
                return false;
            }

            // 위에서 count만큼 자리를 잡았고 서로 다른 항목은 count개다(늘리지 않는다).
            (void)state->entries.TryPushBack(Move(entry));
            return true;
        });
    if (failure != ErrorCode::None) {
        return fail(failure);
    }

    return Result<void>::Success();
}

void PlumeParticleReadPortRuntime::DestroyInstance(
    void* data, const PlumePortInstanceContext& context) const noexcept {
    (void)context;
    DestroyAt(static_cast<PlumeParticleReadInstance*>(data));
}

Result<PlumeVmBoundExternal> PlumeParticleReadPortRuntime::Bind(const PlumePortBindInfo& info,
                                                                void* data) const noexcept {
    namespace read = particle_read;
    using BindResult = Result<PlumeVmBoundExternal>;
    if (data == nullptr || info.functionVersion != plume_particle_read_port::FunctionVersion) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    const int32 function = read::FunctionIndex(info.function);
    if (function < 0) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    const read::FunctionShape& shape = read::Functions[function];
    if (info.inputCount != shape.inputs || info.outputCount != shape.outputs) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    // 속성 없는 함수는 specifier가 없어야 하고, 속성 함수는 key Attribute 하나여야 한다.
    const bool attributed = shape.value != read::ReadValue::None;
    const bool specifiersMatch =
        attributed ? info.specifiers.Size() == 1 && info.specifiers[0].key.View() ==
                                                        plume_particle_read_port::AttributeSpecifier
                   : info.specifiers.IsEmpty();
    if (!specifiersMatch) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    const auto& state = *static_cast<const PlumeParticleReadInstance*>(data);
    const StringView attribute = attributed ? info.specifiers[0].value.View() : StringView();
    const PlumeParticleReadEntry* entry =
        read::FindEntry(state, static_cast<uint32>(function), attribute);
    if (entry == nullptr) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    return BindResult::Success(
        PlumeVmBoundExternal{shape.function, const_cast<PlumeParticleReadEntry*>(entry)});
}

namespace detail {

bool ParticleReadNeedsPersistentIds(StringView function) noexcept {
    const int32 index = particle_read::FunctionIndex(function);
    return index >= 0 && particle_read::Functions[index].needsIds;
}

Result<ParticleReadAttributeState>
ParticleReadCheckAttribute(Allocator& allocator, StringView function, StringView attribute,
                           const PlumeDataSetLayout& layout) noexcept {
    using State = ParticleReadAttributeState;
    const int32 index = particle_read::FunctionIndex(function);
    if (index < 0 || particle_read::Functions[index].value == particle_read::ReadValue::None) {
        return Result<State>::Success(State::NotChecked);
    }

    String name(allocator);
    if (auto appended = name.TryAppend(particle_read::names::ParticlesNamespace); !appended) {
        return Result<State>::Failure(appended.Error());
    }

    if (auto appended = name.TryAppend(attribute); !appended) {
        return Result<State>::Failure(appended.Error());
    }

    const Result<int32> found = layout.FindVariable(name.View());
    if (!found) {
        return Result<State>::Success(State::Missing);
    }

    bool alternate = false;
    const PlumeParticleReadColumn column = particle_read::ColumnFor(
        particle_read::Functions[index].value, layout.Variable(found.Value()), alternate);
    return Result<State>::Success(
        column.kind == PlumeParticleReadColumnKind::None ? State::TypeMismatch : State::Readable);
}

} // namespace detail

} // namespace rocks
