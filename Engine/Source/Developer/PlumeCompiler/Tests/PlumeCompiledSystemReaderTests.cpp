#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>

#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumePreviousUniform.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeUniformSourceKind.h>
#include <TestSupport/Test.h>

// PU4e3b 결과 형식 읽기 검사 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e3, 시험 목록 06.12.12절): 손으로 만든 구역 byte(기준 시스템 —
// 이미터 A 활성·B 비활성, uniform 근원 종류 다섯, 즉시 상수 하나, 이름 표)에서 결함 하나씩을 넣어
// 읽기 검사마다 CorruptData·Error 로그 하나(구역·원인)·out 그대로를 본다. 기준 byte는 읽기가
// 성공하고 근원 번호를 바꾼다.
namespace rocks::plume_compiler_test {

namespace {

constexpr StringView ReaderCorrupt = "Compiled Plume system data is corrupt in {Section}: {Cause}";
constexpr usize ReaderTextAlignment = 4;
constexpr usize ReaderCodeAlignment = 8;
constexpr uint32 ReaderCodeBytes = 8;
constexpr uint8 ReaderCodeFill = 0x11;
constexpr uint32 ReaderHugeLength = 1000;
constexpr uint32 ReaderUnknownRole = 13;
// 모르는 uniform 근원 종류다(마지막 종류 다음 — 종류가 늘어도 모르는 값으로 남는다).
constexpr uint32 ReaderUnknownKind = static_cast<uint32>(PlumeUniformSourceKind::Collection) + 1;
constexpr uint32 ReaderEmitterFlags = 3;
constexpr uint32 ReaderUnknownFlagBit = 1u << 2;
constexpr uint32 ReaderPersistentIdsFlag = 1u << 1;
// uniform 근원 표지의 모르는 bit다(previous bit 0 밖).
constexpr uint32 ReaderUnknownSourceFlag = 1u << 1;
constexpr int32 ReaderNone = -1;
constexpr int32 ReaderUntouched = 77;
constexpr uint32 ReaderScriptCount = 4;
// 이미터 수(A·B)·실행 순서 길이(활성 A 하나)·A slot·이미터 하나의 생성기·처리기 0개다.
constexpr uint32 ReaderEmitterCount = 2;
constexpr uint32 ReaderOrderCount = 1;
constexpr int32 ReaderSlotA = 0;
constexpr uint32 ReaderNoEvents = 0;
constexpr uint8 ReaderFloatBytes[] = {0, 0, 0x40, 0x40};
constexpr uint8 ReaderBadUtf8[] = {0xFF, 0xFE};

// 넣는 결함이다(None은 기준 byte).
enum class ReaderFault : uint32 {
    None,
    ValuePastSection,
    LengthPastSection,
    PaddingPastSection,
    LeftoverBytes,
    NonZeroPadding,
    NotUtf8,
    UnknownRole,
    SystemRoleOrder,
    EmitterRoleOrder,
    EmptyBytecode,
    UnknownType,
    DuplicateLayoutName,
    SystemStateRange,
    EmitterNameShape,
    EmitterNameReserved,
    EmitterIdTwice,
    EmitterNameTwice,
    UnknownFlags,
    ScriptCountMismatch,
    EmitterStateRange,
    SpawnInfoRange,
    SpawnInfoType,
    SpawnInfoOrder,
    SpawnInfoReversed,
    SpawnInfoOtherEmitter,
    SpawnInfoMissing,
    SystemStateBound,
    EmitterStateBound,
    ParticleLayoutCount,
    DisabledWithAttributes,
    LiveConstantDefaultSize,
    LiveConstantValueSize,
    LiveConstantTwice,
    UniformScriptCount,
    UniformTwice,
    SlotCountWrong,
    SlotOverlap,
    UnknownKind,
    EmitterFieldDisabled,
    EmitterFieldRange,
    EmitterFieldUnbound,
    InstanceIndexRange,
    InstanceTypeMismatch,
    LiveIndexRange,
    UnboundIndex,
    NameTableTwice,
    NameTablePrefix,
    EngineNameMissing,
    NameIndexRange,
    KindNameMismatch,
    StatsCount,
    StatsBytecodeSize,
    MissingSystemScripts,
    MissingEmitterScripts,
    DisabledStageScripts,
    MissingParticleLayouts,
    MissingSystemLayout,
    MissingParameterLayouts,
    MissingStats,
    LiveConstantTypeMismatch,
    EngineTypeMismatch,
    EmitterEngineNoEmitter,
    SlotsPastStats,
    SystemStateType,
    EmitterStateType,
    EmptyLiveConstants,
    UnusedNameEntry,
    DisabledExecutionState,
    DisabledSpawnInfo,
    DisabledPersistentIds,
    EmitterUnknownRole,
    NameIndexNegative,
    UserToEngine,
    LiveUnknownType,
    LowercaseUser,
    EmitterValueNoEmitter,
    EmitterNameMissing,
    EngineNameCase,
    // 결함이 아니라 받는 변형이다: 이미터 A의 제어 열 이름을 소문자 a.로 쓴다.
    ControlColumnCase,
    // PU5a 인스턴스 매개변수 표(8.15.4절): 입자 단계 스크립트의 매개변수, 근원 종류
    // InstanceAttribute·LiveConstant, 같은 이름(대소문자만 다름), 열이 될 수 없는
    // 타입(half·object), 근원 이미터 번호 범위, Unbound 번호, 엔진 타입 어긋남, 이름 표 번호 범위,
    // User 근원이 Engine 이름 표 줄을 가리킴, 이미터 번호 없는 이미터 엔진 값.
    ParameterInParticleStage,
    ParameterKindInstance,
    ParameterKindLive,
    ParameterTwice,
    ParameterHalfType,
    ParameterObjectType,
    ParameterEmitterRange,
    ParameterUnboundIndex,
    ParameterEngineType,
    ParameterNameIndexRange,
    ParameterKindName,
    ParameterEmitterNoEmitter,
    // PU5d1 이전 값 근원(08.18.3절): 모르는 표지 bit, 보간 생성이 아닌 스크립트의 이전 값,
    // 보간 생성 스크립트의 즉시 상수 이전 값. InterpolatedPrevious는 받는 변형이다(이미터 A 생성
    // 역할 ParticleSpawnInterpolated, 셋째 uniform이 A.Rate의 이전 값 PREV_A.Rate). 그 변형에서
    // 이전 값 짝이 틀린 것: 짝 이름 없음, 접두사 없음, 짝의 근원 종류 다름.
    UniformUnknownFlag,
    PreviousNotInterpolated,
    PreviousLiveConstant,
    InterpolatedPrevious,
    PreviousUnpaired,
    PreviousNoPrefix,
    PreviousPairMismatch,
    // PU11a1 컬렉션 표(형식 15 — 12.11.7절). CollectionUniform은 받는 변형이다: 이미터 A 생성의
    // 셋째 uniform이 컬렉션 Wind(표 하나)의 NPC.Wind.Speed를 읽는 Collection 근원이다. 그 뒤는
    // 그 변형에 넣는 결함이다.
    CollectionUniform,
    CollectionNullAsset,
    CollectionDotted,
    CollectionEmptyNamespace,
    CollectionAssetTwice,
    CollectionNamespaceTwice,
    CollectionParameterRange,
    CollectionParameterPrefix,
    CollectionParameterTwice,
    CollectionFirstUse,
    CollectionNotUsed,
    CollectionParameterUnused,
    CollectionParameterOrder,
    CollectionSourceRange,
    CollectionSourceName,
    CollectionSourceType,
};

// 컬렉션 시험 asset id다.
constexpr Guid ReaderCollectionWind{0xC011EC7100000000ull, 1};
constexpr Guid ReaderCollectionRain{0xC011EC7100000000ull, 2};

// 구역 하나의 byte를 쌓는다(정렬은 구역 처음 기준 — 읽기 cursor와 같다).
struct ReaderSection {
    void U32(uint32 value) noexcept {
        for (uint32 shift = 0; shift < 32; shift += 8) {
            Need(static_cast<bool>(bytes.TryPushBack(static_cast<uint8>(value >> shift))),
                 "reader test byte push failed");
        }
    }

