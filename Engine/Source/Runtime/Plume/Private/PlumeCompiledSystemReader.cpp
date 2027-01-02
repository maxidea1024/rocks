#include <Plume/PlumeCompiledFormat.h>

#include "PlumeAllocator.h"
#include "PlumeLog.h"

#include <Base/NumericLimits.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Plume/PlumeCompileTagLookup.h>
#include <Plume/PlumeCompiledPortSourceData.h>
#include <Plume/PlumeCompiledSimStageData.h>
#include <Plume/PlumeCompiledSimStageLoopData.h>
#include <Plume/PlumeCompiledTagData.h>
#include <Plume/PlumeControlColumns.h>
#include <Plume/PlumeEmitterNameRules.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeEngineValue.h>
#include <Plume/PlumeGpuKernelPort.h>
#include <Plume/PlumeGpuThreadSelect.h>
#include <Plume/PlumeGpuThreadValue.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortGpuDesc.h>
#include <Plume/PlumePortLimits.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumePreviousUniform.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/PlumeUniformSourceKind.h>
#include <Plume/PlumeUserNamespace.h>
#include <PlumeVm/PlumeVmProgram.h>

namespace rocks {

namespace {

// 문자열·값 byte 정렬과 바이트 코드 정렬이다(06.12.11 PU4e3 공통 꼴).
constexpr usize CompiledReadTextAlignment = 4;
constexpr usize CompiledReadBytecodeAlignment = 8;
// 이미터 마커 bit다.
constexpr uint32 CompiledReadEnabledFlag = 1u << 0;
constexpr uint32 CompiledReadPersistentIdsFlag = 1u << 1;
constexpr uint32 CompiledReadKnownFlags = CompiledReadEnabledFlag | CompiledReadPersistentIdsFlag;
// 활성 이미터의 기본 스크립트 수다(입자 생성·갱신 — 처리기 스크립트가 그 뒤에 온다).
constexpr uint32 CompiledReadEmitterScripts = 2;
// 시스템 스크립트 수다(형식 스크립트 0·1 — 시스템 생성·갱신).
constexpr usize CompiledReadSystemScriptCount = 2;
// 처리기 표지 bit다(08.21.4절).
constexpr uint32 CompiledReadRandomSpawnFlag = 1u << 0;
constexpr uint32 CompiledReadUpdateInitialFlag = 1u << 1;
constexpr uint32 CompiledReadKnownHandlerFlags =
    CompiledReadRandomSpawnFlag | CompiledReadUpdateInitialFlag;
// 처리기 mode 상한이다(EveryParticle·SpawnedParticles — SingleParticle은 컴파일이 막는다).
constexpr uint32 CompiledReadHandlerModes = 2;
// 이벤트 데이터셋 번호의 시작이다(0은 입자 데이터셋).
constexpr int32 CompiledReadFirstEventDataSet = 1;
// 근원 없음 번호다.
constexpr int32 CompiledReadNone = -1;
// 이름 표 첫 마디다: 엔진 상수 표 이름은 Engine.·Emitter.(이미터가 주는 값)로 시작한다.
constexpr StringView CompiledReadEnginePrefix = "Engine.";
// 매개변수 컬렉션 읽기 이름 접두다(12.11.5절 — 대소문자 구분).
constexpr StringView CompiledReadCollectionPrefix = "NPC.";
constexpr StringView CompiledReadEmitterPrefix = "Emitter.";
// 이미터 값 엔진 이름의 첫 마디다(활성 이미터 번호가 있어야 한다 — Emitter.도 이미터 값이다).
constexpr StringView CompiledReadEmitterEnginePrefix = "Engine.Emitter.";
// 번호 붙은 Parameter 원소 이름 꼬리의 최소 byte다('#'과 수 하나 — 9.8.3절 이름).
constexpr usize CompiledReadPortSuffixMinimum = 2;
// 시뮬레이션 단계 한도다(Docs/Design/Plume/08-Simulation/08.32-Pu10aSimulationStages.ko.md
// 8.32.9.4절 — 단계 수 UE SimulationStageBodyMax, 반복·묶음 수 16 bit, thread 수 D3D11 상한).
constexpr uint32 CompiledReadMaxStages = 100;
constexpr int32 CompiledReadMaxStageCount = 32767;
constexpr uint32 CompiledReadMaxThreadsXY = 1024;
constexpr uint32 CompiledReadMaxThreadsZ = 64;
constexpr uint64 CompiledReadMaxThreadsTotal = 1024;
constexpr uint32 CompiledReadParticleThreads = 64;
// 단계 0(생성·갱신) 이름이다(사용자 단계가 쓰지 못함 — PUD511).
constexpr StringView CompiledReadSpawnUpdateName = "ParticleSpawnUpdate";
// 풀린 binding 이름에 없는 첫 마디다.
constexpr StringView CompiledReadParticlesPrefix = "Particles.";
// 단계 표지 bit다(08.32.9.3절).
constexpr uint8 CompiledReadStageWritesParticles = 1u << 0;
constexpr uint8 CompiledReadStagePartial = 1u << 1;
constexpr uint8 CompiledReadStageWritesAlive = 1u << 2;
constexpr uint8 CompiledReadStageState = 1u << 3;
constexpr uint8 CompiledReadStageFlags = CompiledReadStageWritesParticles |
                                         CompiledReadStagePartial | CompiledReadStageWritesAlive |
                                         CompiledReadStageState;

// 구역 이름이다(로그 원인 칸).
constexpr const char* CompiledReadSectionNames[PlumeCompiledSectionCount] = {
    "SystemScripts", "EmitterScripts", "ParticleLayouts",  "SystemLayout", "ParameterLayouts",
    "PortBindings",  "LiveConstants",  "RendererBindings", "Stats",        "EventGenerators",
    "EventHandlers", "EmitterOrder",   "StaticVariables",  "PortSources",  "CompileTags",
    "GpuKernels"};

Result<void> CompiledReadCorrupt(PlumeCompiledSection section, const char* cause) noexcept {
    Log::Error(LogPlume, "Compiled Plume system data is corrupt in {Section}: {Cause}",
               CompiledReadSectionNames[static_cast<uint32>(section) - 1], cause);
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 구역 하나를 읽는 cursor다. 첫 실패 원인을 남긴다.
struct CompiledReadCursor {
    CompiledReadCursor(PlumeCompiledSection sectionIn, Span<const uint8> bytes) noexcept
        : section(sectionIn), reader(bytes) {
    }

    bool Fail(const char* why) noexcept {
        if (cause == nullptr) {
            cause = why;
        }

        reader.MarkFailed();
        return false;
    }

    Result<void> Corrupt() const noexcept {
        return CompiledReadCorrupt(section, cause != nullptr ? cause : "unknown cause");
    }

    bool U32(uint32& value) noexcept {
        value = reader.ReadU32LE();
        return !reader.Failed() || Fail("a value runs past the section");
    }

    bool I32(int32& value) noexcept {
        uint32 bits = 0;
        if (!U32(bits)) {
            return false;
        }

        value = static_cast<int32>(bits);
        return true;
    }

    bool U64(uint64& value) noexcept {
        value = reader.ReadU64LE();
        return !reader.Failed() || Fail("a value runs past the section");
    }

    bool U8(uint8& value) noexcept {
        value = reader.ReadU8();
        return !reader.Failed() || Fail("a value runs past the section");
    }

    bool U16(uint16& value) noexcept {
        value = reader.ReadU16LE();
        return !reader.Failed() || Fail("a value runs past the section");
    }

    // 0이어야 하는 u16 예약 칸이다.
    bool Zero16() noexcept {
        uint16 value = 0;
        return U16(value) && (value == 0 || Fail("a reserved field is not zero"));
    }

    // Guid 16 byte(high·low little-endian)다.
    bool GuidValue(Guid& out) noexcept {
        return U64(out.high) && U64(out.low);
    }

    bool Pad(usize alignment) noexcept {
        const usize rest = reader.Position() % alignment;
        if (rest == 0) {
            return true;
        }

        const Span<const uint8> padding = reader.Take(alignment - rest);
        if (reader.Failed()) {
            return Fail("padding runs past the section");
        }

        for (const uint8 value : padding) {
            if (value != 0) {
                return Fail("a padding byte is not zero");
            }
        }

        return true;
    }

    // uint32 길이 + byte, alignment 정렬이다.
    bool Bytes(Span<const uint8>& out, usize alignment) noexcept {
        uint32 length = 0;
        if (!U32(length)) {
            return false;
        }

        if (!reader.CanRead(length)) {
            return Fail("a length runs past the section");
        }

        out = reader.Take(length);
        return Pad(alignment);
    }

    bool Text(StringView& out) noexcept {
        Span<const uint8> bytes;
        if (!Bytes(bytes, CompiledReadTextAlignment)) {
            return false;
        }

        out = StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
        return static_cast<bool>(out.ValidateUtf8()) || Fail("text is not UTF-8");
    }

    bool Type(PlumeTypeId& out) noexcept {
        StringView name;
        if (!Text(name)) {
            return false;
        }

        auto found = PlumeTypeRegistry::Find(name);
        if (!found) {
            return Fail("a type name is not registered");
        }

        out = found.Value();
        return true;
    }

    // 역할을 읽어 out에 둔다. expected가 ParticleSpawn이면 ParticleSpawnInterpolated도 받는다(보간
    // 생성 — 08.18.3절).
    bool Role(PlumeScriptRole expected, PlumeScriptRole& out) noexcept {
        uint32 role = 0;
        if (!U32(role)) {
            return false;
        }

        if (role > static_cast<uint32>(PlumeScriptRole::SystemUpdate)) {
            return Fail("a script role is unknown");
        }

        out = static_cast<PlumeScriptRole>(role);
        const bool interpolated = expected == PlumeScriptRole::ParticleSpawn &&
                                  out == PlumeScriptRole::ParticleSpawnInterpolated;
        return out == expected || interpolated || Fail("script roles are out of order");
    }

    bool End() noexcept {
        return reader.AtEnd() || Fail("the section has bytes left over");
    }

    PlumeCompiledSection section;
    ByteReader reader;
    const char* cause = nullptr;
};

// 바이트 코드 하나를 script에 복사한다. 형식 오류는 cursor에, 할당 실패는 OutOfMemory다.
Result<bool> CompiledReadScript(CompiledReadCursor& cursor, PlumeScriptRole role,
                                PlumeCompiledScriptData& script) noexcept {
    Span<const uint8> bytecode;
    PlumeScriptRole read = role;
    if (!cursor.Role(role, read) || !cursor.Bytes(bytecode, CompiledReadBytecodeAlignment)) {
        return Result<bool>::Success(false);
    }

    if (bytecode.IsEmpty()) {
        return Result<bool>::Success(cursor.Fail("a bytecode is empty"));
    }

    script.role = read;
    if (!script.bytecode.TryAppend(bytecode)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<bool>::Success(true);
}

// 변수 목록으로 layout을 다시 만든다.
Result<bool> CompiledReadLayout(CompiledReadCursor& cursor, PlumeDataSetLayout& layout) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    for (uint32 index = 0; index < count; ++index) {
        StringView name;
        PlumeTypeId type;
        if (!cursor.Text(name) || !cursor.Type(type)) {
            return Result<bool>::Success(false);
        }

        auto added = layout.AddVariable(name, type);
        if (!added) {
            if (added.Error() == ErrorCode::OutOfMemory) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<bool>::Success(
                cursor.Fail("the layout cannot be rebuilt (duplicate or invalid variable)"));
        }
    }

    return Result<bool>::Success(true);
}

bool CompiledReadStateIndex(int32 index, const PlumeDataSetLayout& layout) noexcept {
    return index == CompiledReadNone || (index >= 0 && index < layout.VariableCount());
}

// 실행 상태 열(번호가 있으면)이 PlumeExecutionState 타입인가.
bool CompiledReadStateType(int32 index, const PlumeDataSetLayout& layout) noexcept {
    if (index == CompiledReadNone) {
        return true;
    }

    auto state = PlumeTypeRegistry::Find(PlumeExecutionStateTypeName);
    return state && layout.Variable(index).type == state.Value();
}

// 읽기 결과 전달이다(성공·형식 오류·할당 실패).
Result<void> CompiledReadFinish(Result<bool> read, CompiledReadCursor& cursor) noexcept {
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (!read.Value() || !cursor.End()) {
        return cursor.Corrupt();
    }

    return Result<void>::Success();
}

Result<bool> CompiledReadSystemScripts(CompiledReadCursor& cursor,
                                       PlumeCompiledSystemData& data) noexcept {
    auto spawn = CompiledReadScript(cursor, PlumeScriptRole::SystemSpawn, data.systemSpawn);
    if (!spawn || !spawn.Value()) {
        return spawn;
    }

    return CompiledReadScript(cursor, PlumeScriptRole::SystemUpdate, data.systemUpdate);
}

Result<bool> CompiledReadSystemLayout(CompiledReadCursor& cursor,
                                      PlumeCompiledSystemData& data) noexcept {
    auto layout = CompiledReadLayout(cursor, data.instanceLayout);
    if (!layout || !layout.Value()) {
        return layout;
    }

    if (!cursor.I32(data.systemExecutionState)) {
        return Result<bool>::Success(false);
    }

    if (!CompiledReadStateIndex(data.systemExecutionState, data.instanceLayout)) {
        return Result<bool>::Success(
            cursor.Fail("the system execution state index is outside the system layout"));
    }

    if (!CompiledReadStateType(data.systemExecutionState, data.instanceLayout)) {
        return Result<bool>::Success(
            cursor.Fail("an execution state column is not an execution state"));
    }

    auto stateType = PlumeTypeRegistry::Find(PlumeExecutionStateTypeName);
    if (!stateType) {
        return Result<bool>::Failure(stateType.Error());
    }

    // 결합 규칙(PlumeControlColumns)으로 다시 만든 번호와 같아야 한다(06.12.23절).
    return Result<bool>::Success(
        data.systemExecutionState ==
            PlumeFindSystemStateColumn(data.instanceLayout, stateType.Value()) ||
        cursor.Fail("an execution state index is not the bound column"));
}

// 이미터 하나다(이름 검사·겹침은 앞 이미터들과).
Result<bool> CompiledReadEmitter(CompiledReadCursor& cursor, PlumeCompiledSystemData& data,
                                 PlumeCompiledEmitterData& emitter) noexcept {
    StringView name;
    uint32 flags = 0;
    uint32 scripts = 0;
    if (!cursor.U64(emitter.id.high) || !cursor.U64(emitter.id.low) || !cursor.Text(name)) {
        return Result<bool>::Success(false);
    }

    if (!PlumeIsValidEmitterName(name)) {
        return Result<bool>::Success(cursor.Fail("an emitter name is not valid"));
    }

    for (const PlumeCompiledEmitterData& earlier : data.emitters) {
        if (earlier.id == emitter.id || EqualsIgnoringAsciiCase(earlier.name.View(), name)) {
            return Result<bool>::Success(cursor.Fail("an emitter id or name appears twice"));
        }
    }

    if (!emitter.name.TryAppend(name)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    if (!cursor.U32(flags) || !cursor.U32(scripts)) {
        return Result<bool>::Success(false);
    }

    if ((flags & ~CompiledReadKnownFlags) != 0) {
        return Result<bool>::Success(cursor.Fail("emitter flags have unknown bits"));
    }

    emitter.enabled = (flags & CompiledReadEnabledFlag) != 0;
    emitter.persistentIds = (flags & CompiledReadPersistentIdsFlag) != 0;
    if (!emitter.enabled && emitter.persistentIds) {
        return Result<bool>::Success(cursor.Fail("a disabled emitter has the persistent id flag"));
    }

    // 활성 이미터는 입자 생성·갱신 다음 처리기 스크립트다(처리기 수는 EventHandlers가 맞춘다).
    if (emitter.enabled ? scripts < CompiledReadEmitterScripts : scripts != 0) {
        return Result<bool>::Success(
            cursor.Fail("the emitter script count does not match its enabled flag"));
    }

    if (emitter.enabled) {
        auto spawn =
            CompiledReadScript(cursor, PlumeScriptRole::ParticleSpawn, emitter.particleSpawn);
        if (!spawn || !spawn.Value()) {
            return spawn;
        }

        auto update =
            CompiledReadScript(cursor, PlumeScriptRole::ParticleUpdate, emitter.particleUpdate);
        if (!update || !update.Value()) {
            return update;
        }

        for (uint32 index = CompiledReadEmitterScripts; index < scripts; ++index) {
            PlumeCompiledScriptData handler;
            auto read = CompiledReadScript(cursor, PlumeScriptRole::ParticleEvent, handler);
            if (!read || !read.Value()) {
                return read;
            }

            if (!emitter.eventHandlerScripts.TryPushBack(Move(handler))) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    // 단계 스크립트는 처리기 뒤에 따로 센다(08.32.9.1절 — 수는 GPU kernel 단계 구역이 맞춘다).
    uint32 stageScripts = 0;
    if (!cursor.U32(stageScripts)) {
        return Result<bool>::Success(false);
    }

    if (!emitter.enabled && stageScripts != 0) {
        return Result<bool>::Success(
            cursor.Fail("a disabled emitter has simulation stage scripts"));
    }

    if (stageScripts > CompiledReadMaxStages) {
        return Result<bool>::Success(cursor.Fail("an emitter has too many simulation stages"));
    }

    for (uint32 index = 0; index < stageScripts; ++index) {
        PlumeCompiledScriptData stage;
        auto read = CompiledReadScript(cursor, PlumeScriptRole::ParticleSimulationStage, stage);
        if (!read || !read.Value()) {
            return read;
        }

        if (!emitter.simStageScripts.TryPushBack(Move(stage))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    uint32 spawnInfos = 0;
    if (!cursor.I32(emitter.executionState) || !cursor.U32(spawnInfos)) {
        return Result<bool>::Success(false);
    }

    if (!CompiledReadStateIndex(emitter.executionState, data.instanceLayout)) {
        return Result<bool>::Success(
            cursor.Fail("an emitter execution state index is outside the system layout"));
    }

    if (!CompiledReadStateType(emitter.executionState, data.instanceLayout)) {
        return Result<bool>::Success(
            cursor.Fail("an execution state column is not an execution state"));
    }

    if (!emitter.enabled && (emitter.executionState != CompiledReadNone || spawnInfos != 0)) {
        return Result<bool>::Success(cursor.Fail("a disabled emitter has execution data"));
    }

    auto stateType = PlumeTypeRegistry::Find(PlumeExecutionStateTypeName);
    auto spawnInfoType = PlumeTypeRegistry::Find(PlumeSpawnInfoTypeName);
    if (!stateType) {
        return Result<bool>::Failure(stateType.Error());
    }

    if (!spawnInfoType) {
        return Result<bool>::Failure(spawnInfoType.Error());
    }

    const int32 boundState =
        emitter.enabled ? PlumeFindEmitterStateColumn(data.instanceLayout, emitter.name.View(),
                                                      stateType.Value())
                        : CompiledReadNone;
    if (emitter.executionState != boundState) {
        return Result<bool>::Success(
            cursor.Fail("an execution state index is not the bound column"));
    }

    int32 previous = CompiledReadNone;
    for (uint32 index = 0; index < spawnInfos; ++index) {
        int32 variable = 0;
        if (!cursor.I32(variable)) {
            return Result<bool>::Success(false);
        }

        if (variable < 0 || variable >= data.instanceLayout.VariableCount()) {
            return Result<bool>::Success(
                cursor.Fail("a spawn info index is outside the system layout"));
        }

        // 쓰기는 layout 차례로 모은다(06.12.11절) — 줄지 않고 겹치지 않는다.
        if (variable <= previous) {
            return Result<bool>::Success(cursor.Fail("spawn info indices are not in layout order"));
        }

        if (data.instanceLayout.Variable(variable).type != spawnInfoType.Value()) {
            return Result<bool>::Success(cursor.Fail("a spawn info column is not a spawn info"));
        }

        previous = variable;

        if (!emitter.spawnInfos.TryPushBack(variable)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 결합 규칙으로 다시 만든 목록과 정확히 같아야 한다: 다른 이미터의 열·빠진 열은 손상이다
    // (06.12.23절). 비활성 이미터는 위에서 빈 목록만 받았다.
    Array<int32> bound(detail::PlumeAllocator());
    if (emitter.enabled) {
        if (auto collected = PlumeCollectSpawnInfoColumns(data.instanceLayout, emitter.name.View(),
                                                          spawnInfoType.Value(), bound);
            !collected) {
            return Result<bool>::Failure(collected.Error());
        }
    }

    bool same = bound.Size() == emitter.spawnInfos.Size();
    for (usize index = 0; same && index < bound.Size(); ++index) {
        same = bound[index] == emitter.spawnInfos[index];
    }

    return Result<bool>::Success(same ||
                                 cursor.Fail("the spawn info list differs from the bound columns"));
}

Result<bool> CompiledReadEmitters(CompiledReadCursor& cursor,
                                  PlumeCompiledSystemData& data) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    for (uint32 index = 0; index < count; ++index) {
        PlumeCompiledEmitterData emitter;
        auto read = CompiledReadEmitter(cursor, data, emitter);
        if (!read || !read.Value()) {
            return read;
        }

        if (!data.emitters.TryPushBack(Move(emitter))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<bool>::Success(true);
}

Result<bool> CompiledReadParticleLayouts(CompiledReadCursor& cursor,
                                         PlumeCompiledSystemData& data) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    if (count != data.emitters.Size()) {
        return Result<bool>::Success(cursor.Fail("the emitter count differs from EmitterScripts"));
    }

    for (PlumeCompiledEmitterData& emitter : data.emitters) {
        auto layout = CompiledReadLayout(cursor, emitter.particleLayout);
        if (!layout || !layout.Value()) {
            return layout;
        }

        if (!emitter.enabled && emitter.particleLayout.VariableCount() != 0) {
            return Result<bool>::Success(cursor.Fail("a disabled emitter has particle attributes"));
        }

        emitter.particleLayout.SetRequiresPersistentIds(emitter.persistentIds);
    }

    return Result<bool>::Success(true);
}

Result<bool> CompiledReadLiveConstants(CompiledReadCursor& cursor,
                                       PlumeCompiledSystemData& data) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    // 정규 꼴: 즉시 상수가 없으면 구역이 없다.
    if (count == 0) {
        return Result<bool>::Success(cursor.Fail("an empty section is present"));
    }

    for (uint32 index = 0; index < count; ++index) {
        StringView name;
        PlumeTypeId type;
        Span<const uint8> defaultValue;
        Span<const uint8> value;
        if (!cursor.Text(name) || !cursor.Type(type) ||
            !cursor.Bytes(defaultValue, CompiledReadTextAlignment) ||
            !cursor.Bytes(value, CompiledReadTextAlignment)) {
            return Result<bool>::Success(false);
        }

        const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
        if (layout == nullptr || defaultValue.Size() != layout->valueBytes ||
            value.Size() != layout->valueBytes) {
            return Result<bool>::Success(
                cursor.Fail("a live constant value size does not match its type"));
        }

        for (const PlumeLiveConstant& earlier : data.liveConstants) {
            if (NameTextEquals(earlier.name.View(), name)) {
                return Result<bool>::Success(cursor.Fail("a live constant name appears twice"));
            }
        }

        PlumeLiveConstant constant(detail::PlumeAllocator());
        constant.type = type;
        if (!constant.name.TryAppend(name) || !constant.defaultValue.TryAppend(defaultValue) ||
            !constant.value.TryAppend(value) || !data.liveConstants.TryPushBack(Move(constant))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<bool>::Success(true);
}

// 스크립트 순서다(시스템 생성·갱신, 활성 이미터 slot 순서로 입자 생성·갱신·처리기 스크립트).
Result<void> CompiledReadScriptOrder(PlumeCompiledSystemData& data,
                                     Array<PlumeCompiledScriptData*>& scripts) noexcept {
    if (!scripts.TryPushBack(&data.systemSpawn) || !scripts.TryPushBack(&data.systemUpdate)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (PlumeCompiledEmitterData& emitter : data.emitters) {
        if (emitter.enabled && (!scripts.TryPushBack(&emitter.particleSpawn) ||
                                !scripts.TryPushBack(&emitter.particleUpdate))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (PlumeCompiledScriptData& handler : emitter.eventHandlerScripts) {
            if (!scripts.TryPushBack(&handler)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        // 단계 스크립트는 처리기 뒤다(08.32.9.1절).
        for (PlumeCompiledScriptData& stage : emitter.simStageScripts) {
            if (!scripts.TryPushBack(&stage)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    return Result<void>::Success();
}

// 한 스크립트의 생성기 데이터셋 번호(-1 뺌)가 1..n을 한 번씩 쓰는가(n = 그 스크립트를 쓰는 생성기
// 수 — 프로그램 데이터셋 수 1 + n은 런타임 로드가 본다, 08.21.4절).
bool CompiledReadDenseDataSets(Span<const PlumeCompiledEventGeneratorData> generators,
                               bool spawn) noexcept {
    bool seen[PlumeVmMaxDataSets] = {};
    int32 count = 0;
    for (const PlumeCompiledEventGeneratorData& generator : generators) {
        const int32 dataSet = spawn ? generator.spawnDataSet : generator.updateDataSet;
        if (dataSet == CompiledReadNone) {
            continue;
        }

        if (dataSet < CompiledReadFirstEventDataSet ||
            dataSet >= static_cast<int32>(PlumeVmMaxDataSets) || seen[dataSet]) {
            return false;
        }

        seen[dataSet] = true;
        ++count;
    }

    for (int32 dataSet = CompiledReadFirstEventDataSet; dataSet <= count; ++dataSet) {
        if (!seen[dataSet]) {
            return false;
        }
    }

    return true;
}

// 이미터 하나의 생성기들이다(이름 바이트 차례 — 겹침·빈 이름 없음).
Result<bool> CompiledReadGenerators(CompiledReadCursor& cursor,
                                    PlumeCompiledEmitterData& emitter) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    if (!emitter.enabled && count != 0) {
        return Result<bool>::Success(cursor.Fail("a disabled emitter has event generators"));
    }

    for (uint32 index = 0; index < count; ++index) {
        PlumeCompiledEventGeneratorData generator;
        StringView name;
        if (!cursor.Text(name)) {
            return Result<bool>::Success(false);
        }

        const bool ordered =
            emitter.eventGenerators.IsEmpty() ||
            StringView::CompareBytes(emitter.eventGenerators.Last().name.View(), name) < 0;
        if (name.IsEmpty() || !ordered) {
            return Result<bool>::Success(
                cursor.Fail("event generator names are empty, repeated or out of order"));
        }

        if (!generator.name.TryAppend(name)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        auto layout = CompiledReadLayout(cursor, generator.layout);
        if (!layout || !layout.Value()) {
            return layout;
        }

        if (generator.layout.VariableCount() == 0) {
            return Result<bool>::Success(cursor.Fail("an event generator layout is empty"));
        }

        if (!cursor.I32(generator.spawnDataSet) || !cursor.I32(generator.updateDataSet)) {
            return Result<bool>::Success(false);
        }

        if (generator.spawnDataSet == CompiledReadNone &&
            generator.updateDataSet == CompiledReadNone) {
            return Result<bool>::Success(cursor.Fail("an event generator is used by no script"));
        }

        if (!emitter.eventGenerators.TryPushBack(Move(generator))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    const Span<const PlumeCompiledEventGeneratorData> generators = emitter.eventGenerators.View();
    return Result<bool>::Success(
        (CompiledReadDenseDataSets(generators, true) &&
         CompiledReadDenseDataSets(generators, false)) ||
        cursor.Fail("event dataset numbers are out of range or not dense"));
}

Result<bool> CompiledReadEventGenerators(CompiledReadCursor& cursor,
                                         PlumeCompiledSystemData& data) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    if (count != data.emitters.Size()) {
        return Result<bool>::Success(cursor.Fail("the emitter count differs from EmitterScripts"));
    }

    for (PlumeCompiledEmitterData& emitter : data.emitters) {
        auto read = CompiledReadGenerators(cursor, emitter);
        if (!read || !read.Value()) {
            return read;
        }
    }

    return Result<bool>::Success(true);
}

// 처리기 하나다(원천은 생성기를 읽은 뒤라 모든 이미터의 생성기를 본다).
Result<bool> CompiledReadHandler(CompiledReadCursor& cursor, const PlumeCompiledSystemData& data,
                                 const PlumeCompiledEmitterData& emitter,
                                 PlumeCompiledEventHandlerData& handler) noexcept {
    uint32 mode = 0;
    uint32 flags = 0;
    if (!cursor.U64(handler.id.high) || !cursor.U64(handler.id.low) || !cursor.U32(mode) ||
        !cursor.I32(handler.spawnNumber) || !cursor.I32(handler.maxEventsPerFrame) ||
        !cursor.I32(handler.minSpawnNumber) || !cursor.U32(flags) ||
        !cursor.I32(handler.sourceEmitter) || !cursor.I32(handler.sourceGenerator)) {
        return Result<bool>::Success(false);
    }

    for (const PlumeCompiledEventHandlerData& earlier : emitter.eventHandlers) {
        if (earlier.id == handler.id) {
            return Result<bool>::Success(cursor.Fail("an event handler id appears twice"));
        }
    }

    if (mode >= CompiledReadHandlerModes) {
        return Result<bool>::Success(
            cursor.Fail("an event handler mode is unknown or SingleParticle"));
    }

    if (handler.spawnNumber < 0 || handler.maxEventsPerFrame < 0 || handler.minSpawnNumber < 0) {
        return Result<bool>::Success(cursor.Fail("an event handler count is negative"));
    }

    if ((flags & ~CompiledReadKnownHandlerFlags) != 0) {
        return Result<bool>::Success(cursor.Fail("event handler flags have unknown bits"));
    }

    handler.mode = static_cast<PlumeScriptExecutionMode>(mode);
    handler.randomSpawnNumber = (flags & CompiledReadRandomSpawnFlag) != 0;
    handler.updateInitialValues = (flags & CompiledReadUpdateInitialFlag) != 0;
    if (handler.sourceEmitter == CompiledReadNone) {
        return Result<bool>::Success(handler.sourceGenerator == CompiledReadNone ||
                                     cursor.Fail("a disabled event source has a generator"));
    }

    if (handler.sourceEmitter < 0 ||
        static_cast<usize>(handler.sourceEmitter) >= data.emitters.Size() ||
        !data.emitters[static_cast<usize>(handler.sourceEmitter)].enabled) {
        return Result<bool>::Success(
            cursor.Fail("an event handler source emitter is out of range or disabled"));
    }

    const PlumeCompiledEmitterData& source =
        data.emitters[static_cast<usize>(handler.sourceEmitter)];
    return Result<bool>::Success(
        (handler.sourceGenerator >= 0 &&
         static_cast<usize>(handler.sourceGenerator) < source.eventGenerators.Size()) ||
        cursor.Fail("an event handler source generator is out of range"));
}

Result<bool> CompiledReadEventHandlers(CompiledReadCursor& cursor,
                                       PlumeCompiledSystemData& data) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    if (count != data.emitters.Size()) {
        return Result<bool>::Success(cursor.Fail("the emitter count differs from EmitterScripts"));
    }

    for (PlumeCompiledEmitterData& emitter : data.emitters) {
        uint32 handlers = 0;
        if (!cursor.U32(handlers)) {
            return Result<bool>::Success(false);
        }

        // 비활성 이미터는 처리기가 없다(스크립트 수 비교보다 먼저 — 원인을 따로 알린다).
        if (!emitter.enabled && handlers != 0) {
            return Result<bool>::Success(cursor.Fail("a disabled emitter has event handlers"));
        }

        // 처리기와 처리기 스크립트는 차례로 짝이다.
        if (handlers != emitter.eventHandlerScripts.Size()) {
            return Result<bool>::Success(
                cursor.Fail("the event handler count differs from the handler scripts"));
        }

        for (uint32 index = 0; index < handlers; ++index) {
            PlumeCompiledEventHandlerData handler;
            auto read = CompiledReadHandler(cursor, data, emitter, handler);
            if (!read || !read.Value()) {
                return read;
            }

            if (!emitter.eventHandlers.TryPushBack(handler)) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    return Result<bool>::Success(true);
}

// static 변수 기록은 이름 글의 ASCII 대소문자 무시 순이고 같은 이름(대소문자만 다른 것 포함)이
// 없다. 타입은 int32 성분 하나(int·bool·enum)이고 bool 값은 0·1이다(10.17.2절). 표지는 bit 0
// (scriptsDiffer)만 쓴다(형식 판 11 — 10.19.4.3절).
Result<bool> CompiledReadStaticVariables(CompiledReadCursor& cursor,
                                         PlumeCompiledSystemData& data) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    // 정규 꼴: 기록이 없으면 구역이 없다.
    if (count == 0) {
        return Result<bool>::Success(cursor.Fail("an empty section is present"));
    }

    for (uint32 index = 0; index < count; ++index) {
        StringView name;
        PlumeTypeId type;
        int32 value = 0;
        uint32 flags = 0;
        if (!cursor.Text(name) || !cursor.Type(type) || !cursor.I32(value) || !cursor.U32(flags)) {
            return Result<bool>::Success(false);
        }

        if ((flags & ~PlumeStaticVariableScriptsDifferFlag) != 0) {
            return Result<bool>::Success(cursor.Fail("a static variable has unknown flags"));
        }

        const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
        if (layout == nullptr || layout->int32Offsets.Size() != 1 ||
            !layout->floatOffsets.IsEmpty() || !layout->halfOffsets.IsEmpty()) {
            return Result<bool>::Success(
                cursor.Fail("a static variable type is not a single int32 value"));
        }

        if (type == PlumeTypes::Bool && value != 0 && value != 1) {
            return Result<bool>::Success(cursor.Fail("a static bool value is not 0 or 1"));
        }

        if (!data.staticVariables.IsEmpty() &&
            CompareIgnoringAsciiCase(
                data.staticVariables[data.staticVariables.Size() - 1].name.View(), name) >= 0) {
            return Result<bool>::Success(
                cursor.Fail("static variable names are not in order or appear twice"));
        }

        PlumeCompiledStaticVariable variable(detail::PlumeAllocator());
        variable.type = type;
        variable.value = value;
        variable.scriptsDiffer = (flags & PlumeStaticVariableScriptsDifferFlag) != 0;
        if (!variable.name.TryAppend(name) || !data.staticVariables.TryPushBack(Move(variable))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<bool>::Success(true);
}

// 실행 순서는 활성 이미터 slot의 순열이다.
Result<bool> CompiledReadEmitterOrder(CompiledReadCursor& cursor,
                                      PlumeCompiledSystemData& data) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    usize enabled = 0;
    for (const PlumeCompiledEmitterData& emitter : data.emitters) {
        enabled += emitter.enabled ? 1 : 0;
    }

    if (count != enabled) {
        return Result<bool>::Success(
            cursor.Fail("the emitter order is not a permutation of the enabled emitters"));
    }

    for (uint32 index = 0; index < count; ++index) {
        int32 slot = 0;
        if (!cursor.I32(slot)) {
            return Result<bool>::Success(false);
        }

        bool valid = slot >= 0 && static_cast<usize>(slot) < data.emitters.Size() &&
                     data.emitters[static_cast<usize>(slot)].enabled;
        for (usize earlier = 0; valid && earlier < data.emitterOrder.Size(); ++earlier) {
            valid = data.emitterOrder[earlier] != slot;
        }

        if (!valid) {
            return Result<bool>::Success(
                cursor.Fail("the emitter order is not a permutation of the enabled emitters"));
        }

        if (!data.emitterOrder.TryPushBack(slot)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<bool>::Success(true);
}

// 타입의 uniform slot 수다(float·int32·half 성분).
uint32 CompiledReadSlotCount(PlumeTypeId type) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr) {
        return 0;
    }

    return static_cast<uint32>(layout->floatOffsets.Size() + layout->int32Offsets.Size() +
                               layout->halfOffsets.Size());
}

bool CompiledReadEmitterField(const PlumeCompiledSystemData& data,
                              const PlumeUniformSource& source) noexcept {
    if (source.kind == PlumeUniformSourceKind::Unbound) {
        return source.emitter == CompiledReadNone;
    }

    if (source.emitter == CompiledReadNone) {
        return true;
    }

    return source.emitter >= 0 && static_cast<usize>(source.emitter) < data.emitters.Size() &&
           data.emitters[source.emitter].enabled;
}

// 이전 값 uniform에 짝 현재 값 uniform이 있는가(8.18.3절 — 이름은 PREV_ 접두사를 뗀 짝 이름,
// 타입·근원 종류·index·emitter가 같다).
bool CompiledReadPreviousPaired(const PlumeCompiledScriptData& script,
                                const PlumeCompiledUniformData& previous) noexcept {
    const StringView name = previous.name.View();
    if (!name.StartsWith(PlumePreviousUniformPrefix, StringComparison::CaseSensitive)) {
        return false;
    }

    const usize prefix = PlumePreviousUniformPrefix.ByteCount();
    const StringView current = name.SliceBytes(prefix, name.ByteCount() - prefix);
    for (const PlumeCompiledUniformData& candidate : script.uniforms) {
        if (!candidate.source.previous && NameTextEquals(candidate.name.View(), current)) {
            return candidate.type == previous.type &&
                   candidate.source.kind == previous.source.kind &&
                   candidate.source.index == previous.source.index &&
                   candidate.source.emitter == previous.source.emitter;
        }
    }

    return false;
}

// 스크립트 하나의 uniform 표다(Engine·User index는 이름 표 번호 그대로 — 뒤에 바꾼다).
Result<bool> CompiledReadUniforms(CompiledReadCursor& cursor, const PlumeCompiledSystemData& data,
                                  PlumeCompiledScriptData& script) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    uint64 slotEnd = 0;
    for (uint32 index = 0; index < count; ++index) {
        StringView name;
        PlumeCompiledUniformData uniform(detail::PlumeAllocator());
        uint32 kind = 0;
        uint32 flags = 0;
        if (!cursor.Text(name) || !cursor.Type(uniform.type) || !cursor.U32(uniform.firstSlot) ||
            !cursor.U32(uniform.slotCount) || !cursor.U32(kind) ||
            !cursor.I32(uniform.source.index) || !cursor.I32(uniform.source.emitter) ||
            !cursor.U32(flags)) {
            return Result<bool>::Success(false);
        }

        if ((flags & ~PlumeUniformSourcePreviousFlag) != 0) {
            return Result<bool>::Success(cursor.Fail("a uniform source flag is unknown"));
        }

        uniform.source.previous = (flags & PlumeUniformSourcePreviousFlag) != 0;

        for (const PlumeCompiledUniformData& earlier : script.uniforms) {
            if (NameTextEquals(earlier.name.View(), name)) {
                return Result<bool>::Success(
                    cursor.Fail("a uniform name appears twice in a script"));
            }
        }

        if (uniform.slotCount != CompiledReadSlotCount(uniform.type)) {
            return Result<bool>::Success(
                cursor.Fail("a uniform slot count does not match its type"));
        }

        if (uniform.firstSlot < slotEnd) {
            return Result<bool>::Success(cursor.Fail("uniform slots overlap or are out of order"));
        }

        slotEnd = static_cast<uint64>(uniform.firstSlot) + uniform.slotCount;
        if (kind > static_cast<uint32>(PlumeUniformSourceKind::Collection)) {
            return Result<bool>::Success(cursor.Fail("a uniform source kind is unknown"));
        }

        uniform.source.kind = static_cast<PlumeUniformSourceKind>(kind);
        // 이전 값 근원은 보간 생성 스크립트의 Engine·User·InstanceAttribute·Collection만이다
        // (08.18.3절, 12.11.5절 PUD532).
        if (uniform.source.previous &&
            (script.role != PlumeScriptRole::ParticleSpawnInterpolated ||
             (uniform.source.kind != PlumeUniformSourceKind::Engine &&
              uniform.source.kind != PlumeUniformSourceKind::User &&
              uniform.source.kind != PlumeUniformSourceKind::InstanceAttribute &&
              uniform.source.kind != PlumeUniformSourceKind::Collection))) {
            return Result<bool>::Success(
                cursor.Fail("a previous-frame uniform source is not allowed here"));
        }

        if (!CompiledReadEmitterField(data, uniform.source)) {
            return Result<bool>::Success(
                cursor.Fail("a uniform source emitter does not match its kind"));
        }

        const int32 source = uniform.source.index;
        switch (uniform.source.kind) {
        case PlumeUniformSourceKind::InstanceAttribute:
            if (source < 0 || source >= data.instanceLayout.VariableCount()) {
                return Result<bool>::Success(
                    cursor.Fail("a uniform source index is out of range (instance attribute)"));
            }

            if (data.instanceLayout.Variable(source).type != uniform.type) {
                return Result<bool>::Success(
                    cursor.Fail("an instance attribute type differs from the system layout"));
            }

            break;
        case PlumeUniformSourceKind::LiveConstant:
            if (source < 0 || static_cast<usize>(source) >= data.liveConstants.Size()) {
                return Result<bool>::Success(
                    cursor.Fail("a uniform source index is out of range (live constant)"));
            }

            if (data.liveConstants[source].type != uniform.type) {
                return Result<bool>::Success(
                    cursor.Fail("a live constant type differs from its uniform"));
            }

            break;
        case PlumeUniformSourceKind::Unbound:
            if (source != CompiledReadNone) {
                return Result<bool>::Success(
                    cursor.Fail("a uniform source index is out of range (unbound)"));
            }

            break;
        default:
            break;
        }

        if (!uniform.name.TryAppend(name) || !script.uniforms.TryPushBack(Move(uniform))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const PlumeCompiledUniformData& previous : script.uniforms) {
        if (previous.source.previous && !CompiledReadPreviousPaired(script, previous)) {
            return Result<bool>::Success(
                cursor.Fail("a previous-frame uniform has no matching current uniform"));
        }
    }

    return Result<bool>::Success(true);
}

// 스크립트 하나의 인스턴스 매개변수 표다(8.15.4절 — Engine·User index는 이름 표 번호 그대로, 뒤에
// 바꾼다). 매개변수는 시스템 단계 스크립트에만 있고, 근원은 Engine·User·Collection·Unbound만이며,
// 타입은 데이터셋 열 타입이다. 목록 차례로 parameterLayout을 만들고 half 성분은 float 열로
// 넓힌다(형식 16 — Docs/Design/Plume/12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md
// 12.12.10절 PUD548).
Result<bool> CompiledReadInstanceParameters(CompiledReadCursor& cursor,
                                            const PlumeCompiledSystemData& data,
                                            PlumeCompiledScriptData& script) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    const bool systemStage =
        script.role == PlumeScriptRole::SystemSpawn || script.role == PlumeScriptRole::SystemUpdate;
    if (count != 0 && !systemStage) {
        return Result<bool>::Success(
            cursor.Fail("a particle stage script has instance parameters"));
    }

    for (uint32 index = 0; index < count; ++index) {
        StringView name;
        PlumeCompiledParameterData parameter(detail::PlumeAllocator());
        uint32 kind = 0;
        if (!cursor.Text(name) || !cursor.Type(parameter.type) || !cursor.U32(kind) ||
            !cursor.I32(parameter.source.index) || !cursor.I32(parameter.source.emitter)) {
            return Result<bool>::Success(false);
        }

        for (const PlumeCompiledParameterData& earlier : script.parameters) {
            if (NameTextEquals(earlier.name.View(), name)) {
                return Result<bool>::Success(
                    cursor.Fail("a parameter name appears twice in a script"));
            }
        }

        const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(parameter.type);
        if (layout == nullptr || !layout->IsDataSetType()) {
            return Result<bool>::Success(
                cursor.Fail("a parameter type cannot be a parameter column"));
        }

        if (kind != static_cast<uint32>(PlumeUniformSourceKind::Engine) &&
            kind != static_cast<uint32>(PlumeUniformSourceKind::User) &&
            kind != static_cast<uint32>(PlumeUniformSourceKind::Collection) &&
            kind != static_cast<uint32>(PlumeUniformSourceKind::Unbound)) {
            return Result<bool>::Success(cursor.Fail("a parameter source kind is not allowed"));
        }

        parameter.source.kind = static_cast<PlumeUniformSourceKind>(kind);
        if (!CompiledReadEmitterField(data, parameter.source)) {
            return Result<bool>::Success(
                cursor.Fail("a parameter source emitter does not match its kind"));
        }

        if (parameter.source.kind == PlumeUniformSourceKind::Unbound &&
            parameter.source.index != CompiledReadNone) {
            return Result<bool>::Success(
                cursor.Fail("a parameter source index is out of range (unbound)"));
        }

        auto added =
            script.parameterLayout.AddVariable(name, parameter.type, PlumeHalfColumns::Float);
        if (!added) {
            if (added.Error() == ErrorCode::OutOfMemory) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<bool>::Success(
                cursor.Fail("the parameter layout cannot be rebuilt (invalid variable)"));
        }

        if (!parameter.name.TryAppend(name) || !script.parameters.TryPushBack(Move(parameter))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<bool>::Success(true);
}

// 이름 표 한 줄이 가리키는 근원이다(엔진 상수 표 번호 또는 userNames 번호).
struct CompiledReadName {
    PlumeUniformSourceKind kind = PlumeUniformSourceKind::Unbound;
    int32 index = CompiledReadNone;
};

Result<bool> CompiledReadNameTable(CompiledReadCursor& cursor, PlumeCompiledSystemData& data,
                                   Array<CompiledReadName>& table) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    const Span<const PlumeEngineConstant> engine = PlumeEngineConstants();
    Array<StringView> seen(detail::PlumeAllocator());
    for (uint32 index = 0; index < count; ++index) {
        StringView name;
        if (!cursor.Text(name)) {
            return Result<bool>::Success(false);
        }

        for (const StringView earlier : seen) {
            if (earlier == name) {
                return Result<bool>::Success(cursor.Fail("a name table entry appears twice"));
            }
        }

        CompiledReadName entry;
        if (name.StartsWith(CompiledReadEnginePrefix, StringComparison::CaseSensitive) ||
            name.StartsWith(CompiledReadEmitterPrefix, StringComparison::CaseSensitive)) {
            // 정규 꼴은 표 이름 그대로다(FindPlumeEngineConstant는 대소문자를 구분한다 — 쓰기가 표
            // 이름을 쓴다).
            const PlumeEngineConstant* constant = FindPlumeEngineConstant(name);
            if (constant == nullptr) {
                return Result<bool>::Success(
                    cursor.Fail("an engine name is not in the engine constant table"));
            }

            entry = CompiledReadName{PlumeUniformSourceKind::Engine,
                                     static_cast<int32>(constant - engine.Data())};
        } else if (name.StartsWith(PlumeUserPrefix, StringComparison::CaseSensitive)) {
            String user(detail::PlumeAllocator());
            if (!user.TryAppend(name) || !data.userNames.TryPushBack(Move(user))) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            entry = CompiledReadName{PlumeUniformSourceKind::User,
                                     static_cast<int32>(data.userNames.Size() - 1)};
        } else {
            return Result<bool>::Success(
                cursor.Fail("a name table entry is neither an engine constant nor a User name"));
        }

        if (!seen.TryPushBack(name) || !table.TryPushBack(entry)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<bool>::Success(true);
}

// Engine·User 근원의 이름 표 번호를 근원 번호(엔진 상수 표·userNames)로 바꾼다. 엔진 값은 표
// 타입이 type과 같아야 하고, 이미터 값은 이미터 번호가 있어야 한다. 쓴 줄은 used에 표시한다.
Result<bool> CompiledReadResolveName(CompiledReadCursor& cursor, Span<const CompiledReadName> table,
                                     Array<uint8>& used, PlumeTypeId type,
                                     PlumeUniformSource& source) noexcept {
    if (source.kind != PlumeUniformSourceKind::Engine &&
        source.kind != PlumeUniformSourceKind::User) {
        return Result<bool>::Success(true);
    }

    if (source.index < 0 || static_cast<usize>(source.index) >= table.Size()) {
        return Result<bool>::Success(cursor.Fail("a source index is out of range (name table)"));
    }

    used[source.index] = 1;
    const CompiledReadName& entry = table[source.index];
    if (entry.kind != source.kind) {
        return Result<bool>::Success(
            cursor.Fail("a source kind does not match its name table entry"));
    }

    source.index = entry.index;
    if (source.kind != PlumeUniformSourceKind::Engine) {
        return Result<bool>::Success(true);
    }

    const PlumeEngineConstant& constant = PlumeEngineConstants()[source.index];
    auto constantType = PlumeEngineConstantType(constant);
    if (!constantType) {
        if (constantType.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<bool>::Success(cursor.Fail("an engine constant type is not registered"));
    }

    if (constantType.Value() != type) {
        return Result<bool>::Success(
            cursor.Fail("an engine constant type differs from the declared type"));
    }

    const bool emitterValue =
        constant.name.StartsWith(CompiledReadEmitterEnginePrefix,
                                 StringComparison::CaseSensitive) ||
        constant.name.StartsWith(CompiledReadEmitterPrefix, StringComparison::CaseSensitive);
    if (emitterValue && source.emitter == CompiledReadNone) {
        return Result<bool>::Success(cursor.Fail("an emitter engine value has no emitter"));
    }

    return Result<bool>::Success(true);
}

// 이름 표 뒤의 컬렉션 표와 컬렉션 매개변수 표다(Docs/Design/Plume/12-GameplayIntegration/
// 12.11-Pu11a1CollectionCompile.ko.md 12.11.7절). 컬렉션 표는 매개변수 표에서 처음 나온 차례이고
// 모든 컬렉션을 어떤 매개변수가 가리킨다.
Result<bool> CompiledReadCollections(CompiledReadCursor& cursor,
                                     PlumeCompiledSystemData& data) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    for (uint32 index = 0; index < count; ++index) {
        PlumeCompiledCollectionData collection(detail::PlumeAllocator());
        StringView space;
        if (!cursor.GuidValue(collection.asset.value) || !cursor.Text(space)) {
            return Result<bool>::Success(false);
        }

        if (collection.asset.IsNull()) {
            return Result<bool>::Success(cursor.Fail("a parameter collection asset is null"));
        }

        if (space.IsEmpty() || space.Contains(".", StringComparison::CaseSensitive)) {
            return Result<bool>::Success(
                cursor.Fail("a parameter collection namespace is empty or has a dot"));
        }

        for (const PlumeCompiledCollectionData& earlier : data.collections) {
            if (earlier.asset == collection.asset) {
                return Result<bool>::Success(
                    cursor.Fail("a parameter collection asset appears twice"));
            }

            if (EqualsIgnoringAsciiCase(earlier.collectionNamespace.View(), space)) {
                return Result<bool>::Success(
                    cursor.Fail("a parameter collection namespace appears twice"));
            }
        }

        if (!collection.collectionNamespace.TryAppend(space) ||
            !data.collections.TryPushBack(Move(collection))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    int32 nextCollection = 0;
    for (uint32 index = 0; index < count; ++index) {
        PlumeCompiledCollectionParameterData parameter(detail::PlumeAllocator());
        uint32 collection = 0;
        StringView name;
        if (!cursor.U32(collection) || !cursor.Text(name) || !cursor.Type(parameter.type)) {
            return Result<bool>::Success(false);
        }

        if (collection >= data.collections.Size()) {
            return Result<bool>::Success(
                cursor.Fail("a collection parameter collection is out of range"));
        }

        parameter.collection = static_cast<int32>(collection);
        if (parameter.collection > nextCollection) {
            return Result<bool>::Success(
                cursor.Fail("parameter collections are not in first use order"));
        }

        nextCollection += parameter.collection == nextCollection ? 1 : 0;
        // 이름은 NPC.<namespace>.<이름>이다(namespace는 ASCII 대소문자 무시 — 12.11.4절).
        const StringView space = data.collections[collection].collectionNamespace.View();
        const usize prefix = CompiledReadCollectionPrefix.ByteCount();
        const usize head = prefix + space.ByteCount() + 1;
        if (!name.StartsWith(CompiledReadCollectionPrefix, StringComparison::CaseSensitive) ||
            name.ByteCount() <= head ||
            !EqualsIgnoringAsciiCase(name.SliceBytes(prefix, space.ByteCount()), space) ||
            name.Data()[head - 1] != '.') {
            return Result<bool>::Success(
                cursor.Fail("a collection parameter name is not in its collection namespace"));
        }

        for (const PlumeCompiledCollectionParameterData& earlier : data.collectionParameters) {
            if (NameTextEquals(earlier.name.View(), name)) {
                return Result<bool>::Success(
                    cursor.Fail("a collection parameter name appears twice"));
            }
        }

        if (!parameter.name.TryAppend(name) ||
            !data.collectionParameters.TryPushBack(Move(parameter))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (static_cast<usize>(nextCollection) != data.collections.Size()) {
        return Result<bool>::Success(cursor.Fail("a parameter collection is not used"));
    }

    return Result<bool>::Success(true);
}

// uniform·매개변수 하나의 Collection 근원 검사다(12.11.7절 — index 범위, 이름은 Name 규칙으로 그
// 매개변수 이름과 같음(이전 값 uniform은 PREV_를 뗀 이름), 타입이 같음).
bool CompiledReadCollectionSource(CompiledReadCursor& cursor, const PlumeCompiledSystemData& data,
                                  StringView name, PlumeTypeId type,
                                  const PlumeUniformSource& source) noexcept {
    const int32 index = source.index;
    if (index < 0 || static_cast<usize>(index) >= data.collectionParameters.Size()) {
        return cursor.Fail("a source index is out of range (collection parameter)");
    }

    if (source.previous) {
        const usize prefix = PlumePreviousUniformPrefix.ByteCount();
        name = name.SliceBytes(prefix, name.ByteCount() - prefix);
    }

    const PlumeCompiledCollectionParameterData& parameter =
        data.collectionParameters[static_cast<usize>(index)];
    if (!NameTextEquals(parameter.name.View(), name)) {
        return cursor.Fail("a collection source name differs from its collection parameter");
    }

    return parameter.type == type ||
           cursor.Fail("a collection source type differs from its collection parameter");
}

Result<bool> CompiledReadParameters(CompiledReadCursor& cursor, PlumeCompiledSystemData& data,
                                    Span<PlumeCompiledScriptData* const> scripts) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    if (count != scripts.Size()) {
        return Result<bool>::Success(
            cursor.Fail("the script count does not match the active scripts"));
    }

    for (PlumeCompiledScriptData* script : scripts) {
        auto read = CompiledReadUniforms(cursor, data, *script);
        if (!read || !read.Value()) {
            return read;
        }

        read = CompiledReadInstanceParameters(cursor, data, *script);
        if (!read || !read.Value()) {
            return read;
        }
    }

    Array<CompiledReadName> table(detail::PlumeAllocator());
    auto names = CompiledReadNameTable(cursor, data, table);
    if (!names || !names.Value()) {
        return names;
    }

    auto collections = CompiledReadCollections(cursor, data);
    if (!collections || !collections.Value()) {
        return collections;
    }

    Array<uint8> used(detail::PlumeAllocator());
    if (!used.TryResize(table.Size())) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint8& flag : used) {
        flag = 0;
    }

    for (PlumeCompiledScriptData* script : scripts) {
        const bool systemStage = script->role == PlumeScriptRole::SystemSpawn ||
                                 script->role == PlumeScriptRole::SystemUpdate;
        for (PlumeCompiledUniformData& uniform : script->uniforms) {
            if (uniform.source.kind == PlumeUniformSourceKind::Collection) {
                // 시스템 단계의 컬렉션 읽기는 인스턴스 매개변수다(형식 16 — 12.12.10절).
                if (systemStage) {
                    return Result<bool>::Success(
                        cursor.Fail("a system stage uniform reads a parameter collection"));
                }

                if (!CompiledReadCollectionSource(cursor, data, uniform.name.View(), uniform.type,
                                                  uniform.source)) {
                    return Result<bool>::Success(false);
                }

                continue;
            }

            auto resolved =
                CompiledReadResolveName(cursor, table.View(), used, uniform.type, uniform.source);
            if (!resolved || !resolved.Value()) {
                return resolved;
            }
        }

        for (PlumeCompiledParameterData& parameter : script->parameters) {
            if (parameter.source.kind == PlumeUniformSourceKind::Collection) {
                if (!CompiledReadCollectionSource(cursor, data, parameter.name.View(),
                                                  parameter.type, parameter.source)) {
                    return Result<bool>::Success(false);
                }

                continue;
            }

            auto resolved = CompiledReadResolveName(cursor, table.View(), used, parameter.type,
                                                    parameter.source);
            if (!resolved || !resolved.Value()) {
                return resolved;
            }
        }
    }

    // 정규 꼴: 이름 표 줄은 모두 어떤 uniform·매개변수가 가리킨다.
    for (const uint8 flag : used) {
        if (flag == 0) {
            return Result<bool>::Success(cursor.Fail("a name table entry is not used"));
        }
    }

    return Result<bool>::Success(true);
}

Result<bool> CompiledReadStats(CompiledReadCursor& cursor,
                               Span<PlumeCompiledScriptData* const> scripts) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    if (count != scripts.Size()) {
        return Result<bool>::Success(
            cursor.Fail("the stats script count differs from ParameterLayouts"));
    }

    for (PlumeCompiledScriptData* script : scripts) {
        PlumeCompiledScriptStats& stats = script->stats;
        if (!cursor.U32(stats.instructionCount) || !cursor.U32(stats.registerCount) ||
            !cursor.U32(stats.literalCount) || !cursor.U32(stats.uniformCount) ||
            !cursor.U32(stats.bytecodeBytes)) {
            return Result<bool>::Success(false);
        }

        if (stats.bytecodeBytes != script->bytecode.Size()) {
            return Result<bool>::Success(
                cursor.Fail("the stats bytecode size differs from the bytecode"));
        }

        // uniform slot은 바이트 코드 uniform 수 안이다(실행 쪽이 그 크기로 버퍼를 잡는다).
        for (const PlumeCompiledUniformData& uniform : script->uniforms) {
            if (static_cast<uint64>(uniform.firstSlot) + uniform.slotCount > stats.uniformCount) {
                return Result<bool>::Success(
                    cursor.Fail("uniform slots run past the stats uniform count"));
            }
        }
    }

    return Result<bool>::Success(true);
}

// 단계 반복 정보 엔진 상수(Engine.SimulationStage.* — 08.32.6절 PUD513)의 근원인가.
bool CompiledReadIsStageConstant(const PlumeUniformSource& source) noexcept {
    const Span<const PlumeEngineConstant> constants = PlumeEngineConstants();
    if (source.kind != PlumeUniformSourceKind::Engine || source.index < 0 ||
        static_cast<usize>(source.index) >= constants.Size()) {
        return false;
    }

    auto engine = PlumeFindEngineValue(constants[static_cast<usize>(source.index)].name);
    return engine && (engine.Value() == PlumeEngineValue::SimStageIterationIndex ||
                      engine.Value() == PlumeEngineValue::SimStageNumIterations ||
                      engine.Value() == PlumeEngineValue::SimStageLoopIndex ||
                      engine.Value() == PlumeEngineValue::SimStageNumLoops);
}

// 단계 반복 정보 상수는 단계 스크립트만 읽고, 단계 thread 값으로 골라져야 한다(CPU 엔진 값 채우기는
// 이 넷을 다루지 않아 0이 된다 — 조용한 대체 금지, 08.32.9.4절). 아니면 false다.
bool CompiledReadStageConstantsPlaced(const PlumeCompiledSystemData& data) noexcept {
    const auto none = [](const PlumeCompiledScriptData& script) noexcept {
        for (const PlumeCompiledUniformData& uniform : script.uniforms) {
            if (CompiledReadIsStageConstant(uniform.source)) {
                return false;
            }
        }

        return true;
    };

    if (!none(data.systemSpawn) || !none(data.systemUpdate)) {
        return false;
    }

    for (usize index = 0; index < data.emitters.Size(); ++index) {
        const PlumeCompiledEmitterData& emitter = data.emitters[index];
        if (!none(emitter.particleSpawn) || !none(emitter.particleUpdate)) {
            return false;
        }

        for (const PlumeCompiledScriptData& handler : emitter.eventHandlerScripts) {
            if (!none(handler)) {
                return false;
            }
        }

        for (const PlumeCompiledScriptData& stage : emitter.simStageScripts) {
            for (const PlumeCompiledUniformData& uniform : stage.uniforms) {
                PlumeGpuThreadValue value = PlumeGpuThreadValue::ExecutionCount;
                if (CompiledReadIsStageConstant(uniform.source) &&
                    !PlumeSelectGpuStageThreadValue(uniform.source, uniform.slotCount,
                                                    static_cast<int32>(index), value)) {
                    return false;
                }
            }
        }
    }

    return true;
}

// 포트 결합 구역 스크립트마다의 이미터 slot이다(CompiledReadScriptOrder와 같은 차례 — 시스템
// 스크립트는 -1, 이미터는 입자 생성·갱신·처리기·단계).
Result<void> CompiledReadScriptSlots(const PlumeCompiledSystemData& data,
                                     Array<int32>& slots) noexcept {
    if (!slots.TryPushBack(CompiledReadNone) || !slots.TryPushBack(CompiledReadNone)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < data.emitters.Size(); ++index) {
        const PlumeCompiledEmitterData& emitter = data.emitters[index];
        const int32 slot = static_cast<int32>(index);
        if (emitter.enabled && (!slots.TryPushBack(slot) || !slots.TryPushBack(slot))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const usize particleScripts =
            emitter.eventHandlerScripts.Size() + emitter.simStageScripts.Size();
        for (usize script = 0; script < particleScripts; ++script) {
            if (!slots.TryPushBack(slot)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    return Result<void>::Success();
}

// 활성 이미터 이름이면 참이다(대소문자 무시 — 이미터 이름 규칙).
bool CompiledReadEnabledEmitterName(const PlumeCompiledSystemData& data, StringView name) noexcept {
    for (const PlumeCompiledEmitterData& emitter : data.emitters) {
        if (emitter.enabled && EqualsIgnoringAsciiCase(emitter.name.View(), name)) {
            return true;
        }
    }

    return false;
}

// Parameter 원소 이름은 mapRead이거나 mapRead 뒤에 '#'과 2 이상의 수(앞 0 없음)다(9.8.3절 이름).
bool CompiledReadParameterPortName(StringView name, StringView mapRead) noexcept {
    if (name == mapRead) {
        return true;
    }

    const usize base = mapRead.ByteCount();
    if (name.ByteCount() < base + CompiledReadPortSuffixMinimum ||
        name.SliceBytes(0, base) != mapRead || name.Data()[base] != '#') {
        return false;
    }

    const StringView digits = name.SliceBytes(base + 1, name.ByteCount() - base - 1);
    if (digits.Data()[0] == '0' || (digits.ByteCount() == 1 && digits.Data()[0] == '1')) {
        return false;
    }

    for (usize index = 0; index < digits.ByteCount(); ++index) {
        if (digits.Data()[index] < '0' || digits.Data()[index] > '9') {
            return false;
        }
    }

    return true;
}

// 포트 타입 이름이다. 원인 로그는 등록 안 된 이름과 포트 아닌 타입을 나눈다(9.8.8절 읽기 검사).
bool CompiledReadPortType(CompiledReadCursor& cursor, PlumeTypeId& out) noexcept {
    StringView name;
    if (!cursor.Text(name)) {
        return false;
    }

    auto found = PlumeTypeRegistry::Find(name);
    if (!found) {
        return cursor.Fail("a port type name is not registered");
    }

    if (PlumePortRegistry::Find(found.Value()) == nullptr) {
        return cursor.Fail("a port type name is not a port class");
    }

    out = found.Value();
    return true;
}

// 포트 원소 칸의 정합이다(kind·owner·slot·근원 칸·sourceEmitter — slot은 스크립트의 이미터).
bool CompiledReadPortFields(CompiledReadCursor& cursor, const PlumeCompiledSystemData& data,
                            int32 slot, const PlumeCompiledPortData& port) noexcept {
    const bool node = port.kind == PlumeCompiledPortKind::Node;
    if (node && port.owner != PlumePortOwnerKind::System &&
        port.owner != PlumePortOwnerKind::Emitter && port.owner != PlumePortOwnerKind::Script) {
        return cursor.Fail("a node port owner was not composed");
    }

    if (!node && port.owner != PlumePortOwnerKind::None) {
        return cursor.Fail("a parameter port has an owner");
    }

    if (node && (port.node == Guid() || !port.mapRead.IsEmpty())) {
        return cursor.Fail("a node port has no node or has a map read name");
    }

    if (!node && (port.mapRead.IsEmpty() || port.node != Guid() || !port.script.IsNull() ||
                  port.scriptVersion != Guid())) {
        return cursor.Fail("a parameter port has no map read name or has a source document");
    }

    if (slot != CompiledReadNone && port.owner == PlumePortOwnerKind::System) {
        return cursor.Fail("an emitter script port has a system owner");
    }

    const bool emitterOwner = port.owner == PlumePortOwnerKind::Emitter;
    const usize emitterCount = data.emitters.Size();
    if (emitterOwner && (port.emitter < 0 || static_cast<usize>(port.emitter) >= emitterCount ||
                         !data.emitters[static_cast<usize>(port.emitter)].enabled)) {
        return cursor.Fail("a port emitter slot is out of range or disabled");
    }

    if (!emitterOwner && port.emitter != CompiledReadNone) {
        return cursor.Fail("a port emitter slot is set without an emitter owner");
    }

    const bool scriptOwner = port.owner == PlumePortOwnerKind::Script;
    const bool scriptSet = !port.script.IsNull() || port.scriptVersion != Guid();
    const bool scriptFull = !port.script.IsNull() && port.scriptVersion != Guid();
    if ((scriptOwner && !scriptFull) || (!scriptOwner && scriptSet)) {
        return cursor.Fail("a port script or script version does not match its owner");
    }

    if (slot != CompiledReadNone && emitterOwner && port.emitter != slot) {
        return cursor.Fail("an emitter script port belongs to another emitter");
    }

    const StringView source = port.sourceEmitter.View();
    if (slot != CompiledReadNone &&
        !EqualsIgnoringAsciiCase(source, data.emitters[static_cast<usize>(slot)].name.View())) {
        return cursor.Fail("an emitter script port source emitter is not its emitter");
    }

    if (slot == CompiledReadNone && !source.IsEmpty() &&
        !CompiledReadEnabledEmitterName(data, source)) {
        return cursor.Fail("a system script port source emitter is not an enabled emitter");
    }

    if (emitterOwner && !EqualsIgnoringAsciiCase(
                            source, data.emitters[static_cast<usize>(port.emitter)].name.View())) {
        return cursor.Fail("an emitter port source emitter is not its slot emitter");
    }

    return true;
}

// 포트 원소 하나를 읽어 ports에 더한다(앞 원소들과의 이름 겹침 포함). slot은 스크립트의 이미터다.
Result<bool> CompiledReadPort(CompiledReadCursor& cursor, const PlumeCompiledSystemData& data,
                              int32 slot, Array<PlumeCompiledPortData>& ports) noexcept {
    PlumeCompiledPortData port(detail::PlumeAllocator());
    StringView name;
    uint8 kind = 0;
    uint8 owner = 0;
    StringView mapRead;
    uint32 writeCount = 0;
    if (!cursor.Text(name) || !CompiledReadPortType(cursor, port.type) || !cursor.U8(kind) ||
        !cursor.U8(owner) || !cursor.Zero16() || !cursor.I32(port.emitter) ||
        !cursor.GuidValue(port.script.value) || !cursor.GuidValue(port.scriptVersion) ||
        !cursor.GuidValue(port.node) || !cursor.Text(mapRead) || !cursor.U32(writeCount)) {
        return Result<bool>::Success(false);
    }

    if (kind != static_cast<uint8>(PlumeCompiledPortKind::Node) &&
        kind != static_cast<uint8>(PlumeCompiledPortKind::Parameter)) {
        return Result<bool>::Success(cursor.Fail("a port kind is unknown"));
    }

    if (owner > static_cast<uint8>(PlumePortOwnerKind::Emitter)) {
        return Result<bool>::Success(cursor.Fail("a port owner is unknown"));
    }

    port.kind = static_cast<PlumeCompiledPortKind>(kind);
    port.owner = static_cast<PlumePortOwnerKind>(owner);
    if (!port.name.TryAppend(name) || !port.mapRead.TryAppend(mapRead)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    if (writeCount != 0 && slot != CompiledReadNone) {
        return Result<bool>::Success(cursor.Fail("an emitter script port has map writes"));
    }

    for (uint32 index = 0; index < writeCount; ++index) {
        StringView write;
        if (!cursor.Text(write)) {
            return Result<bool>::Success(false);
        }

        if (write.IsEmpty()) {
            return Result<bool>::Success(cursor.Fail("a port map write name is empty"));
        }

        for (const String& earlier : port.mapWrites) {
            if (EqualsIgnoringAsciiCase(earlier.View(), write)) {
                return Result<bool>::Success(cursor.Fail("a port map write name appears twice"));
            }
        }

        String text(detail::PlumeAllocator());
        if (!text.TryAppend(write) || !port.mapWrites.TryPushBack(Move(text))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    StringView source;
    if (!cursor.Text(source) || !cursor.U32(port.source)) {
        return Result<bool>::Success(false);
    }

    if (!port.sourceEmitter.TryAppend(source)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    if (!CompiledReadPortFields(cursor, data, slot, port)) {
        return Result<bool>::Success(false);
    }

    if (name.IsEmpty()) {
        return Result<bool>::Success(cursor.Fail("a port name is empty"));
    }

    for (const PlumeCompiledPortData& earlier : ports) {
        if (EqualsIgnoringAsciiCase(earlier.name.View(), name)) {
            return Result<bool>::Success(cursor.Fail("a port name appears twice"));
        }
    }

    if (port.kind == PlumeCompiledPortKind::Parameter &&
        !CompiledReadParameterPortName(name, mapRead)) {
        return Result<bool>::Success(
            cursor.Fail("a parameter port name is not its map read name or a numbered copy"));
    }

    if (!ports.TryPushBack(Move(port))) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<bool>::Success(true);
}

// 두 가변 핀 목록이 (이름, 타입) 차례까지 같으면 참이다.
bool CompiledReadSameVariadic(const Array<PlumeCompiledVariadicPin>& left,
                              const Array<PlumeCompiledVariadicPin>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].name.View() != right[index].name.View() ||
            left[index].type.View() != right[index].type.View()) {
            return false;
        }
    }

    return true;
}

// 두 외부 함수 선언이 같은 (포트, 함수, specifier 값, 가변 핀)이면 참이다.
bool CompiledReadSameExternal(const PlumeCompiledExternalData& left,
                              const PlumeCompiledExternalData& right) noexcept {
    if (left.port != right.port || left.function.View() != right.function.View() ||
        left.specifiers.Size() != right.specifiers.Size()) {
        return false;
    }

    for (usize index = 0; index < left.specifiers.Size(); ++index) {
        if (left.specifiers[index].value.View() != right.specifiers[index].value.View()) {
            return false;
        }
    }

    return CompiledReadSameVariadic(left.variadicInputs, right.variadicInputs) &&
           CompiledReadSameVariadic(left.variadicOutputs, right.variadicOutputs);
}

// 가변 핀 목록 하나를 읽는다(버전 17 — 12.15.3절). 가변 flag가 없는 방향은 비어야 하고, 이름은
// 비지 않으며, 타입은 함수가 받는 값 타입이다. 같은 목록 안 이름은 대소문자를 무시하고 한 번이다.
Result<bool> CompiledReadVariadic(CompiledReadCursor& cursor, const PlumePortFunction& described,
                                  bool allowed, Array<PlumeCompiledVariadicPin>& out) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    if (count != 0 && !allowed) {
        return Result<bool>::Success(
            cursor.Fail("an external has variadic pins its function does not take"));
    }

    for (uint32 index = 0; index < count; ++index) {
        StringView name;
        StringView type;
        if (!cursor.Text(name) || !cursor.Text(type)) {
            return Result<bool>::Success(false);
        }

        auto found = PlumeTypeRegistry::Find(type);
        const PlumeTypeLayout* layout = found ? PlumeTypeRegistry::Layout(found.Value()) : nullptr;
        bool accepted = described.variadicTypes.IsEmpty();
        for (const StringView allowedType : described.variadicTypes) {
            accepted = accepted || allowedType == type;
        }

        if (name.IsEmpty() || layout == nullptr || !layout->IsDataSetType() || !accepted) {
            return Result<bool>::Success(cursor.Fail("a variadic pin has no name or a bad type"));
        }

        for (const PlumeCompiledVariadicPin& earlier : out) {
            if (EqualsIgnoringAsciiCase(earlier.name.View(), name)) {
                return Result<bool>::Success(cursor.Fail("a variadic pin name appears twice"));
            }
        }

        PlumeCompiledVariadicPin pin(detail::PlumeAllocator());
        if (!pin.name.TryAppend(name) || !pin.type.TryAppend(type) || !out.TryPushBack(Move(pin))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<bool>::Success(true);
}

// 외부 함수 선언 하나를 읽어 script.externals에 더한다(포트 서술과 대조).
Result<bool> CompiledReadExternal(CompiledReadCursor& cursor,
                                  PlumeCompiledScriptData& script) noexcept {
    PlumeCompiledExternalData external(detail::PlumeAllocator());
    StringView function;
    uint32 specifierCount = 0;
    if (!cursor.U16(external.port) || !cursor.Zero16() || !cursor.Text(function) ||
        !cursor.U32(external.functionVersion) || !cursor.U32(specifierCount)) {
        return Result<bool>::Success(false);
    }

    if (external.port >= script.ports.Size()) {
        return Result<bool>::Success(cursor.Fail("an external port index is out of range"));
    }

    const PlumePortFunction* described =
        PlumePortRegistry::FindFunction(script.ports[external.port].type, function);
    if (described == nullptr) {
        return Result<bool>::Success(
            cursor.Fail("an external function is not in its port description"));
    }

    if (external.functionVersion != described->version) {
        return Result<bool>::Success(cursor.Fail("an external function version does not match"));
    }

    // 태그 생성 함수는 서명 specifier 뒤에 컴파일러가 더한 CompilerTagKey 하나가 있다(9.19.3절 4).
    const usize signatureCount = described->specifiers.Size();
    const bool generator =
        HasPlumePortFunctionFlag(described->flags, PlumePortFunctionFlags::CompileTagGenerator);
    if (specifierCount != signatureCount + (generator ? 1u : 0u)) {
        return Result<bool>::Success(
            cursor.Fail("external specifiers do not match the function signature"));
    }

    if (!external.function.TryAppend(function)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < specifierCount; ++index) {
        StringView key;
        StringView value;
        if (!cursor.Text(key) || !cursor.Text(value)) {
            return Result<bool>::Success(false);
        }

        const StringView expected = index < signatureCount ? described->specifiers[index].key
                                                           : PlumeCompilerTagKeySpecifier;
        if (key != expected) {
            return Result<bool>::Success(
                cursor.Fail("external specifier keys are not in signature order"));
        }

        if (index >= signatureCount && value.IsEmpty()) {
            return Result<bool>::Success(cursor.Fail("a compiler tag key is empty"));
        }

        PlumeCompiledSpecifierData pair(detail::PlumeAllocator());
        if (!pair.key.TryAppend(key) || !pair.value.TryAppend(value) ||
            !external.specifiers.TryPushBack(Move(pair))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    auto inputs = CompiledReadVariadic(
        cursor, *described,
        HasPlumePortFunctionFlag(described->flags, PlumePortFunctionFlags::VariadicInputs),
        external.variadicInputs);
    if (!inputs || !inputs.Value()) {
        return inputs;
    }

    auto outputs = CompiledReadVariadic(
        cursor, *described,
        HasPlumePortFunctionFlag(described->flags, PlumePortFunctionFlags::VariadicOutputs),
        external.variadicOutputs);
    if (!outputs || !outputs.Value()) {
        return outputs;
    }

    for (const PlumeCompiledExternalData& earlier : script.externals) {
        if (CompiledReadSameExternal(earlier, external)) {
            return Result<bool>::Success(cursor.Fail("an external declaration appears twice"));
        }
    }

    if (!script.externals.TryPushBack(Move(external))) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<bool>::Success(true);
}

// 포트 결합 구역이다(09.8.8절 — 스크립트 차례는 ParameterLayouts와 같다). 구역이 있으면 원소가
// 하나 이상이다(정규 꼴).
Result<bool> CompiledReadPortBindings(CompiledReadCursor& cursor,
                                      const PlumeCompiledSystemData& data,
                                      Span<PlumeCompiledScriptData* const> scripts,
                                      Span<const int32> slots) noexcept {
    usize total = 0;
    for (usize index = 0; index < scripts.Size(); ++index) {
        PlumeCompiledScriptData& script = *scripts[index];
        uint32 portCount = 0;
        if (!cursor.U32(portCount)) {
            return Result<bool>::Success(false);
        }

        if (portCount > PlumeMaxScriptPorts) {
            return Result<bool>::Success(cursor.Fail("a script has more ports than the limit"));
        }

        for (uint32 port = 0; port < portCount; ++port) {
            auto read = CompiledReadPort(cursor, data, slots[index], script.ports);
            if (!read || !read.Value()) {
                return read;
            }
        }

        uint32 externalCount = 0;
        if (!cursor.U32(externalCount)) {
            return Result<bool>::Success(false);
        }

        if (externalCount > PlumeVmMaxExternals) {
            return Result<bool>::Success(
                cursor.Fail("a script has more external functions than the limit"));
        }

        for (uint32 external = 0; external < externalCount; ++external) {
            auto read = CompiledReadExternal(cursor, script);
            if (!read || !read.Value()) {
                return read;
            }
        }

        total += portCount;
    }

    if (total == 0) {
        return Result<bool>::Success(cursor.Fail("an empty section is present"));
    }

    return Result<bool>::Success(true);
}

// 포트 근원 하나를 읽어 data.portSources에 더한다(9.9.4절 — 원소와의 대조는 뒤에서).
Result<bool> CompiledReadPortSource(CompiledReadCursor& cursor,
                                    PlumeCompiledSystemData& data) noexcept {
    PlumeCompiledPortSourceData source(detail::PlumeAllocator());
    uint8 kind = 0;
    uint8 reserved = 0;
    StringView name;
    if (!cursor.U8(kind) || !cursor.U8(reserved) || !cursor.Zero16()) {
        return Result<bool>::Success(false);
    }

    if (reserved != 0) {
        return Result<bool>::Success(cursor.Fail("a reserved field is not zero"));
    }

    if (kind != static_cast<uint8>(PlumePortSourceKind::User) &&
        kind != static_cast<uint8>(PlumePortSourceKind::Object) &&
        kind != static_cast<uint8>(PlumePortSourceKind::Collection)) {
        return Result<bool>::Success(cursor.Fail("a port source kind is unknown"));
    }

    if (!CompiledReadPortType(cursor, source.type) || !cursor.Text(name) ||
        !cursor.I32(source.script) || !cursor.I32(source.element)) {
        return Result<bool>::Success(false);
    }

    source.kind = static_cast<PlumePortSourceKind>(kind);
    if (!source.name.TryAppend(name)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    if (source.kind == PlumePortSourceKind::User) {
        if (!name.StartsWith(PlumeUserPrefix)) {
            return Result<bool>::Success(cursor.Fail("a user port source is not a User. name"));
        }

        if (source.script != CompiledReadNone || source.element != CompiledReadNone) {
            return Result<bool>::Success(cursor.Fail("a user port source has an origin element"));
        }

        for (const PlumeCompiledPortSourceData& earlier : data.portSources) {
            if (earlier.kind == PlumePortSourceKind::User &&
                EqualsIgnoringAsciiCase(earlier.name.View(), name)) {
                return Result<bool>::Success(cursor.Fail("a user port source appears twice"));
            }
        }
    }

    // 컬렉션 근원은 같은 이름(Name 규칙)·타입의 컬렉션 매개변수를 가리킨다(12.11.7절).
    if (source.kind == PlumePortSourceKind::Collection) {
        if (source.script != CompiledReadNone || source.element != CompiledReadNone) {
            return Result<bool>::Success(
                cursor.Fail("a collection port source has an origin element"));
        }

        bool declared = false;
        for (const PlumeCompiledCollectionParameterData& parameter : data.collectionParameters) {
            declared = declared || (parameter.type == source.type &&
                                    NameTextEquals(parameter.name.View(), name));
        }

        if (!declared) {
            return Result<bool>::Success(
                cursor.Fail("a collection port source has no collection parameter"));
        }

        for (const PlumeCompiledPortSourceData& earlier : data.portSources) {
            if (earlier.kind == PlumePortSourceKind::Collection &&
                NameTextEquals(earlier.name.View(), name)) {
                return Result<bool>::Success(cursor.Fail("a collection port source appears twice"));
            }
        }
    }

    if (!data.portSources.TryPushBack(Move(source))) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<bool>::Success(true);
}

// 두 Node 원소의 origin 칸(owner·emitter·script·scriptVersion·node·sourceEmitter)이 같은가.
bool CompiledReadSameOrigin(const PlumeCompiledPortData& left,
                            const PlumeCompiledPortData& right) noexcept {
    return left.owner == right.owner && left.emitter == right.emitter &&
           left.script == right.script && left.scriptVersion == right.scriptVersion &&
           left.node == right.node && left.sourceEmitter.View() == right.sourceEmitter.View();
}

// 입자 생성 역할(보간 생성 포함)인가.
bool CompiledReadParticleSpawnRole(PlumeScriptRole role) noexcept {
    return role == PlumeScriptRole::ParticleSpawn ||
           role == PlumeScriptRole::ParticleSpawnInterpolated;
}

// 시스템 스크립트(형식 스크립트 0·1)의 원소 가운데 mapWrites에 name(대소문자 무시)이 있고 근원이
// source인 것이 있으면 참이다.
bool CompiledReadSystemWriteSource(Span<PlumeCompiledScriptData* const> scripts, StringView name,
                                   uint32 source) noexcept {
    for (usize index = 0; index < CompiledReadSystemScriptCount; ++index) {
        for (const PlumeCompiledPortData& port : scripts[index]->ports) {
            if (port.source != source) {
                continue;
            }

            for (const String& write : port.mapWrites) {
                if (EqualsIgnoringAsciiCase(write.View(), name)) {
                    return true;
                }
            }
        }
    }

    return false;
}

// 근원 하나와 그 origin 원소의 정합이다(9.9.4절 근원 검사).
bool CompiledReadPortSourceOrigin(CompiledReadCursor& cursor,
                                  Span<PlumeCompiledScriptData* const> scripts, uint32 number,
                                  const PlumeCompiledPortSourceData& source) noexcept {
    if (source.kind != PlumePortSourceKind::Object) {
        return true;
    }

    if (source.script < 0 || static_cast<usize>(source.script) >= scripts.Size() ||
        source.element < 0 ||
        static_cast<usize>(source.element) >=
            scripts[static_cast<usize>(source.script)]->ports.Size()) {
        return cursor.Fail("an object port source origin is out of range");
    }

    const PlumeCompiledPortData& origin =
        scripts[static_cast<usize>(source.script)]->ports[static_cast<usize>(source.element)];
    if (origin.kind != PlumeCompiledPortKind::Node) {
        return cursor.Fail("an object port source origin is not a node port");
    }

    if (origin.source != number) {
        return cursor.Fail("an object port source origin does not use the source");
    }

    const StringView written =
        origin.mapWrites.IsEmpty() ? StringView() : origin.mapWrites[0].View();
    if (source.name.View() != written) {
        return cursor.Fail("an object port source name is not its origin's first map write");
    }

    if (source.type != origin.type) {
        return cursor.Fail("a port source type does not match its origin");
    }

    return true;
}

// 원소 하나와 그 근원의 정합이다(9.9.4절 원소 검사). index는 형식 스크립트 번호다.
bool CompiledReadPortElementSource(CompiledReadCursor& cursor, const PlumeCompiledSystemData& data,
                                   Span<PlumeCompiledScriptData* const> scripts,
                                   Span<const int32> slots, usize index, usize element) noexcept {
    const PlumeCompiledPortData& port = scripts[index]->ports[element];
    if (port.source >= data.portSources.Size()) {
        return cursor.Fail("a port source index is out of range");
    }

    const PlumeCompiledPortSourceData& source = data.portSources[port.source];
    if (source.type != port.type) {
        return cursor.Fail("a port type does not match its source");
    }

    const bool object = source.kind == PlumePortSourceKind::Object;
    if (port.kind == PlumeCompiledPortKind::Node) {
        if (!object) {
            return cursor.Fail("a node port does not use an object source");
        }

        const usize originScript = static_cast<usize>(source.script);
        const usize originElement = static_cast<usize>(source.element);
        if (originScript == index && originElement == element) {
            return true;
        }

        // 보간 생성 공유: 갱신 원소가 같은 이미터 입자 생성의 같은 origin 원소를 쓴다.
        const PlumeCompiledPortData& origin = scripts[originScript]->ports[originElement];
        const bool shared = scripts[index]->role == PlumeScriptRole::ParticleUpdate &&
                            slots[index] != CompiledReadNone &&
                            slots[originScript] == slots[index] &&
                            CompiledReadParticleSpawnRole(scripts[originScript]->role) &&
                            CompiledReadSameOrigin(origin, port);
        return shared || cursor.Fail("a node port shares a source outside interpolated spawn");
    }

    const StringView read = port.mapRead.View();
    if (read.StartsWith(CompiledReadCollectionPrefix, StringComparison::CaseSensitive) &&
        (source.kind != PlumePortSourceKind::Collection ||
         !NameTextEquals(source.name.View(), read))) {
        return cursor.Fail("an NPC. parameter port source is not that collection parameter");
    }

    if (read.StartsWith(PlumeUserPrefix)) {
        const bool user = source.kind == PlumePortSourceKind::User &&
                          EqualsIgnoringAsciiCase(source.name.View(), read);
        if (!user && !CompiledReadSystemWriteSource(scripts, read, port.source)) {
            return cursor.Fail("a User. parameter port source is not that user parameter");
        }
    }

    if (object) {
        const usize originScript = static_cast<usize>(source.script);
        const PlumeCompiledPortData& origin =
            scripts[originScript]->ports[static_cast<usize>(source.element)];
        if (originScript >= CompiledReadSystemScriptCount || origin.mapWrites.IsEmpty()) {
            return cursor.Fail("a parameter port object source is not written by a system script");
        }
    }

    return true;
}

// 컴파일 태그 종류다(9.19.4절 — 값 byte 0, uniform 근원 1).
constexpr uint8 CompiledReadTagValue = 0;
constexpr uint8 CompiledReadTagSource = 1;

// 태그 하나를 script에 더한다(9.19.4절 tag 꼴).
Result<bool> CompiledReadCompileTag(CompiledReadCursor& cursor,
                                    PlumeCompiledScriptData& script) noexcept {
    StringView name;
    PlumeTypeId type;
    uint8 kind = 0;
    uint8 reserved = 0;
    if (!cursor.Text(name) || !cursor.Type(type) || !cursor.U8(kind) || !cursor.U8(reserved) ||
        !cursor.Zero16()) {
        return Result<bool>::Success(false);
    }

    if (reserved != 0) {
        return Result<bool>::Success(cursor.Fail("a reserved field is not zero"));
    }

    if (name.IsEmpty()) {
        return Result<bool>::Success(cursor.Fail("a compile tag name is empty"));
    }

    if (kind != CompiledReadTagValue && kind != CompiledReadTagSource) {
        return Result<bool>::Success(cursor.Fail("a compile tag kind is unknown"));
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || !layout->IsDataSetType()) {
        return Result<bool>::Success(cursor.Fail("a compile tag type is not a value type"));
    }

    Span<const uint8> value;
    StringView source;
    if (kind == CompiledReadTagValue) {
        if (!cursor.Bytes(value, CompiledReadTextAlignment)) {
            return Result<bool>::Success(false);
        }

        if (value.Size() != layout->valueBytes) {
            return Result<bool>::Success(
                cursor.Fail("a compile tag value size does not match its type"));
        }
    } else {
        if (!cursor.Text(source)) {
            return Result<bool>::Success(false);
        }

        if (source.IsEmpty()) {
            return Result<bool>::Success(cursor.Fail("a compile tag source is empty"));
        }
    }

    // 이름 비교는 byte 그대로다(9.19.4절 — 태그 이름은 서명 입력 이름으로 만든다).
    for (const PlumeCompiledTagData& earlier : script.compileTags) {
        if (earlier.type == type && earlier.name.View() == name) {
            return Result<bool>::Success(cursor.Fail("a compile tag appears twice in a script"));
        }
    }

    PlumeCompiledTagData tag(detail::PlumeAllocator());
    tag.type = type;
    if (!tag.name.TryAppend(name) || !tag.value.TryAppend(value) || !tag.source.TryAppend(source) ||
        !script.compileTags.TryPushBack(Move(tag))) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<bool>::Success(true);
}

// 컴파일 태그 구역이다(9.19.4절 — 선택 구역). 스크립트 수는 형식 스크립트 수와 같고, 태그가
// 하나도 없으면 구역을 쓰지 않는다(정규 꼴).
Result<bool> CompiledReadCompileTags(CompiledReadCursor& cursor,
                                     Span<PlumeCompiledScriptData* const> scripts) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    if (count != scripts.Size()) {
        return Result<bool>::Success(
            cursor.Fail("the compile tag script count does not match the scripts"));
    }

    usize total = 0;
    for (PlumeCompiledScriptData* script : scripts) {
        uint32 tags = 0;
        if (!cursor.U32(tags)) {
            return Result<bool>::Success(false);
        }

        for (uint32 index = 0; index < tags; ++index) {
            auto read = CompiledReadCompileTag(cursor, *script);
            if (!read || !read.Value()) {
                return read;
            }
        }

        total += tags;
    }

    if (total == 0) {
        return Result<bool>::Success(cursor.Fail("an empty section is present"));
    }

    return Result<bool>::Success(true);
}

// 포트 근원 구역이다(9.9.4절 — PortBindings를 읽은 뒤). 근원은 하나 이상이고, 원소마다 근원과
// 맞으며, 번호는 처음 쓰인 차례다.
Result<bool> CompiledReadPortSources(CompiledReadCursor& cursor, PlumeCompiledSystemData& data,
                                     Span<PlumeCompiledScriptData* const> scripts,
                                     Span<const int32> slots) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    if (count == 0) {
        return Result<bool>::Success(cursor.Fail("an empty section is present"));
    }

    for (uint32 index = 0; index < count; ++index) {
        auto read = CompiledReadPortSource(cursor, data);
        if (!read || !read.Value()) {
            return read;
        }
    }

    for (uint32 index = 0; index < count; ++index) {
        if (!CompiledReadPortSourceOrigin(cursor, scripts, index, data.portSources[index])) {
            return Result<bool>::Success(false);
        }
    }

    uint32 next = 0;
    for (usize index = 0; index < scripts.Size(); ++index) {
        for (usize element = 0; element < scripts[index]->ports.Size(); ++element) {
            if (!CompiledReadPortElementSource(cursor, data, scripts, slots, index, element)) {
                return Result<bool>::Success(false);
            }

            const uint32 source = scripts[index]->ports[element].source;
            if (source > next) {
                return Result<bool>::Success(
                    cursor.Fail("port sources are not numbered in first use order"));
            }

            next += source == next ? 1 : 0;
        }
    }

    if (next != count) {
        return Result<bool>::Success(cursor.Fail("a port source is not used"));
    }

    return Result<bool>::Success(true);
}

// 컬렉션 매개변수 표의 정규 차례다(12.11.7절): 형식 순회(스크립트마다 uniform → 인스턴스 매개변수,
// 그다음 포트 근원 Collection — 형식 16)에서 처음 가리킨 차례이고, 모든 줄을 무언가가 가리킨다.
// 어긋나면 원인 글, 맞으면 null이다.
const char* CompiledReadCollectionOrder(const PlumeCompiledSystemData& data,
                                        Span<PlumeCompiledScriptData* const> scripts) noexcept {
    int32 next = 0;
    for (const PlumeCompiledScriptData* script : scripts) {
        for (const PlumeCompiledUniformData& uniform : script->uniforms) {
            if (uniform.source.kind != PlumeUniformSourceKind::Collection) {
                continue;
            }

            if (uniform.source.index > next) {
                return "collection parameters are not in first use order";
            }

            next += uniform.source.index == next ? 1 : 0;
        }

        for (const PlumeCompiledParameterData& parameter : script->parameters) {
            if (parameter.source.kind != PlumeUniformSourceKind::Collection) {
                continue;
            }

            if (parameter.source.index > next) {
                return "collection parameters are not in first use order";
            }

            next += parameter.source.index == next ? 1 : 0;
        }
    }

    for (const PlumeCompiledPortSourceData& source : data.portSources) {
        if (source.kind != PlumePortSourceKind::Collection) {
            continue;
        }

        int32 index = 0;
        while (static_cast<usize>(index) < data.collectionParameters.Size() &&
               !NameTextEquals(data.collectionParameters[static_cast<usize>(index)].name.View(),
                               source.name.View())) {
            ++index;
        }

        if (index > next) {
            return "collection parameters are not in first use order";
        }

        next += index == next ? 1 : 0;
    }

    return static_cast<usize>(next) == data.collectionParameters.Size()
               ? nullptr
               : "a collection parameter is not used";
}

// GPU kernel 표지 bit다(08.27.3절).
constexpr uint16 CompiledReadGpuIds = 1u << 0;
constexpr uint16 CompiledReadGpuCompaction = 1u << 1;
constexpr uint16 CompiledReadGpuNoise = 1u << 2;
constexpr uint16 CompiledReadGpuRandom = 1u << 3;
constexpr uint16 CompiledReadGpuFlags =
    CompiledReadGpuIds | CompiledReadGpuCompaction | CompiledReadGpuNoise | CompiledReadGpuRandom;

// thread uniform 표 하나다(8.27.4절). 읽은 표는 그 스크립트 uniform 표에서 같은 규칙
// (PlumeSelectGpuThreadValue)으로 고른 slot 오름차순 표와 같아야 한다 — PU9c가 일반 uniform과
// thread 값을 나누는 근거라 손상된 byte를 믿지 않는다.
// thread 표의 쪽이다(고르는 규칙 — 생성·갱신은 값 0–4, 단계는 ExecutionCount와 단계 값 5–8).
enum class CompiledReadThreadSide : uint8 {
    Spawn,
    Update,
    Stage
};

// 쪽 규칙으로 uniform 하나를 고른다.
bool CompiledReadSelectThread(const PlumeCompiledUniformData& uniform, int32 emitter,
                              CompiledReadThreadSide side, PlumeGpuThreadValue& out) noexcept {
    if (side == CompiledReadThreadSide::Stage) {
        return PlumeSelectGpuStageThreadValue(uniform.source, uniform.slotCount, emitter, out);
    }

    return PlumeSelectGpuThreadValue(uniform.source, uniform.slotCount, emitter,
                                     side == CompiledReadThreadSide::Spawn, out);
}

Result<bool> CompiledReadGpuThreads(CompiledReadCursor& cursor,
                                    const PlumeCompiledScriptData& script, int32 emitter,
                                    CompiledReadThreadSide side,
                                    Array<PlumeGpuThreadUniform>& out) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    if (count > PlumeGpuThreadTableMaxEntries) {
        return Result<bool>::Success(cursor.Fail("a GPU thread uniform table is too long"));
    }

    for (uint32 index = 0; index < count; ++index) {
        uint16 slot = 0;
        uint8 value = 0;
        uint8 reserved = 0;
        if (!cursor.U16(slot) || !cursor.U8(value) || !cursor.U8(reserved)) {
            return Result<bool>::Success(false);
        }

        if (reserved != 0) {
            return Result<bool>::Success(cursor.Fail("a reserved field is not zero"));
        }

        if (value >= PlumeGpuThreadValueCount) {
            return Result<bool>::Success(cursor.Fail("a GPU thread uniform value is unknown"));
        }

        if (index > 0 && out[index - 1].slot >= slot) {
            return Result<bool>::Success(
                cursor.Fail("GPU thread uniform slots are not in increasing order"));
        }

        PlumeGpuThreadUniform entry;
        entry.slot = slot;
        entry.value = static_cast<PlumeGpuThreadValue>(value);
        if (!out.TryPushBack(entry)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 같은 규칙으로 고른 칸이 모두 읽은 표에 있고, 읽은 표에 다른 칸이 없다.
    usize matched = 0;
    for (const PlumeCompiledUniformData& uniform : script.uniforms) {
        PlumeGpuThreadValue value = PlumeGpuThreadValue::ExecutionCount;
        if (!CompiledReadSelectThread(uniform, emitter, side, value)) {
            continue;
        }

        bool found = false;
        for (const PlumeGpuThreadUniform& entry : out) {
            found = found || (entry.slot == uniform.firstSlot && entry.value == value);
        }

        if (!found) {
            return Result<bool>::Success(
                cursor.Fail("a GPU thread uniform table misses a thread value"));
        }

        ++matched;
    }

    if (matched != out.Size()) {
        return Result<bool>::Success(
            cursor.Fail("a GPU thread uniform table names a slot that is not a thread value"));
    }

    return Result<bool>::Success(true);
}

// script 외부 함수 가운데 포트 slot을 부르는 것이 있는가.
bool CompiledReadCallsSlot(const PlumeCompiledScriptData& script, uint16 slot) noexcept {
    for (const PlumeCompiledExternalData& external : script.externals) {
        if (external.port == slot) {
            return true;
        }
    }

    return false;
}

// kernel 포트 구역이다(Docs/Design/Plume/08-Simulation/08.28-Pu9g1PortGpuFunctions.ko.md 8.28.6절).
// 칸은 (쪽, slot) 엄격 오름차순이고 base는 앞 칸 끝에 잇는다. 각 쪽 외부 함수가 부르는 포트
// slot과 그 쪽 칸이 같은 집합이다(GPU 서술과의 맞대기는 PU9c 결합).
Result<bool> CompiledReadGpuPorts(CompiledReadCursor& cursor,
                                  const PlumeCompiledEmitterData& emitter,
                                  PlumeCompiledGpuKernelData& kernel) noexcept {
    uint32 portWords = 0;
    uint32 count = 0;
    if (!cursor.U32(portWords) || !cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    if (portWords > PlumeGpuKernelMaxPortWords) {
        return Result<bool>::Success(cursor.Fail("GPU kernel port words exceed the limit"));
    }

    // 쪽 0 생성, 1 갱신, n ≥ 2는 단계 스크립트 n − 2다(08.32.9.4절).
    Array<const PlumeCompiledScriptData*> scripts(detail::PlumeAllocator());
    if (!scripts.TryPushBack(&emitter.particleSpawn) ||
        !scripts.TryPushBack(&emitter.particleUpdate)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PlumeCompiledScriptData& stage : emitter.simStageScripts) {
        if (!scripts.TryPushBack(&stage)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    usize portCount = 0;
    for (const PlumeCompiledScriptData* script : scripts) {
        portCount += script->ports.Size();
    }

    if (count > portCount) {
        return Result<bool>::Success(cursor.Fail("a GPU kernel port table is too long"));
    }

    uint32 next = 0;
    for (uint32 index = 0; index < count; ++index) {
        PlumeGpuKernelPort port;
        uint8 reserved8 = 0;
        uint16 reserved16 = 0;
        if (!cursor.U8(port.side) || !cursor.U8(reserved8) || !cursor.U16(port.slot) ||
            !cursor.U16(port.base) || !cursor.U16(port.words) || !cursor.U16(reserved16)) {
            return Result<bool>::Success(false);
        }

        if (reserved8 != 0 || reserved16 != 0) {
            return Result<bool>::Success(cursor.Fail("a reserved field is not zero"));
        }

        if (port.side >= scripts.Size() || port.slot >= scripts[port.side]->ports.Size()) {
            return Result<bool>::Success(cursor.Fail("a GPU kernel port slot is out of range"));
        }

        if (index > 0) {
            const PlumeGpuKernelPort& before = kernel.ports[index - 1];
            if (before.side > port.side || (before.side == port.side && before.slot >= port.slot)) {
                return Result<bool>::Success(
                    cursor.Fail("GPU kernel ports are not in increasing order"));
            }
        }

        if (port.words == 0 || port.words > PlumePortGpuMaxWords || port.base != next) {
            return Result<bool>::Success(cursor.Fail("a GPU kernel port word range is not valid"));
        }

        if (!CompiledReadCallsSlot(*scripts[port.side], port.slot)) {
            return Result<bool>::Success(
                cursor.Fail("a GPU kernel port is not called by its script"));
        }

        next += port.words;
        if (!kernel.ports.TryPushBack(port)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (next != portWords) {
        return Result<bool>::Success(
            cursor.Fail("GPU kernel port words do not match the port table"));
    }

    // 외부 함수가 부르는 slot은 모두 그 쪽 칸에 있다.
    for (usize side = 0; side < scripts.Size(); ++side) {
        for (const PlumeCompiledExternalData& external : scripts[side]->externals) {
            bool found = false;
            for (const PlumeGpuKernelPort& port : kernel.ports) {
                found = found || (port.side == side && port.slot == external.port);
            }

            if (!found) {
                return Result<bool>::Success(
                    cursor.Fail("a GPU kernel misses a port its script calls"));
            }
        }
    }

    kernel.portWords = portWords;
    return Result<bool>::Success(true);
}

// 풀린 binding 이름 글을 out에 읽는다(빈 글 = 묶이지 않음). "Particles."·"Emitter."로 시작하면
// 손상이다(풀린 이름에는 없다 — 08.32.9.4절).
Result<bool> CompiledReadBindingText(CompiledReadCursor& cursor, String& out) noexcept {
    StringView text;
    if (!cursor.Text(text)) {
        return Result<bool>::Success(false);
    }

    if (text.StartsWith(CompiledReadParticlesPrefix, StringComparison::IgnoreAsciiCase) ||
        text.StartsWith(CompiledReadEmitterPrefix, StringComparison::IgnoreAsciiCase)) {
        return Result<bool>::Success(cursor.Fail("a binding name is not resolved"));
    }

    if (!out.TryAssign(text)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<bool>::Success(true);
}

// 반복·원소 수 하나(int32)와 binding 이름이다. 값은 0–maximum이다.
Result<bool> CompiledReadStageCount(CompiledReadCursor& cursor, int32 maximum, int32& value,
                                    String& binding) noexcept {
    if (!cursor.I32(value)) {
        return Result<bool>::Success(false);
    }

    if (value < 0 || value > maximum) {
        return Result<bool>::Success(cursor.Fail("a simulation stage count is out of range"));
    }

    return CompiledReadBindingText(cursor, binding);
}

// 단계 dispatch 값이 원천 규칙에 맞는가(8.32.8절 — Particles는 OneD·NumThreads·64·1·1, DirectSet은
// Custom이 아니고 D3D11 thread 상한과 차원 규칙 안).
bool CompiledReadStageDispatch(const PlumeCompiledSimStageData& stage) noexcept {
    if (stage.source == PlumeIterationSource::Particles) {
        return stage.dispatchType == PlumeGpuDispatchType::OneD &&
               stage.elementType == PlumeDirectDispatchElementType::NumThreads &&
               stage.threadX == CompiledReadParticleThreads && stage.threadY == 1 &&
               stage.threadZ == 1;
    }

    if (stage.dispatchType == PlumeGpuDispatchType::Custom || stage.threadX == 0 ||
        stage.threadY == 0 || stage.threadZ == 0 || stage.threadX > CompiledReadMaxThreadsXY ||
        stage.threadY > CompiledReadMaxThreadsXY || stage.threadZ > CompiledReadMaxThreadsZ) {
        return false;
    }

    const uint64 total = static_cast<uint64>(stage.threadX) * stage.threadY * stage.threadZ;
    const bool oneD = stage.dispatchType != PlumeGpuDispatchType::OneD ||
                      (stage.threadY == 1 && stage.threadZ == 1);
    const bool twoD = stage.dispatchType != PlumeGpuDispatchType::TwoD || stage.threadZ == 1;
    return total <= CompiledReadMaxThreadsTotal && oneD && twoD;
}

// 원소 수 정규 꼴이다(8.32.9.2절 — DirectSet 차원이 쓰지 않는 칸과 Particles 단계는 1·빈 글, UE
// 실행기 기본 (1, 1, 1)과 같다).
bool CompiledReadStageElements(const PlumeCompiledSimStageData& stage) noexcept {
    const bool direct = stage.source == PlumeIterationSource::DirectSet;
    const bool usesY = direct && stage.dispatchType != PlumeGpuDispatchType::OneD;
    const bool usesZ = direct && stage.dispatchType == PlumeGpuDispatchType::ThreeD;
    const auto unused = [](int32 value, const String& binding) noexcept {
        return value == 1 && binding.IsEmpty();
    };

    return (direct || unused(stage.elementCountX, stage.elementCountBindingX)) &&
           (usesY || unused(stage.elementCountY, stage.elementCountBindingY)) &&
           (usesZ || unused(stage.elementCountZ, stage.elementCountBindingZ));
}

// 단계 하나의 값이다(08.32.9.3·8.32.9.4절). script는 짝인 단계 스크립트다.
Result<bool> CompiledReadGpuStage(CompiledReadCursor& cursor,
                                  const PlumeCompiledEmitterData& emitter,
                                  const PlumeCompiledScriptData& script, int32 own,
                                  PlumeCompiledSimStageData& stage) noexcept {
    using Out = Result<bool>;
    StringView name;
    uint8 source = 0;
    uint8 behavior = 0;
    uint8 dispatch = 0;
    uint8 element = 0;
    uint8 flags = 0;
    uint8 reserved8 = 0;
    if (!cursor.GuidValue(stage.id) || !cursor.Text(name) || !cursor.U8(source) ||
        !cursor.U8(behavior) || !cursor.U8(dispatch) || !cursor.U8(element) || !cursor.U8(flags) ||
        !cursor.U8(reserved8) || !cursor.Zero16()) {
        return Out::Success(false);
    }

    if (reserved8 != 0) {
        return Out::Success(cursor.Fail("a reserved field is not zero"));
    }

    if (stage.id == Guid()) {
        return Out::Success(cursor.Fail("a simulation stage id is empty"));
    }

    if (EqualsIgnoringAsciiCase(name, CompiledReadSpawnUpdateName)) {
        return Out::Success(cursor.Fail("a simulation stage uses the spawn and update stage name"));
    }

    // 판 14는 DataPort 원천을 싣지 않는다(반복 포트는 PU10c가 판을 올려 받는다).
    if (source > static_cast<uint8>(PlumeIterationSource::DirectSet) ||
        source == static_cast<uint8>(PlumeIterationSource::DataPort) ||
        behavior > static_cast<uint8>(PlumeSimStageExecuteBehavior::NotOnSimulationReset) ||
        dispatch > static_cast<uint8>(PlumeGpuDispatchType::Custom) ||
        element > static_cast<uint8>(PlumeDirectDispatchElementType::NumGroups)) {
        return Out::Success(cursor.Fail("a simulation stage value is unknown"));
    }

    if ((flags & ~CompiledReadStageFlags) != 0) {
        return Out::Success(cursor.Fail("simulation stage flags have unknown bits"));
    }

    if (!stage.name.TryAssign(name)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    stage.source = static_cast<PlumeIterationSource>(source);
    stage.executeBehavior = static_cast<PlumeSimStageExecuteBehavior>(behavior);
    stage.dispatchType = static_cast<PlumeGpuDispatchType>(dispatch);
    stage.elementType = static_cast<PlumeDirectDispatchElementType>(element);
    stage.writesParticles = (flags & CompiledReadStageWritesParticles) != 0;
    stage.partialParticleUpdate = (flags & CompiledReadStagePartial) != 0;
    stage.writesAlive = (flags & CompiledReadStageWritesAlive) != 0;
    stage.stateIteration = (flags & CompiledReadStageState) != 0;
    // 부분 쓰기는 입자를 쓰고 죽이지 않는다. 죽임은 입자 쓰기다(8.32.6절). DirectSet은 입자를
    // 쓰지 않고 상태 반복이 없다(PUD507). 상태 반복 단계는 쓰면 부분 쓰기다(8.32.7절 백엔드 검사와
    // 같다).
    const bool direct = stage.source == PlumeIterationSource::DirectSet;
    if ((stage.partialParticleUpdate && (!stage.writesParticles || stage.writesAlive)) ||
        (stage.writesAlive && !stage.writesParticles) ||
        (direct && (stage.writesParticles || stage.stateIteration)) ||
        (stage.stateIteration && stage.writesParticles && !stage.partialParticleUpdate)) {
        return Out::Success(cursor.Fail("simulation stage write flags contradict each other"));
    }

    if (!cursor.U32(stage.threadX) || !cursor.U32(stage.threadY) || !cursor.U32(stage.threadZ)) {
        return Out::Success(false);
    }

    if (!CompiledReadStageDispatch(stage)) {
        return Out::Success(cursor.Fail("a simulation stage dispatch is not valid"));
    }

    auto enabled = CompiledReadBindingText(cursor, stage.enabledBinding);
    if (!enabled || !enabled.Value()) {
        return enabled;
    }

    auto iterations = CompiledReadStageCount(cursor, CompiledReadMaxStageCount, stage.numIterations,
                                             stage.numIterationsBinding);
    if (!iterations || !iterations.Value()) {
        return iterations;
    }

    constexpr int32 elementMaximum = NumericLimits<int32>::Max();
    int32* const counts[3] = {&stage.elementCountX, &stage.elementCountY, &stage.elementCountZ};
    String* const bindings[3] = {&stage.elementCountBindingX, &stage.elementCountBindingY,
                                 &stage.elementCountBindingZ};
    for (usize axis = 0; axis < 3; ++axis) {
        auto read = CompiledReadStageCount(cursor, elementMaximum, *counts[axis], *bindings[axis]);
        if (!read || !read.Value()) {
            return read;
        }
    }

    if (!CompiledReadStageElements(stage)) {
        return Out::Success(cursor.Fail("an unused simulation stage element count is set"));
    }

    StringView port;
    if (!cursor.Text(port)) {
        return Out::Success(false);
    }

    if (!port.IsEmpty()) {
        return Out::Success(cursor.Fail("a simulation stage names an iteration port"));
    }

    if (!cursor.I32(stage.stateComponent) || !cursor.I32(stage.stateMin) ||
        !cursor.I32(stage.stateMax) || !cursor.U32(stage.uniformSlots)) {
        return Out::Success(false);
    }

    // 상태 반복은 Particles 원천의 int 하나짜리 변수의 성분이다(빈 범위 stateMin > stateMax는
    // 받는다 — UE와 같음).
    bool stateValid = !stage.stateIteration && stage.stateComponent == CompiledReadNone &&
                      stage.stateMin == 0 && stage.stateMax == 0;
    const PlumeDataSetLayout& layout = emitter.particleLayout;
    for (int32 variable = 0; stage.stateIteration && variable < layout.VariableCount();
         ++variable) {
        const auto& column = layout.Variable(variable);
        stateValid = stateValid || (column.type == PlumeTypes::Int && column.int32Count == 1 &&
                                    static_cast<int32>(column.int32Start) == stage.stateComponent);
    }
    if (!stateValid) {
        return Out::Success(cursor.Fail("a simulation stage state iteration is not valid"));
    }

    if (stage.uniformSlots != script.stats.uniformCount) {
        return Out::Success(
            cursor.Fail("simulation stage uniform slots do not match the stage script"));
    }

    auto threads = CompiledReadGpuThreads(cursor, script, own, CompiledReadThreadSide::Stage,
                                          stage.threadUniforms);
    if (!threads || !threads.Value()) {
        return threads;
    }

    uint32 attributes = 0;
    if (!cursor.U32(attributes)) {
        return Out::Success(false);
    }

    const uint32 variables = static_cast<uint32>(emitter.particleLayout.VariableCount());
    if (stage.partialParticleUpdate ? attributes == 0 || attributes > variables : attributes != 0) {
        return Out::Success(
            cursor.Fail("simulation stage partial write variables do not match its flags"));
    }

    for (uint32 index = 0; index < attributes; ++index) {
        uint16 variable = 0;
        if (!cursor.U16(variable)) {
            return Out::Success(false);
        }

        if (variable >= variables || (index > 0 && stage.setAttributes[index - 1] >= variable)) {
            return Out::Success(cursor.Fail(
                "simulation stage partial write variables are out of range or out of order"));
        }

        if (!stage.setAttributes.TryPushBack(variable)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (attributes % 2 != 0 && !cursor.Zero16()) {
        return Out::Success(false);
    }

    return Out::Success(true);
}

// kernel의 단계 구역과 묶음 구역이다(08.32.9.3·8.32.9.4절 — 포트 구역 뒤).
Result<bool> CompiledReadGpuStages(CompiledReadCursor& cursor,
                                   const PlumeCompiledEmitterData& emitter, int32 own,
                                   PlumeCompiledGpuKernelData& kernel) noexcept {
    using Out = Result<bool>;
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Out::Success(false);
    }

    if (count != emitter.simStageScripts.Size()) {
        return Out::Success(
            cursor.Fail("GPU kernel stages do not match the simulation stage scripts"));
    }

    for (uint32 index = 0; index < count; ++index) {
        PlumeCompiledSimStageData stage;
        auto read =
            CompiledReadGpuStage(cursor, emitter, emitter.simStageScripts[index], own, stage);
        if (!read || !read.Value()) {
            return read;
        }

        for (const PlumeCompiledSimStageData& earlier : kernel.stages) {
            if (earlier.id == stage.id) {
                return Out::Success(cursor.Fail("a simulation stage id appears twice"));
            }
        }

        if (!kernel.stages.TryPushBack(Move(stage))) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 구간은 단계 0부터 마지막 단계까지 빈틈·겹침 없이 잇고, 단계 0을 담은 첫 구간은 수 1·빈
    // binding이다(PUD511).
    uint32 loops = 0;
    if (!cursor.U32(loops)) {
        return Out::Success(false);
    }

    if (loops == 0 || loops > count + 1) {
        return Out::Success(cursor.Fail("a GPU kernel loop range count is not valid"));
    }

    uint32 next = 0;
    for (uint32 index = 0; index < loops; ++index) {
        PlumeCompiledSimStageLoopData loop;
        if (!cursor.I32(loop.numLoops)) {
            return Out::Success(false);
        }

        auto binding = CompiledReadBindingText(cursor, loop.numLoopsBinding);
        if (!binding || !binding.Value()) {
            return binding;
        }

        if (!cursor.U32(loop.start) || !cursor.U32(loop.end)) {
            return Out::Success(false);
        }

        if (loop.start != next || loop.end < loop.start || loop.end > count || loop.numLoops < 0 ||
            loop.numLoops > CompiledReadMaxStageCount) {
            return Out::Success(cursor.Fail("a simulation stage loop range is not valid"));
        }

        if (index == 0 && (loop.numLoops != 1 || !loop.numLoopsBinding.IsEmpty())) {
            return Out::Success(cursor.Fail("the spawn and update stage is in a loop"));
        }

        next = loop.end + 1;
        if (!kernel.loops.TryPushBack(Move(loop))) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (next != count + 1) {
        return Out::Success(
            cursor.Fail("simulation stage loop ranges do not reach the last stage"));
    }

    return Out::Success(true);
}

// GPU kernel 구역이다(Docs/Design/Plume/08-Simulation/08.27-Pu9b1GpuCompileFormat.ko.md 8.27.3·
// 8.27.4절). 스크립트·layout·stats를 읽은 뒤 부른다.
Result<bool> CompiledReadGpuKernels(CompiledReadCursor& cursor,
                                    PlumeCompiledSystemData& data) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    if (count == 0) {
        return Result<bool>::Success(cursor.Fail("an empty section is present"));
    }

    int64 previous = -1;
    for (uint32 kernelIndex = 0; kernelIndex < count; ++kernelIndex) {
        uint32 emitterIndex = 0;
        uint16 floats = 0;
        uint16 ints = 0;
        uint16 halves = 0;
        uint16 flags = 0;
        uint32 spawnSlots = 0;
        uint32 updateSlots = 0;
        if (!cursor.U32(emitterIndex) || !cursor.U16(floats) || !cursor.U16(ints) ||
            !cursor.U16(halves) || !cursor.U16(flags) || !cursor.U32(spawnSlots) ||
            !cursor.U32(updateSlots)) {
            return Result<bool>::Success(false);
        }

        if (static_cast<int64>(emitterIndex) <= previous || emitterIndex >= data.emitters.Size()) {
            return Result<bool>::Success(cursor.Fail("a GPU kernel emitter is out of order"));
        }

        previous = emitterIndex;
        PlumeCompiledEmitterData& emitter = data.emitters[emitterIndex];
        // GPU kernel은 이벤트(처리기·쓰기)를 받지 않는다(백엔드가 거부 — 8.27.4절). 포트 호출은
        // 포트 구역이 맞춘다(08.28.6절).
        if (!emitter.enabled || !emitter.eventHandlerScripts.IsEmpty() ||
            !emitter.eventGenerators.IsEmpty()) {
            return Result<bool>::Success(
                cursor.Fail("a GPU kernel belongs to a disabled emitter or one with events"));
        }

        const PlumeDataSetLayout& layout = emitter.particleLayout;
        if (floats != layout.FloatComponentCount() || ints != layout.Int32ComponentCount() ||
            halves != layout.HalfComponentCount()) {
            return Result<bool>::Success(
                cursor.Fail("GPU kernel components do not match the particle layout"));
        }

        if (spawnSlots != emitter.particleSpawn.stats.uniformCount ||
            updateSlots != emitter.particleUpdate.stats.uniformCount) {
            return Result<bool>::Success(
                cursor.Fail("GPU kernel uniform slots do not match the scripts"));
        }

        const bool ids = (flags & CompiledReadGpuIds) != 0;
        if ((flags & ~CompiledReadGpuFlags) != 0 || ids != emitter.persistentIds) {
            return Result<bool>::Success(cursor.Fail("GPU kernel flags are not valid"));
        }

        PlumeCompiledGpuKernelData& kernel = emitter.gpuKernel;
        kernel.floatComponents = floats;
        kernel.intComponents = ints;
        kernel.halfComponents = halves;
        kernel.spawnUniformSlots = spawnSlots;
        kernel.updateUniformSlots = updateSlots;
        kernel.usesIds = ids;
        kernel.usesCompaction = (flags & CompiledReadGpuCompaction) != 0;
        kernel.usesNoise = (flags & CompiledReadGpuNoise) != 0;
        kernel.usesRandom = (flags & CompiledReadGpuRandom) != 0;
        const int32 own = static_cast<int32>(emitterIndex);
        auto spawn =
            CompiledReadGpuThreads(cursor, emitter.particleSpawn, own,
                                   CompiledReadThreadSide::Spawn, kernel.spawnThreadUniforms);
        if (!spawn || !spawn.Value()) {
            return spawn;
        }

        auto update =
            CompiledReadGpuThreads(cursor, emitter.particleUpdate, own,
                                   CompiledReadThreadSide::Update, kernel.updateThreadUniforms);
        if (!update || !update.Value()) {
            return update;
        }

        auto ports = CompiledReadGpuPorts(cursor, emitter, kernel);
        if (!ports || !ports.Value()) {
            return ports;
        }

        auto stages = CompiledReadGpuStages(cursor, emitter, own, kernel);
        if (!stages || !stages.Value()) {
            return stages;
        }

        StringView source;
        if (!cursor.Text(source)) {
            return Result<bool>::Success(false);
        }

        if (source.IsEmpty()) {
            return Result<bool>::Success(cursor.Fail("a GPU kernel source is empty"));
        }

        if (!kernel.source.TryAssign(source)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        emitter.hasGpuKernel = true;
    }

    return Result<bool>::Success(true);
}

// GPU kernel 구역(선택)이다. 포트 결합까지 읽은 뒤 부른다(포트 호출 거부가 그 표를 본다).
Result<void> CompiledReadGpuSection(const PlumeCompiledSections& sections,
                                    PlumeCompiledSystemData& data) noexcept {
    const Span<const uint8> gpuBytes = sections.Get(PlumeCompiledSection::GpuKernels);
    if (!gpuBytes.IsEmpty()) {
        CompiledReadCursor gpu(PlumeCompiledSection::GpuKernels, gpuBytes);
        if (auto read = CompiledReadFinish(CompiledReadGpuKernels(gpu, data), gpu); !read) {
            return read;
        }
    }

    // 단계 스크립트는 GPU kernel 단계와 짝이다(kernel이 있으면 단계 구역이 수를 맞췄다 — CPU
    // 이미터는 단계를 돌리지 않는다, 08.32.9.4절).
    for (const PlumeCompiledEmitterData& emitter : data.emitters) {
        if (!emitter.hasGpuKernel && !emitter.simStageScripts.IsEmpty()) {
            return CompiledReadCorrupt(PlumeCompiledSection::EmitterScripts,
                                       "simulation stage scripts belong to an emitter without a "
                                       "GPU kernel");
        }
    }

    return Result<void>::Success();
}

Result<void> CompiledReadAll(const PlumeCompiledSections& sections,
                             PlumeCompiledSystemData& data) noexcept {
    const PlumeCompiledSection required[] = {
        PlumeCompiledSection::SystemScripts,    PlumeCompiledSection::EmitterScripts,
        PlumeCompiledSection::ParticleLayouts,  PlumeCompiledSection::SystemLayout,
        PlumeCompiledSection::ParameterLayouts, PlumeCompiledSection::Stats,
        PlumeCompiledSection::EventGenerators,  PlumeCompiledSection::EventHandlers,
        PlumeCompiledSection::EmitterOrder};
    for (const PlumeCompiledSection kind : required) {
        if (sections.Get(kind).IsEmpty()) {
            return CompiledReadCorrupt(kind, "a required section is missing");
        }
    }

    CompiledReadCursor system(PlumeCompiledSection::SystemScripts,
                              sections.Get(PlumeCompiledSection::SystemScripts));
    if (auto read = CompiledReadFinish(CompiledReadSystemScripts(system, data), system); !read) {
        return read;
    }

    CompiledReadCursor layout(PlumeCompiledSection::SystemLayout,
                              sections.Get(PlumeCompiledSection::SystemLayout));
    if (auto read = CompiledReadFinish(CompiledReadSystemLayout(layout, data), layout); !read) {
        return read;
    }

    CompiledReadCursor emitters(PlumeCompiledSection::EmitterScripts,
                                sections.Get(PlumeCompiledSection::EmitterScripts));
    if (auto read = CompiledReadFinish(CompiledReadEmitters(emitters, data), emitters); !read) {
        return read;
    }

    CompiledReadCursor particles(PlumeCompiledSection::ParticleLayouts,
                                 sections.Get(PlumeCompiledSection::ParticleLayouts));
    if (auto read = CompiledReadFinish(CompiledReadParticleLayouts(particles, data), particles);
        !read) {
        return read;
    }

    CompiledReadCursor generators(PlumeCompiledSection::EventGenerators,
                                  sections.Get(PlumeCompiledSection::EventGenerators));
    if (auto read = CompiledReadFinish(CompiledReadEventGenerators(generators, data), generators);
        !read) {
        return read;
    }

    CompiledReadCursor handlers(PlumeCompiledSection::EventHandlers,
                                sections.Get(PlumeCompiledSection::EventHandlers));
    if (auto read = CompiledReadFinish(CompiledReadEventHandlers(handlers, data), handlers);
        !read) {
        return read;
    }

    CompiledReadCursor order(PlumeCompiledSection::EmitterOrder,
                             sections.Get(PlumeCompiledSection::EmitterOrder));
    if (auto read = CompiledReadFinish(CompiledReadEmitterOrder(order, data), order); !read) {
        return read;
    }

    const Span<const uint8> staticBytes = sections.Get(PlumeCompiledSection::StaticVariables);
    if (!staticBytes.IsEmpty()) {
        CompiledReadCursor statics(PlumeCompiledSection::StaticVariables, staticBytes);
        if (auto read = CompiledReadFinish(CompiledReadStaticVariables(statics, data), statics);
            !read) {
            return read;
        }
    }

    const Span<const uint8> constantBytes = sections.Get(PlumeCompiledSection::LiveConstants);
    if (!constantBytes.IsEmpty()) {
        CompiledReadCursor constants(PlumeCompiledSection::LiveConstants, constantBytes);
        if (auto read = CompiledReadFinish(CompiledReadLiveConstants(constants, data), constants);
            !read) {
            return read;
        }
    }

    Array<PlumeCompiledScriptData*> scripts(detail::PlumeAllocator());
    if (auto ordered = CompiledReadScriptOrder(data, scripts); !ordered) {
        return ordered;
    }

    CompiledReadCursor parameters(PlumeCompiledSection::ParameterLayouts,
                                  sections.Get(PlumeCompiledSection::ParameterLayouts));
    if (auto read = CompiledReadFinish(CompiledReadParameters(parameters, data, scripts.View()),
                                       parameters);
        !read) {
        return read;
    }

    if (!CompiledReadStageConstantsPlaced(data)) {
        return CompiledReadCorrupt(PlumeCompiledSection::ParameterLayouts,
                                   "a simulation stage constant is read outside a stage thread "
                                   "value");
    }

    CompiledReadCursor stats(PlumeCompiledSection::Stats,
                             sections.Get(PlumeCompiledSection::Stats));
    if (auto read = CompiledReadFinish(CompiledReadStats(stats, scripts.View()), stats); !read) {
        return read;
    }

    const Span<const uint8> tagBytes = sections.Get(PlumeCompiledSection::CompileTags);
    if (!tagBytes.IsEmpty()) {
        CompiledReadCursor tags(PlumeCompiledSection::CompileTags, tagBytes);
        if (auto read = CompiledReadFinish(CompiledReadCompileTags(tags, scripts.View()), tags);
            !read) {
            return read;
        }
    }

    // 포트 결합·근원(09.8.8·9.9.4절 — 선택 구역 둘은 함께 있거나 함께 없다. 없으면 모든
    // 스크립트가 원소 0).
    const Span<const uint8> portBytes = sections.Get(PlumeCompiledSection::PortBindings);
    const Span<const uint8> sourceBytes = sections.Get(PlumeCompiledSection::PortSources);
    if (portBytes.IsEmpty() != sourceBytes.IsEmpty()) {
        return CompiledReadCorrupt(PlumeCompiledSection::PortSources,
                                   "port sources and port bindings are not both present");
    }

    if (portBytes.IsEmpty()) {
        if (const char* cause = CompiledReadCollectionOrder(data, scripts.View())) {
            return CompiledReadCorrupt(PlumeCompiledSection::ParameterLayouts, cause);
        }

        return CompiledReadGpuSection(sections, data);
    }

    Array<int32> slots(detail::PlumeAllocator());
    if (auto listed = CompiledReadScriptSlots(data, slots); !listed) {
        return listed;
    }

    CompiledReadCursor ports(PlumeCompiledSection::PortBindings, portBytes);
    if (auto read = CompiledReadFinish(
            CompiledReadPortBindings(ports, data, scripts.View(), slots.View()), ports);
        !read) {
        return read;
    }

    CompiledReadCursor sources(PlumeCompiledSection::PortSources, sourceBytes);
    if (auto read = CompiledReadFinish(
            CompiledReadPortSources(sources, data, scripts.View(), slots.View()), sources);
        !read) {
        return read;
    }

    if (const char* cause = CompiledReadCollectionOrder(data, scripts.View())) {
        return CompiledReadCorrupt(PlumeCompiledSection::ParameterLayouts, cause);
    }

    return CompiledReadGpuSection(sections, data);
}

} // namespace

Result<void> ReadPlumeCompiledSystemData(Span<const uint8> bytes,
                                         PlumeCompiledSystemData& out) noexcept {
    PlumeCompiledSections sections;
    if (auto framed = ReadPlumeCompiledSystem(bytes, sections); !framed) {
        return framed;
    }

    // 엔진 타입(PlumeExecutionState 등)은 처음 쓸 때 등록하므로 새 프로세스에서도 찾게 한다.
    if (auto registered = RegisterPlumeEngineTypes(); !registered) {
        return registered;
    }

    PlumeCompiledSystemData data;
    if (auto read = CompiledReadAll(sections, data); !read) {
        return read;
    }

    out = Move(data);
    return Result<void>::Success();
}

} // namespace rocks