    void I32(int32 value) noexcept {
        U32(static_cast<uint32>(value));
    }

    void U64(uint64 value) noexcept {
        U32(static_cast<uint32>(value));
        U32(static_cast<uint32>(value >> 32));
    }

    void Fill(usize count, uint8 value) noexcept {
        for (usize index = 0; index < count; ++index) {
            Need(static_cast<bool>(bytes.TryPushBack(value)), "reader test byte push failed");
        }
    }

    void Pad(usize alignment, uint8 value) noexcept {
        const usize rest = bytes.Size() % alignment;
        Fill(rest == 0 ? 0 : alignment - rest, value);
    }

    void Raw(Span<const uint8> data, usize alignment, uint8 padding = 0) noexcept {
        U32(static_cast<uint32>(data.Size()));
        Need(static_cast<bool>(bytes.TryAppend(data)), "reader test byte append failed");
        Pad(alignment, padding);
    }

    void Text(StringView text, uint8 padding = 0) noexcept {
        Raw(Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()),
            ReaderTextAlignment, padding);
    }

    void Role(PlumeScriptRole role) noexcept {
        U32(static_cast<uint32>(role));
    }

    void Code(uint32 size) noexcept {
        U32(size);
        Fill(size, ReaderCodeFill);
        Pad(ReaderCodeAlignment, 0);
    }

    // 인스턴스 매개변수 표 한 줄이다(이름·타입·근원 종류·번호·이미터 — 8.15.4절).
    void Parameter(StringView name, StringView type, uint32 kind, int32 index,
                   int32 emitter) noexcept {
        Text(name);
        Text(type);
        U32(kind);
        I32(index);
        I32(emitter);
    }

    // uniform 표 한 줄이다(이름·타입·slot·근원 종류·번호·이미터·표지 — 표지 bit 0은 이전 값).
    void Uniform(StringView name, StringView type, uint32 firstSlot, uint32 slotCount, uint32 kind,
                 int32 index, int32 emitter, uint32 flags = 0) noexcept {
        Text(name);
        Text(type);
        U32(firstSlot);
        U32(slotCount);
        U32(kind);
        I32(index);
        I32(emitter);
        U32(flags);
    }

    Array<uint8> bytes{TestAllocator()};
};

uint32 ReaderKind(PlumeUniformSourceKind kind) noexcept {
    return static_cast<uint32>(kind);
}

// 기준 시스템 byte에 fault를 넣어 만든다.
Array<uint8> ReaderBuild(ReaderFault fault) noexcept {
    using F = ReaderFault;
    const auto is = [fault](F expected) noexcept { return fault == expected; };
    const bool collection = static_cast<uint32>(fault) >= static_cast<uint32>(F::CollectionUniform);

    // SystemScripts: 시스템 생성·갱신.
    ReaderSection scripts;
    if (is(F::UnknownRole)) {
        scripts.U32(ReaderUnknownRole);
    } else {
        scripts.Role(is(F::SystemRoleOrder) ? PlumeScriptRole::SystemUpdate
                                            : PlumeScriptRole::SystemSpawn);
    }

    scripts.Code(is(F::EmptyBytecode) ? 0 : ReaderCodeBytes);
    scripts.Role(is(F::SystemRoleOrder) ? PlumeScriptRole::SystemSpawn
                                        : PlumeScriptRole::SystemUpdate);
    if (is(F::PaddingPastSection)) {
        // 정렬 채움 없이 구역이 끝난다(길이 5 — 8 정렬까지 3 byte 모자람).
        scripts.U32(ReaderCodeBytes - 3);
        scripts.Fill(ReaderCodeBytes - 3, ReaderCodeFill);
    } else {
        scripts.Code(ReaderCodeBytes);
    }

    // SystemLayout: System.ExecutionState·A.ExecutionState(실행 상태), A.Rate(float), A.Info(생성
    // 정보), 시스템 실행 상태 열 0.
    ReaderSection system;
    system.U32(4);
    if (is(F::LengthPastSection)) {
        system.U32(ReaderHugeLength);
    } else if (is(F::NotUtf8)) {
        system.Raw(Span<const uint8>(ReaderBadUtf8, sizeof(ReaderBadUtf8)), ReaderTextAlignment);
    } else {
        system.Text("System.ExecutionState");
    }

    system.Text(is(F::UnknownType) ? "nope" : PlumeExecutionStateTypeName);
    system.Text(is(F::DuplicateLayoutName) ? "System.ExecutionState" : "A.Rate",
                is(F::NonZeroPadding) ? 1 : 0);
    system.Text("float");
    system.Text(is(F::ControlColumnCase) ? "a.ExecutionState" : "A.ExecutionState");
    system.Text(PlumeExecutionStateTypeName);
    system.Text(is(F::SpawnInfoOtherEmitter) ? "B.Info"
                : is(F::ControlColumnCase)   ? "a.Info"
                                             : "A.Info");
    system.Text(PlumeSpawnInfoTypeName);
    system.I32(is(F::SystemStateRange)   ? 4
               : is(F::SystemStateType)  ? 1
               : is(F::SystemStateBound) ? 2
                                         : 0);

    // EmitterScripts: A(활성·영속 ID, 실행 상태 열 2, 생성 정보 하나), B(비활성).
    ReaderSection emitters;
    emitters.U32(2);
    emitters.U64(1);
    emitters.U64(1);
    emitters.Text(is(F::EmitterNameShape) ? "A.B" : is(F::EmitterNameReserved) ? "Particles" : "A");
    emitters.U32(is(F::UnknownFlags) ? ReaderEmitterFlags | ReaderUnknownFlagBit
                                     : ReaderEmitterFlags);
    emitters.U32(is(F::ScriptCountMismatch) ? 1 : 2);
    if (is(F::EmitterUnknownRole)) {
        emitters.U32(ReaderUnknownRole);
    } else {
        const bool interpolated = is(F::PreviousLiveConstant) || is(F::InterpolatedPrevious) ||
                                  is(F::PreviousUnpaired) || is(F::PreviousNoPrefix) ||
                                  is(F::PreviousPairMismatch);
        emitters.Role(is(F::EmitterRoleOrder) ? PlumeScriptRole::ParticleUpdate
                      : interpolated          ? PlumeScriptRole::ParticleSpawnInterpolated
                                              : PlumeScriptRole::ParticleSpawn);
    }

    emitters.Code(ReaderCodeBytes);
    emitters.Role(is(F::EmitterRoleOrder) ? PlumeScriptRole::ParticleSpawn
                                          : PlumeScriptRole::ParticleUpdate);
    emitters.Code(ReaderCodeBytes);
    // 단계 스크립트 수(형식 14 — 08.32.9.1절, 단계는 GPU 시스템 시험이 본다).
    emitters.U32(0);

    emitters.I32(is(F::EmitterStateRange)   ? 5
                 : is(F::EmitterStateType)  ? 1
                 : is(F::EmitterStateBound) ? 0
                                            : 2);
    // 생성 정보 열 3(A.Info). 타입 fault는 float 열 1, 차례 fault는 같은 번호 둘(겹침)·3 다음
    // 1(뒤집힘 — 1은 float 열이지만 차례 검사가 먼저), 다른 이미터 fault는 열 3 이름이 B.Info, 빠짐
    // fault는 빈 목록이다.
    const bool twoSpawnInfos = is(F::SpawnInfoOrder) || is(F::SpawnInfoReversed);
    emitters.U32(twoSpawnInfos ? 2 : is(F::SpawnInfoMissing) ? 0 : 1);
    if (!is(F::SpawnInfoMissing)) {
        emitters.I32(is(F::SpawnInfoRange) ? 9 : is(F::SpawnInfoType) ? 1 : 3);
    }

    if (twoSpawnInfos) {
        emitters.I32(is(F::SpawnInfoReversed) ? 1 : 3);
    }
    emitters.U64(is(F::EmitterIdTwice) ? 1 : 2);
    emitters.U64(is(F::EmitterIdTwice) ? 1 : 2);
    emitters.Text(is(F::EmitterNameTwice) ? "a" : "B");
    emitters.U32(is(F::DisabledPersistentIds) ? ReaderPersistentIdsFlag : 0);
    emitters.U32(0);
    emitters.U32(is(F::DisabledStageScripts) ? 1 : 0);
    emitters.I32(is(F::DisabledExecutionState) ? 0 : ReaderNone);
    emitters.U32(is(F::DisabledSpawnInfo) ? 1 : 0);
    if (is(F::DisabledSpawnInfo)) {
        emitters.I32(1);
    }

    // ParticleLayouts: A는 Particles.Age, B는 빔.
    ReaderSection particles;
    particles.U32(is(F::ParticleLayoutCount) ? 1 : 2);
    particles.U32(1);
    particles.Text("Particles.Age");
    particles.Text("float");
    if (is(F::DisabledWithAttributes)) {
        particles.U32(1);
        particles.Text("Particles.Age");
        particles.Text("float");
    } else {
        particles.U32(0);
    }

    // LiveConstants: Constants.A.G(float 3).
    ReaderSection constants;
    const uint32 constantCount = is(F::LiveConstantTwice) ? 2 : is(F::EmptyLiveConstants) ? 0 : 1;
    const Span<const uint8> value(ReaderFloatBytes, sizeof(ReaderFloatBytes));
    const Span<const uint8> shortValue(ReaderFloatBytes, 2);
    constants.U32(constantCount);
    for (uint32 index = 0; index < constantCount; ++index) {
        constants.Text("Constants.A.G");
        constants.Text(is(F::LiveUnknownType) ? "nope" : "float");
        constants.Raw(is(F::LiveConstantDefaultSize) ? shortValue : value, ReaderTextAlignment);
        constants.Raw(is(F::LiveConstantValueSize) ? shortValue : value, ReaderTextAlignment);
    }

    // ParameterLayouts: 시스템 생성(Engine·User), 시스템 갱신(없음), A 생성(인스턴스·즉시 상수·
    // 근원 없음), A 갱신(없음), 이름 표(Engine.DeltaTime, User.Scale). 스크립트마다 uniform 표 뒤에
    // 인스턴스 매개변수 표가 있다: 시스템 갱신만 User.Scale(User — 이름 표 1) 하나다.
    const auto parameterTable = [&](ReaderSection& section, bool owner) noexcept {
        const bool twice = is(F::ParameterTwice);
        section.U32(owner ? (twice ? 2 : 1) : 0);
        if (!owner) {
            return;
        }

        const uint32 kind =
            is(F::ParameterKindInstance)   ? ReaderKind(PlumeUniformSourceKind::InstanceAttribute)
            : is(F::ParameterKindLive)     ? ReaderKind(PlumeUniformSourceKind::LiveConstant)
            : is(F::ParameterUnboundIndex) ? ReaderKind(PlumeUniformSourceKind::Unbound)
            : is(F::ParameterEngineType) || is(F::ParameterEmitterNoEmitter)
                ? ReaderKind(PlumeUniformSourceKind::Engine)
                : ReaderKind(PlumeUniformSourceKind::User);
        const StringView type = is(F::ParameterHalfType)     ? "half"
                                : is(F::ParameterObjectType) ? "object"
                                : is(F::ParameterEngineType) || is(F::ParameterEmitterNoEmitter)
                                    ? "int"
                                    : "float";
        const int32 index = is(F::ParameterEngineType) || is(F::ParameterKindName) ||
                                    is(F::ParameterEmitterNoEmitter)
                                ? 0
                            : is(F::ParameterNameIndexRange) ? 7
                            : is(F::ParameterKindLive)       ? 0
                            : is(F::ParameterKindInstance)   ? 1
                                                             : 1;
        const StringView name = is(F::ParameterEngineType)         ? "Engine.DeltaTime"
                                : is(F::ParameterEmitterNoEmitter) ? "Engine.A.NumParticles"
                                                                   : "User.Scale";
        section.Parameter(name, type, kind, index, is(F::ParameterEmitterRange) ? 5 : ReaderNone);
        if (twice) {
            section.Parameter("user.SCALE", "float", ReaderKind(PlumeUniformSourceKind::User), 1,
                              ReaderNone);
        }
    };
    ReaderSection parameters;
    parameters.U32(is(F::UniformScriptCount) ? ReaderScriptCount - 1 : ReaderScriptCount);
    parameters.U32(2);
    // 이미터 값 엔진 이름(Engine.Emitter.·Emitter. — int)은 이미터 번호가 있어야 한다
    // (ParameterEmitterNoEmitter는 uniform에 이미터 A를 주고 매개변수에만 빠뜨린다).
    const bool emitterEngine = is(F::EmitterEngineNoEmitter) || is(F::EmitterValueNoEmitter) ||
                               is(F::ParameterEmitterNoEmitter);
    const StringView engineName = is(F::EmitterEngineNoEmitter) || is(F::ParameterEmitterNoEmitter)
                                      ? "Engine.Emitter.NumParticles"
                                  : is(F::EmitterValueNoEmitter) ? "Emitter.RandomSeed"
                                                                 : "Engine.DeltaTime";
    parameters.Uniform(engineName, emitterEngine || is(F::EngineTypeMismatch) ? "int" : "float", 0,
                       1, ReaderKind(PlumeUniformSourceKind::Engine),
                       is(F::KindNameMismatch)    ? 1
                       : is(F::NameIndexRange)    ? 5
                       : is(F::NameIndexNegative) ? -2
                                                  : 0,
                       is(F::ParameterEmitterNoEmitter) ? 0 : ReaderNone);
    parameters.Uniform("User.Scale", "float", 1, 1, ReaderKind(PlumeUniformSourceKind::User),
                       is(F::UserToEngine) ? 0 : 1, ReaderNone);
    parameterTable(parameters, false);
    parameters.U32(0);
    parameterTable(parameters, !is(F::ParameterInParticleStage));
    parameters.U32(3);
    parameters.Uniform("A.Rate", is(F::InstanceTypeMismatch) ? "int" : "float", 0,
                       is(F::SlotCountWrong) ? 2 : 1,
                       is(F::UnknownKind) ? ReaderUnknownKind
                                          : ReaderKind(PlumeUniformSourceKind::InstanceAttribute),
                       is(F::InstanceIndexRange) ? 4 : 1,
                       is(F::EmitterFieldDisabled) ? 1
                       : is(F::EmitterFieldRange)  ? 5
                                                   : 0,
                       is(F::UniformUnknownFlag)        ? ReaderUnknownSourceFlag
                       : is(F::PreviousNotInterpolated) ? PlumeUniformSourcePreviousFlag
                                                        : 0u);
    parameters.Uniform(
        is(F::UniformTwice) ? "A.Rate" : "Constants.A.G",
        is(F::LiveConstantTypeMismatch) ? "int" : "float", is(F::SlotOverlap) ? 0 : 1, 1,
        ReaderKind(PlumeUniformSourceKind::LiveConstant), is(F::LiveIndexRange) ? 1 : 0, 0,
        is(F::PreviousLiveConstant) ? PlumeUniformSourcePreviousFlag : 0u);
    const bool previousPair = is(F::InterpolatedPrevious) || is(F::PreviousUnpaired) ||
                              is(F::PreviousNoPrefix) || is(F::PreviousPairMismatch);
    if (previousPair) {
        parameters.Uniform(is(F::PreviousUnpaired)       ? "PREV_A.Nope"
                           : is(F::PreviousNoPrefix)     ? "A.Previous"
                           : is(F::PreviousPairMismatch) ? "PREV_Constants.A.G"
                                                         : "PREV_A.Rate",
                           "float", 2, 1, ReaderKind(PlumeUniformSourceKind::InstanceAttribute), 1,
                           0, PlumeUniformSourcePreviousFlag);
    } else if (collection) {
        parameters.Uniform(is(F::CollectionSourceName) ? "NPC.Wind.Calm" : "NPC.Wind.Speed",
                           is(F::CollectionSourceType) ? "int" : "float", 2, 1,
                           ReaderKind(PlumeUniformSourceKind::Collection),
                           is(F::CollectionSourceRange)      ? 3
                           : is(F::CollectionParameterOrder) ? 1
                                                             : 0,
                           0);
    } else {
        parameters.Uniform(
            "User.Missing", "float", 2, 1, ReaderKind(PlumeUniformSourceKind::Unbound),
            is(F::UnboundIndex) ? 0 : ReaderNone, is(F::EmitterFieldUnbound) ? 0 : ReaderNone);
    }

    parameterTable(parameters, false);
    parameters.U32(0);
    parameterTable(parameters, is(F::ParameterInParticleStage));
    parameters.U32(is(F::NameTableTwice) || is(F::UnusedNameEntry) ? 3 : 2);
    parameters.Text(is(F::EngineNameMissing)    ? "Engine.Nope"
                    : is(F::EmitterNameMissing) ? "Emitter.Nope"
                    : is(F::EngineNameCase)     ? "Engine.deltaTime"
                                                : engineName);
    parameters.Text(is(F::NameTablePrefix) ? "Users.Scale"
                    : is(F::LowercaseUser) ? "user.Scale"
                                           : "User.Scale");
    if (is(F::NameTableTwice)) {
        parameters.Text("User.Scale");
    }

    if (is(F::UnusedNameEntry)) {
        parameters.Text("User.Other");
    }

    // 컬렉션 표와 컬렉션 매개변수 표(형식 15 — 변형이 아니면 둘 다 비었다).
    if (!collection) {
        parameters.U32(0);
        parameters.U32(0);
    } else {
        const bool two = is(F::CollectionAssetTwice) || is(F::CollectionNamespaceTwice) ||
                         is(F::CollectionFirstUse) || is(F::CollectionNotUsed);
        parameters.U32(two ? 2 : 1);
        const Guid first = is(F::CollectionNullAsset) ? Guid{} : ReaderCollectionWind;
        parameters.U64(first.high);
        parameters.U64(first.low);
        parameters.Text(is(F::CollectionDotted)           ? "Wi.nd"
                        : is(F::CollectionEmptyNamespace) ? ""
                                                          : "Wind");
        if (two) {
            const Guid second =
                is(F::CollectionAssetTwice) ? ReaderCollectionWind : ReaderCollectionRain;
            parameters.U64(second.high);
            parameters.U64(second.low);
            parameters.Text(is(F::CollectionNamespaceTwice) ? "WIND" : "Rain");
        }

        const bool twoParameters = is(F::CollectionParameterTwice) ||
                                   is(F::CollectionParameterUnused) ||
                                   is(F::CollectionParameterOrder);
        parameters.U32(twoParameters ? 2 : 1);
        if (is(F::CollectionParameterOrder)) {
            parameters.U32(0);
            parameters.Text("NPC.Wind.Gust");
            parameters.Text("float");
        }

        parameters.U32(is(F::CollectionParameterRange) ? 5 : is(F::CollectionFirstUse) ? 1 : 0);
        parameters.Text(is(F::CollectionParameterPrefix) ? "NPC.Rain.Speed"
                        : is(F::CollectionFirstUse)      ? "NPC.Rain.Speed"
                                                         : "NPC.Wind.Speed");
        parameters.Text("float");
        if (is(F::CollectionParameterTwice) || is(F::CollectionParameterUnused)) {
            parameters.U32(0);
            parameters.Text(is(F::CollectionParameterTwice) ? "NPC.wind.SPEED" : "NPC.Wind.Gust");
            parameters.Text("float");
        }
    }

    // Stats: 활성 스크립트마다 다섯 칸.
    ReaderSection stats;
    stats.U32(is(F::StatsCount) ? ReaderScriptCount - 1 : ReaderScriptCount);
    for (uint32 index = 0; index < ReaderScriptCount; ++index) {
        stats.U32(1);
        stats.U32(1);
        stats.U32(0);
        stats.U32(index == 2 ? 3 : index == 0 ? (is(F::SlotsPastStats) ? 1 : 2) : 0);
        stats.U32(is(F::StatsBytecodeSize) && index == 0 ? ReaderCodeBytes + 1 : ReaderCodeBytes);
    }

    if (is(F::LeftoverBytes)) {
        stats.U32(0);
    }

    if (is(F::ValuePastSection)) {
        Need(static_cast<bool>(stats.bytes.TryResize(stats.bytes.Size() - 2)),
             "reader test resize failed");
    }

    // 이벤트 구역(형식 6 — 08.21.4절): A·B 모두 생성기·처리기 없음, 실행 순서는 A 하나다. 결함은
    // 이벤트 읽기 시험(PlumeCompiledEventReaderTests)이 넣는다.
    ReaderSection generators;
    generators.U32(ReaderEmitterCount);
    generators.U32(ReaderNoEvents);
    generators.U32(ReaderNoEvents);
    ReaderSection handlers;
    handlers.U32(ReaderEmitterCount);
    handlers.U32(ReaderNoEvents);
    handlers.U32(ReaderNoEvents);
    ReaderSection order;
    order.U32(ReaderOrderCount);
    order.I32(ReaderSlotA);

    const auto view = [](bool missing, const ReaderSection& section) noexcept {
        return missing ? Span<const uint8>() : section.bytes.View();
    };
    const PlumeCompiledSectionView sections[] = {
        {PlumeCompiledSection::SystemScripts, view(is(F::MissingSystemScripts), scripts)},
        {PlumeCompiledSection::EmitterScripts, view(is(F::MissingEmitterScripts), emitters)},
        {PlumeCompiledSection::ParticleLayouts, view(is(F::MissingParticleLayouts), particles)},
        {PlumeCompiledSection::SystemLayout, view(is(F::MissingSystemLayout), system)},
        {PlumeCompiledSection::ParameterLayouts, view(is(F::MissingParameterLayouts), parameters)},
        {PlumeCompiledSection::LiveConstants, constants.bytes.View()},
        {PlumeCompiledSection::Stats, view(is(F::MissingStats), stats)},
        {PlumeCompiledSection::EventGenerators, generators.bytes.View()},
        {PlumeCompiledSection::EventHandlers, handlers.bytes.View()},
        {PlumeCompiledSection::EmitterOrder, order.bytes.View()},
    };
    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(WritePlumeCompiledSystem(sections, bytes)), "reader test write failed");
    return bytes;
}

// fault를 넣은 byte 읽기가 CorruptData이고 Error 로그가 하나(구역·원인)이며 out이 그대로인가.
bool ReaderRejects(ReaderFault fault, StringView section, StringView cause) noexcept {
    const Array<uint8> bytes = ReaderBuild(fault);
    PlumeCompiledSystemData data;
    data.systemExecutionState = ReaderUntouched;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    auto read = ReadPlumeCompiledSystemData(bytes.View(), data);
    String expected(TestAllocator());
    Need(expected.TryAppend("Section=") && expected.TryAppend(section) &&
             expected.TryAppend(";Cause=") && expected.TryAppend(cause) && expected.TryAppend(";"),
         "reader test text failed");
    return !read && read.Error() == ErrorCode::CorruptData &&
           data.systemExecutionState == ReaderUntouched && data.emitters.IsEmpty() &&
           data.userNames.IsEmpty() && data.systemSpawn.bytecode.IsEmpty() &&
           logs.Count(LogLevel::Error, ReaderCorrupt) == 1 &&
           logs.CountWith(LogLevel::Error, ReaderCorrupt, expected.View()) == 1;
}

int32 ReaderEngineIndex(StringView name) noexcept {
    const PlumeEngineConstant* constant = FindPlumeEngineConstant(name);
    Need(constant != nullptr, "reader test engine name missing");
    return static_cast<int32>(constant - PlumeEngineConstants().Data());
}

} // namespace

TEST(PlumeCompiler_CompiledReaderBaseline) {
    // 기준 byte는 읽힌다. Engine 근원은 엔진 상수 표 번호, User 근원은 userNames 번호로 바뀌고
    // 나머지 근원 번호는 그대로다. 비활성 이미터는 빈 스크립트·layout이다.
    const Array<uint8> bytes = ReaderBuild(ReaderFault::None);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    CHECK(data.systemSpawn.role == PlumeScriptRole::SystemSpawn);
    CHECK(data.systemSpawn.bytecode.Size() == ReaderCodeBytes);
    CHECK(data.systemUpdate.role == PlumeScriptRole::SystemUpdate);
    CHECK(data.instanceLayout.VariableCount() == 4);
    CHECK(data.systemExecutionState == 0);
    REQUIRE(data.emitters.Size() == 2);
    const PlumeCompiledEmitterData& a = data.emitters[0];
    CHECK(a.name.View() == "A");
    CHECK(a.enabled && a.persistentIds);
    CHECK(a.executionState == 2);
    REQUIRE(a.spawnInfos.Size() == 1);
    CHECK(a.spawnInfos[0] == 3);
    CHECK(a.particleLayout.VariableCount() == 1);
    CHECK(a.particleLayout.RequiresPersistentIds());
    CHECK(a.particleSpawn.stats.uniformCount == 3);
    const PlumeCompiledEmitterData& b = data.emitters[1];
    CHECK(b.name.View() == "B");
    CHECK(!b.enabled && !b.persistentIds);
    CHECK(b.executionState == ReaderNone);
    CHECK(b.particleSpawn.bytecode.IsEmpty() && b.particleLayout.VariableCount() == 0);
    REQUIRE(data.liveConstants.Size() == 1);
    CHECK(data.liveConstants[0].name.View() == "Constants.A.G");
    REQUIRE(data.userNames.Size() == 1);
    CHECK(data.userNames[0].View() == "User.Scale");

    REQUIRE(data.systemSpawn.uniforms.Size() == 2);
    const PlumeUniformSource& engine = data.systemSpawn.uniforms[0].source;
    CHECK(engine.kind == PlumeUniformSourceKind::Engine);
    CHECK(engine.index == ReaderEngineIndex("Engine.DeltaTime"));
    const PlumeUniformSource& user = data.systemSpawn.uniforms[1].source;
    CHECK(user.kind == PlumeUniformSourceKind::User);
    CHECK(user.index == 0);
    REQUIRE(a.particleSpawn.uniforms.Size() == 3);
    CHECK(a.particleSpawn.uniforms[0].source.kind == PlumeUniformSourceKind::InstanceAttribute);
    CHECK(a.particleSpawn.uniforms[0].source.index == 1);
    CHECK(a.particleSpawn.uniforms[0].source.emitter == 0);
    CHECK(a.particleSpawn.uniforms[1].source.kind == PlumeUniformSourceKind::LiveConstant);
    CHECK(a.particleSpawn.uniforms[1].source.index == 0);
    CHECK(a.particleSpawn.uniforms[2].source.kind == PlumeUniformSourceKind::Unbound);
    CHECK(a.particleSpawn.uniforms[2].source.index == ReaderNone);
    CHECK(a.particleUpdate.uniforms.IsEmpty());

    // 인스턴스 매개변수(PU5a): 시스템 갱신의 User.Scale — User 근원은 userNames 번호, layout은
    // float 열 하나다. 다른 스크립트는 비어 있다.
    REQUIRE(data.systemUpdate.parameters.Size() == 1);
    CHECK(data.systemUpdate.parameters[0].name.View() == "User.Scale");
    CHECK(data.systemUpdate.parameters[0].type == PlumeTypes::Float);
    CHECK(data.systemUpdate.parameters[0].source.kind == PlumeUniformSourceKind::User);
    CHECK(data.systemUpdate.parameters[0].source.index == 0);
    CHECK(data.systemUpdate.parameterLayout.VariableCount() == 1);
    CHECK(data.systemUpdate.parameterLayout.FloatComponentCount() == 1);
    CHECK(data.systemSpawn.parameters.IsEmpty());
    CHECK(a.particleSpawn.parameters.IsEmpty() && a.particleUpdate.parameters.IsEmpty());
}

TEST(PlumeCompiler_CompiledReaderParameterChecks) {
    // PU5a 인스턴스 매개변수 표 검사(8.15.4절)마다 CorruptData·Error 로그 하나다.
    using F = ReaderFault;
    constexpr StringView section = "ParameterLayouts";
    CHECK(ReaderRejects(F::ParameterInParticleStage, section,
                        "a particle stage script has instance parameters"));
    CHECK(
        ReaderRejects(F::ParameterKindInstance, section, "a parameter source kind is not allowed"));
    CHECK(ReaderRejects(F::ParameterKindLive, section, "a parameter source kind is not allowed"));
    CHECK(ReaderRejects(F::ParameterTwice, section, "a parameter name appears twice in a script"));
    // half 매개변수는 받고 float 열로 넓힌다(형식 16 — 12.12.10절 PUD548).
    {
        const Array<uint8> bytes = ReaderBuild(F::ParameterHalfType);
        PlumeCompiledSystemData data;
        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        CHECK(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
        CHECK(data.systemUpdate.parameterLayout.FloatComponentCount() == 1);
        CHECK(data.systemUpdate.parameterLayout.HalfComponentCount() == 0);
        CHECK(logs.Count(LogLevel::Error, ReaderCorrupt) == 0);
    }
    CHECK(ReaderRejects(F::ParameterObjectType, section,
                        "a parameter type cannot be a parameter column"));
    CHECK(ReaderRejects(F::ParameterEmitterRange, section,
                        "a parameter source emitter does not match its kind"));
    CHECK(ReaderRejects(F::ParameterUnboundIndex, section,
                        "a parameter source index is out of range (unbound)"));
    CHECK(ReaderRejects(F::ParameterEngineType, section,
                        "an engine constant type differs from the declared type"));
    CHECK(ReaderRejects(F::ParameterNameIndexRange, section,
                        "a source index is out of range (name table)"));
    CHECK(ReaderRejects(F::ParameterKindName, section,
                        "a source kind does not match its name table entry"));
    CHECK(ReaderRejects(F::ParameterEmitterNoEmitter, section,
                        "an emitter engine value has no emitter"));
}

TEST(PlumeCompiler_CompiledReaderCommonChecks) {
    // 공통 꼴: 값·길이·채움이 구역 밖, 남는 byte, 채움 byte 0 아님, UTF-8 아님, 모르는 타입 이름.
    using F = ReaderFault;
    CHECK(ReaderRejects(F::ValuePastSection, "Stats", "a value runs past the section"));
    CHECK(ReaderRejects(F::LengthPastSection, "SystemLayout", "a length runs past the section"));
    CHECK(ReaderRejects(F::PaddingPastSection, "SystemScripts", "padding runs past the section"));
    CHECK(ReaderRejects(F::LeftoverBytes, "Stats", "the section has bytes left over"));
    CHECK(ReaderRejects(F::NonZeroPadding, "SystemLayout", "a padding byte is not zero"));
    CHECK(ReaderRejects(F::NotUtf8, "SystemLayout", "text is not UTF-8"));
    CHECK(ReaderRejects(F::UnknownType, "SystemLayout", "a type name is not registered"));
}

TEST(PlumeCompiler_CompiledReaderScriptChecks) {
    // 스크립트: 모르는 role, 시스템·이미터 role 순서, 바이트 코드 길이 0.
    using F = ReaderFault;
    CHECK(ReaderRejects(F::UnknownRole, "SystemScripts", "a script role is unknown"));
    CHECK(ReaderRejects(F::SystemRoleOrder, "SystemScripts", "script roles are out of order"));
    CHECK(ReaderRejects(F::EmitterRoleOrder, "EmitterScripts", "script roles are out of order"));
    CHECK(ReaderRejects(F::EmptyBytecode, "SystemScripts", "a bytecode is empty"));
}

TEST(PlumeCompiler_CompiledReaderLayoutAndEmitterChecks) {
    // layout 같은 이름, 실행 상태·생성 정보 번호 범위 밖·결합 규칙과 다름, 이미터 이름 꼴·예약
    // 이름·id 겹침· 대소문자만 다른 이름, 모르는 마커 bit, 스크립트 수·활성 마커 불일치, 입자
    // layout 수, 비활성 이미터의 속성.
    using F = ReaderFault;
    CHECK(ReaderRejects(F::DuplicateLayoutName, "SystemLayout",
                        "the layout cannot be rebuilt (duplicate or invalid variable)"));
    CHECK(ReaderRejects(F::SystemStateRange, "SystemLayout",
                        "the system execution state index is outside the system layout"));
    CHECK(ReaderRejects(F::EmitterNameShape, "EmitterScripts", "an emitter name is not valid"));
    CHECK(ReaderRejects(F::EmitterNameReserved, "EmitterScripts", "an emitter name is not valid"));
    CHECK(
        ReaderRejects(F::EmitterIdTwice, "EmitterScripts", "an emitter id or name appears twice"));
    CHECK(ReaderRejects(F::EmitterNameTwice, "EmitterScripts",
                        "an emitter id or name appears twice"));
    CHECK(ReaderRejects(F::UnknownFlags, "EmitterScripts", "emitter flags have unknown bits"));
    CHECK(ReaderRejects(F::ScriptCountMismatch, "EmitterScripts",
                        "the emitter script count does not match its enabled flag"));
    CHECK(ReaderRejects(F::EmitterStateRange, "EmitterScripts",
                        "an emitter execution state index is outside the system layout"));
    CHECK(ReaderRejects(F::SpawnInfoRange, "EmitterScripts",
                        "a spawn info index is outside the system layout"));
    CHECK(ReaderRejects(F::SpawnInfoType, "EmitterScripts",
                        "a spawn info column is not a spawn info"));
    CHECK(ReaderRejects(F::SpawnInfoOrder, "EmitterScripts",
                        "spawn info indices are not in layout order"));
    CHECK(ReaderRejects(F::SpawnInfoReversed, "EmitterScripts",
                        "spawn info indices are not in layout order"));
    // 결합 규칙으로 다시 만든 번호와 다름: 다른 이미터의 생성 정보 열, 빠진 열, 같은 타입의 다른
    // 실행 상태 열(시스템·이미터).
    CHECK(ReaderRejects(F::SpawnInfoOtherEmitter, "EmitterScripts",
                        "the spawn info list differs from the bound columns"));
    CHECK(ReaderRejects(F::SpawnInfoMissing, "EmitterScripts",
                        "the spawn info list differs from the bound columns"));
    CHECK(ReaderRejects(F::SystemStateBound, "SystemLayout",
                        "an execution state index is not the bound column"));
    CHECK(ReaderRejects(F::EmitterStateBound, "EmitterScripts",
                        "an execution state index is not the bound column"));
    CHECK(ReaderRejects(F::ParticleLayoutCount, "ParticleLayouts",
                        "the emitter count differs from EmitterScripts"));
    CHECK(ReaderRejects(F::DisabledWithAttributes, "ParticleLayouts",
                        "a disabled emitter has particle attributes"));
}

TEST(PlumeCompiler_CompiledReaderLiveConstantChecks) {
    // 즉시 상수: 기본값·값 길이가 타입과 다름, 이름 겹침.
    using F = ReaderFault;
    CHECK(ReaderRejects(F::LiveConstantDefaultSize, "LiveConstants",
                        "a live constant value size does not match its type"));
    CHECK(ReaderRejects(F::LiveConstantValueSize, "LiveConstants",
                        "a live constant value size does not match its type"));
    CHECK(
        ReaderRejects(F::LiveConstantTwice, "LiveConstants", "a live constant name appears twice"));
}

TEST(PlumeCompiler_CompiledReaderUniformChecks) {
    // uniform 표: 스크립트 수, 이름 겹침, slot 수가 타입과 다름, slot 겹침·순서, 모르는 근원 종류,
    // emitter 칸(비활성 이미터·범위 밖·근원 없음인데 이미터), 근원 번호 범위 밖(인스턴스·즉시
    // 상수·근원 없음·이름 표), 인스턴스 타입 다름, 이름 표 겹침·첫 마디·엔진 표에 없음, 종류와 이름
    // 표 줄 어긋남.
    using F = ReaderFault;
    constexpr StringView section = "ParameterLayouts";
    CHECK(ReaderRejects(F::UniformScriptCount, section,
                        "the script count does not match the active scripts"));
    CHECK(ReaderRejects(F::UniformTwice, section, "a uniform name appears twice in a script"));
    CHECK(
        ReaderRejects(F::SlotCountWrong, section, "a uniform slot count does not match its type"));
    CHECK(ReaderRejects(F::SlotOverlap, section, "uniform slots overlap or are out of order"));
    CHECK(ReaderRejects(F::UnknownKind, section, "a uniform source kind is unknown"));
    CHECK(ReaderRejects(F::EmitterFieldDisabled, section,
                        "a uniform source emitter does not match its kind"));
    CHECK(ReaderRejects(F::EmitterFieldRange, section,
                        "a uniform source emitter does not match its kind"));
    CHECK(ReaderRejects(F::EmitterFieldUnbound, section,
                        "a uniform source emitter does not match its kind"));
    CHECK(ReaderRejects(F::InstanceIndexRange, section,
                        "a uniform source index is out of range (instance attribute)"));
    CHECK(ReaderRejects(F::InstanceTypeMismatch, section,
                        "an instance attribute type differs from the system layout"));
    CHECK(ReaderRejects(F::LiveIndexRange, section,
                        "a uniform source index is out of range (live constant)"));
    CHECK(ReaderRejects(F::UnboundIndex, section,
                        "a uniform source index is out of range (unbound)"));
    CHECK(ReaderRejects(F::NameTableTwice, section, "a name table entry appears twice"));
    CHECK(ReaderRejects(F::NameTablePrefix, section,
                        "a name table entry is neither an engine constant nor a User name"));
    CHECK(ReaderRejects(F::EngineNameMissing, section,
                        "an engine name is not in the engine constant table"));
    CHECK(ReaderRejects(F::NameIndexRange, section, "a source index is out of range (name table)"));
    CHECK(ReaderRejects(F::KindNameMismatch, section,
                        "a source kind does not match its name table entry"));
}

TEST(PlumeCompiler_CompiledReaderPreviousSources) {
    // 이전 값 근원(08.18.3절): 보간 생성 스크립트의 InstanceAttribute 이전 값은 읽히고(역할·
    // previous 그대로), 모르는 표지 bit·보간 생성이 아닌 스크립트·즉시 상수 이전 값은 거부한다.
    using F = ReaderFault;
    const Array<uint8> bytes = ReaderBuild(F::InterpolatedPrevious);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    REQUIRE(data.emitters.Size() == 2);
    const PlumeCompiledScriptData& spawn = data.emitters[0].particleSpawn;
    CHECK(spawn.role == PlumeScriptRole::ParticleSpawnInterpolated);
    REQUIRE(spawn.uniforms.Size() == 3);
    CHECK(!spawn.uniforms[0].source.previous && !spawn.uniforms[1].source.previous);
    CHECK(spawn.uniforms[2].source.previous);
    CHECK(spawn.uniforms[2].name.View() == "PREV_A.Rate");
    CHECK(spawn.uniforms[2].source.kind == PlumeUniformSourceKind::InstanceAttribute);
    CHECK(!data.systemSpawn.uniforms[0].source.previous);

    constexpr StringView section = "ParameterLayouts";
    CHECK(ReaderRejects(F::UniformUnknownFlag, section, "a uniform source flag is unknown"));
    CHECK(ReaderRejects(F::PreviousNotInterpolated, section,
                        "a previous-frame uniform source is not allowed here"));
    CHECK(ReaderRejects(F::PreviousLiveConstant, section,
                        "a previous-frame uniform source is not allowed here"));
    constexpr StringView unpaired = "a previous-frame uniform has no matching current uniform";
    CHECK(ReaderRejects(F::PreviousUnpaired, section, unpaired));
    CHECK(ReaderRejects(F::PreviousNoPrefix, section, unpaired));
    CHECK(ReaderRejects(F::PreviousPairMismatch, section, unpaired));
}

TEST(PlumeCompiler_CompiledReaderSectionChecks) {
    // 필수 구역 없음(종류마다 — LiveConstants는 선택), Stats 스크립트 수·바이트 코드 크기 다름.
    using F = ReaderFault;
    constexpr StringView missing = "a required section is missing";
    CHECK(ReaderRejects(F::MissingSystemScripts, "SystemScripts", missing));
    CHECK(ReaderRejects(F::MissingEmitterScripts, "EmitterScripts", missing));
    CHECK(ReaderRejects(F::MissingParticleLayouts, "ParticleLayouts", missing));
    CHECK(ReaderRejects(F::MissingSystemLayout, "SystemLayout", missing));
    CHECK(ReaderRejects(F::MissingParameterLayouts, "ParameterLayouts", missing));
    CHECK(ReaderRejects(F::MissingStats, "Stats", missing));
    CHECK(ReaderRejects(F::StatsCount, "Stats",
                        "the stats script count differs from ParameterLayouts"));
    CHECK(ReaderRejects(F::StatsBytecodeSize, "Stats",
                        "the stats bytecode size differs from the bytecode"));
}

TEST(PlumeCompiler_CompiledReaderRuntimeSafetyChecks) {
    // PU4e3 리뷰 반영: 근원 타입(즉시 상수·엔진 표)이 uniform과 다름, 이미터 값 엔진 이름에 이미터
    // 없음, uniform slot이 Stats uniform 수 밖, 실행 상태 열 타입이 실행 상태 아님.
    using F = ReaderFault;
    constexpr StringView section = "ParameterLayouts";
    CHECK(ReaderRejects(F::LiveConstantTypeMismatch, section,
                        "a live constant type differs from its uniform"));
    CHECK(ReaderRejects(F::EngineTypeMismatch, section,
                        "an engine constant type differs from the declared type"));
    CHECK(ReaderRejects(F::EmitterEngineNoEmitter, section,
                        "an emitter engine value has no emitter"));
    CHECK(ReaderRejects(F::SlotsPastStats, "Stats",
                        "uniform slots run past the stats uniform count"));
    CHECK(ReaderRejects(F::SystemStateType, "SystemLayout",
                        "an execution state column is not an execution state"));
    CHECK(ReaderRejects(F::EmitterStateType, "EmitterScripts",
                        "an execution state column is not an execution state"));
}

TEST(PlumeCompiler_CompiledReaderCanonicalChecks) {
    // 정규 꼴만 받는다: 빈 LiveConstants 구역, 가리키지 않는 이름 표 줄, 비활성 이미터의 실행 상태·
    // 생성 정보·영속 ID 마커.
    using F = ReaderFault;
    CHECK(ReaderRejects(F::EmptyLiveConstants, "LiveConstants", "an empty section is present"));
    CHECK(ReaderRejects(F::UnusedNameEntry, "ParameterLayouts", "a name table entry is not used"));
    CHECK(ReaderRejects(F::DisabledExecutionState, "EmitterScripts",
                        "a disabled emitter has execution data"));
    CHECK(ReaderRejects(F::DisabledSpawnInfo, "EmitterScripts",
                        "a disabled emitter has execution data"));
    CHECK(ReaderRejects(F::DisabledPersistentIds, "EmitterScripts",
                        "a disabled emitter has the persistent id flag"));
}

TEST(PlumeCompiler_CompiledReaderMoreChecks) {
    // 목록 밖 빈틈: 이미터 스크립트의 모르는 role, 이름 표 번호 음수, User 근원이 Engine 줄을
    // 가리킴, 즉시 상수의 모르는 타입, 첫 마디 대소문자 다름(user.).
    using F = ReaderFault;
    CHECK(ReaderRejects(F::EmitterUnknownRole, "EmitterScripts", "a script role is unknown"));
    // 단계 스크립트(형식 14): 비활성 이미터는 0개다.
    CHECK(ReaderRejects(F::DisabledStageScripts, "EmitterScripts",
                        "a disabled emitter has simulation stage scripts"));
    CHECK(ReaderRejects(F::NameIndexNegative, "ParameterLayouts",
                        "a source index is out of range (name table)"));
    CHECK(ReaderRejects(F::UserToEngine, "ParameterLayouts",
                        "a source kind does not match its name table entry"));
    CHECK(ReaderRejects(F::LiveUnknownType, "LiveConstants", "a type name is not registered"));
    CHECK(ReaderRejects(F::LowercaseUser, "ParameterLayouts",
                        "a name table entry is neither an engine constant nor a User name"));
}

TEST(PlumeCompiler_CompiledReaderEmitterEngineNames) {
    // PU4f2a: 엔진 상수 표 이름은 Emitter.로도 시작한다(Emitter.RandomSeed — 이미터가 주는 값).
    // 이미터 번호가 없으면 이미터 값이라 거부하고, 표에 없는 Emitter. 이름과 대소문자가 다른 표
    // 이름(정규 꼴은 표 이름 그대로)은 엔진 표에 없는 이름이다.
    using F = ReaderFault;
    constexpr StringView section = "ParameterLayouts";
    CHECK(
        ReaderRejects(F::EmitterValueNoEmitter, section, "an emitter engine value has no emitter"));
    CHECK(ReaderRejects(F::EmitterNameMissing, section,
                        "an engine name is not in the engine constant table"));
    CHECK(ReaderRejects(F::EngineNameCase, section,
                        "an engine name is not in the engine constant table"));
}

TEST(PlumeCompiler_CompiledReaderControlColumnCase) {
    // 제어 열 결합 규칙은 이름을 ASCII 대소문자 무시로 비교한다(PlumeControlColumns.h — layout
    // 찾기와 같음). 이미터 A의 열 이름이 a.ExecutionState·a.Info여도 읽기가 다시 만든 번호와 같아
    // 받는다.
    const Array<uint8> bytes = ReaderBuild(ReaderFault::ControlColumnCase);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    REQUIRE(data.emitters.Size() == 2);
    const PlumeCompiledEmitterData& a = data.emitters[0];
    CHECK(a.name.View() == "A");
    CHECK(a.executionState == 2);
    REQUIRE(a.spawnInfos.Size() == 1);
    CHECK(a.spawnInfos[0] == 3);
}

TEST(PlumeCompiler_CompiledReaderCollections) {
    // 형식 15 컬렉션 표(12.11.7절): 받는 변형은 컬렉션 하나·매개변수 하나와 Collection 근원
    // uniform이고, 표·근원 검사마다 ParameterLayouts 구역의 CorruptData다.
    using F = ReaderFault;
    {
        const Array<uint8> bytes = ReaderBuild(F::CollectionUniform);
        PlumeCompiledSystemData data;
        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
        REQUIRE(data.collections.Size() == 1);
        CHECK(data.collections[0].asset.value == ReaderCollectionWind);
        CHECK(data.collections[0].collectionNamespace.View() == "Wind");
        REQUIRE(data.collectionParameters.Size() == 1);
        CHECK(data.collectionParameters[0].collection == 0);
        CHECK(data.collectionParameters[0].name.View() == "NPC.Wind.Speed");
        CHECK(data.collectionParameters[0].type == PlumeTypes::Float);
    }

    {
        // 기준 byte(컬렉션 없음)는 빈 표 둘이다.
        const Array<uint8> bytes = ReaderBuild(F::None);
        PlumeCompiledSystemData data;
        REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
        CHECK(data.collections.IsEmpty());
        CHECK(data.collectionParameters.IsEmpty());
    }

    const StringView section = "ParameterLayouts";
    CHECK(ReaderRejects(F::CollectionNullAsset, section, "a parameter collection asset is null"));
    CHECK(ReaderRejects(F::CollectionDotted, section,
                        "a parameter collection namespace is empty or has a dot"));
    CHECK(ReaderRejects(F::CollectionEmptyNamespace, section,
                        "a parameter collection namespace is empty or has a dot"));
    CHECK(ReaderRejects(F::CollectionAssetTwice, section,
                        "a parameter collection asset appears twice"));
    CHECK(ReaderRejects(F::CollectionNamespaceTwice, section,
                        "a parameter collection namespace appears twice"));
    CHECK(ReaderRejects(F::CollectionParameterRange, section,
                        "a collection parameter collection is out of range"));
    CHECK(ReaderRejects(F::CollectionParameterPrefix, section,
                        "a collection parameter name is not in its collection namespace"));
    CHECK(ReaderRejects(F::CollectionParameterTwice, section,
                        "a collection parameter name appears twice"));
    CHECK(ReaderRejects(F::CollectionFirstUse, section,
                        "parameter collections are not in first use order"));
    CHECK(ReaderRejects(F::CollectionNotUsed, section, "a parameter collection is not used"));
    CHECK(
        ReaderRejects(F::CollectionParameterUnused, section, "a collection parameter is not used"));
    CHECK(ReaderRejects(F::CollectionParameterOrder, section,
                        "collection parameters are not in first use order"));
    CHECK(ReaderRejects(F::CollectionSourceRange, section,
                        "a source index is out of range (collection parameter)"));
    CHECK(ReaderRejects(F::CollectionSourceName, section,
                        "a collection source name differs from its collection parameter"));
    CHECK(ReaderRejects(F::CollectionSourceType, section,
                        "a collection source type differs from its collection parameter"));
}

} // namespace rocks::plume_compiler_test
