#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeExecutionState.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <TestSupport/Test.h>

// PU5g3 결과 형식 6 이벤트 시험이다(Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md
// 8.21.4절): 이벤트를 쓰는 이미터 A, A의 Hit를 받는 처리기 둘을 가진 이미터 B, 비활성 이미터 C를
// 컴파일해 왕복·결정성을 보고, 그 byte의 이벤트 구역(과 처리기 스크립트 역할)을 손으로 만든 결함
// byte로 바꿔 읽기 검사마다 CorruptData·Error 로그 하나(구역·원인)·out 그대로를 본다.
namespace rocks::plume_compiler_test::event_reader_test {

namespace {

constexpr StringView EventReaderCorrupt =
    "Compiled Plume system data is corrupt in {Section}: {Cause}";
constexpr uint64 EventReaderHigh = 0xEFEF;
constexpr uint64 EventReaderFirstLow = 0x7001;
constexpr uint64 EventReaderSecondLow = 0x7002;
constexpr float EventReaderPayload = 4.0f;
constexpr int32 EventReaderSpawnNumber = 3;
constexpr int32 EventReaderMaxEvents = 6;
constexpr int32 EventReaderMinSpawn = 1;
constexpr int32 EventReaderStateActive = static_cast<int32>(PlumeExecutionState::Active);
constexpr uint32 EventReaderEmitters = 3;
constexpr uint32 EventReaderRandomFlag = 1u << 0;
constexpr uint32 EventReaderUpdateInitialFlag = 1u << 1;
constexpr uint32 EventReaderUnknownFlag = 1u << 2;
constexpr uint32 EventReaderSingleParticle = 2;
constexpr uint32 EventReaderUnknownMode = 3;
constexpr int32 EventReaderNone = -1;
// -1(없음)도 아닌 음수다.
constexpr int32 EventReaderBelowNone = -2;
constexpr int32 EventReaderFarSlot = 7;
// 형식의 mode 값이다(EveryParticle 0·SpawnedParticles 1).
constexpr uint32 EventReaderEveryParticle = 0;
constexpr uint32 EventReaderSpawned = 1;
// B의 처리기 수·실행 순서 길이(A·B)·생성기 하나·둘이다.
constexpr uint32 EventReaderHandlerCount = 2;
constexpr uint32 EventReaderOrderCount = 2;
constexpr uint32 EventReaderOneGenerator = 1;
constexpr uint32 EventReaderTwoGenerators = 2;
// 원천 A·받는 B·비활성 C slot이다.
constexpr int32 EventReaderSourceSlot = 0;
constexpr int32 EventReaderReceiverSlot = 1;
constexpr int32 EventReaderDisabledSlot = 2;
// 데이터셋 번호 범위 끝(PlumeVmMaxDataSets — 범위 밖 첫 값)이다.
constexpr int32 EventReaderPastDataSets = static_cast<int32>(PlumeVmMaxDataSets);
// 첫째·둘째 이벤트 데이터셋 번호(0은 입자 데이터셋)·입자 데이터셋 번호다.
constexpr int32 EventReaderFirstDataSet = 1;
constexpr int32 EventReaderSecondDataSet = 2;
constexpr int32 EventReaderParticleDataSet = 0;
// 생성기 0번(Hit)이다.
constexpr int32 EventReaderFirstGenerator = 0;
// B의 첫 처리기 스크립트 번호(입자 생성·갱신 다음)다.
constexpr uint32 EventReaderFirstHandlerScript = 2;
// uint32 한 칸의 bit 수·byte bit 수다.
constexpr uint32 EventReaderWordBits = 32;
constexpr uint32 EventReaderByteBits = 8;
constexpr int32 EventReaderUntouched = 77;
constexpr usize EventReaderTextAlignment = 4;
constexpr usize EventReaderCodeAlignment = 8;
// 잘림 결함이 구역 끝에서 빼는 byte 수(int32 칸 반)다.
constexpr usize EventReaderCutBytes = 2;
// 이미터 머리의 id 칸(uint64 둘) byte 수다.
constexpr usize EventReaderIdBytes = 16;

Guid EventReaderId(uint64 low) noexcept {
    return Guid{EventReaderHigh, low};
}

// 넣는 결함이다(None은 컴파일 결과 그대로의 이벤트 구역을 손으로 다시 만든 byte).
enum class EventReaderFault : uint32 {
    None,
    // 받는 변형이다: 둘째 처리기의 원천이 비활성(-1·-1)이다.
    SourceNone,
    GeneratorEmitterCount,
    GeneratorEmptyName,
    GeneratorOrder,
    GeneratorTwice,
    GeneratorEmptyLayout,
    GeneratorBadLayout,
    GeneratorUnused,
    GeneratorDataSetRange,
    GeneratorDataSetGap,
    GeneratorDataSetTwice,
    // 갱신 데이터셋 0(입자)·-2·생성 쪽 범위 밖·틈·겹침이다.
    GeneratorDataSetZero,
    GeneratorDataSetNegative,
    GeneratorSpawnRange,
    GeneratorSpawnGap,
    GeneratorSpawnTwice,
    GeneratorDisabled,
    HandlerEmitterCount,
    HandlerCountMismatch,
    HandlerOnDisabled,
    HandlerTwice,
    HandlerSingleParticle,
    HandlerUnknownMode,
    HandlerNegative,
    HandlerNegativeMax,
    HandlerNegativeMin,
    HandlerFlags,
    HandlerSourceRange,
    HandlerSourceNegative,
    HandlerSourceDisabled,
    HandlerNoneWithGenerator,
    HandlerGeneratorRange,
    HandlerGeneratorMissing,
    HandlerGeneratorNegative,
    OrderCount,
    OrderDisabled,
    OrderTwice,
    OrderRange,
    OrderNegative,
    MissingGenerators,
    MissingHandlers,
    MissingOrder,
    HandlerScriptRole,
    // 새 구역 끝 값이 잘림(뒤 byte 둘을 뺌)·남는 byte(0 넷을 더함)다.
    GeneratorsTruncated,
    HandlersTruncated,
    OrderTruncated,
    GeneratorsTrailing,
    HandlersTrailing,
    OrderTrailing,
};

// 구역 하나의 byte를 쌓는다(정렬은 구역 처음 기준 — 읽기 cursor와 같다).
struct EventReaderSection {
    void U32(uint32 value) noexcept {
        for (uint32 shift = 0; shift < EventReaderWordBits; shift += EventReaderByteBits) {
            Need(static_cast<bool>(bytes.TryPushBack(static_cast<uint8>(value >> shift))),
                 "event reader byte push failed");
        }
    }

    void I32(int32 value) noexcept {
        U32(static_cast<uint32>(value));
    }

    void U64(uint64 value) noexcept {
        U32(static_cast<uint32>(value));
        U32(static_cast<uint32>(value >> EventReaderWordBits));
    }

    void Text(StringView text) noexcept {
        U32(static_cast<uint32>(text.ByteCount()));
        Need(static_cast<bool>(bytes.TryAppend(
                 Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()))),
             "event reader text failed");
        while (bytes.Size() % EventReaderTextAlignment != 0) {
            Need(static_cast<bool>(bytes.TryPushBack(0)), "event reader pad failed");
        }
    }

    // 생성기 한 줄이다(변수는 name·type 쌍).
    void Generator(StringView name, std::initializer_list<ScriptPin> variables, int32 spawn,
                   int32 update) noexcept {
        Text(name);
        U32(static_cast<uint32>(variables.size()));
        for (const ScriptPin& variable : variables) {
            Text(variable.name);
            Text(variable.type);
        }

        I32(spawn);
        I32(update);
    }

    // 처리기 한 줄이다.
    void Handler(uint64 low, uint32 mode, int32 spawnNumber, int32 maxEvents, int32 minSpawn,
                 uint32 flags, int32 source, int32 generator) noexcept {
        U64(EventReaderHigh);
        U64(low);
        U32(mode);
        I32(spawnNumber);
        I32(maxEvents);
        I32(minSpawn);
        U32(flags);
        I32(source);
        I32(generator);
    }

    Array<uint8> bytes{TestAllocator()};
};

// 장면: A(slot 0)는 입자 갱신이 Hit{Value float}를 쓰고, B(slot 1)는 A의 Hit를 받는 처리기
// 둘(첫째는 ReadEvent로 Mass를 쓰고 둘째는 읽지 않음 — SpawnedParticles), C(slot 2)는 비활성이다.
struct EventReaderScene {
    explicit EventReaderScene(ScriptEnv& environment) noexcept
        : env(environment), a(environment), b(environment), c(environment), system(environment) {
        SystemEventChains(a, "Hit", EventReaderPayload);
        SystemDefaultChains(b);
        SystemDefaultChains(c);
        const Guid first =
            b.doc.Output(PlumeScriptRole::ParticleEvent, EventReaderId(EventReaderFirstLow));
        const Guid read = b.doc.Event(PlumeNodeKind::ReadEvent, "Hit", {{"Value", "float"}});
        const Guid set = b.doc.MapSet({{"Particles.Mass", "float"}});
        b.doc.Connect(b.map, "Output", read, "Source");
        b.doc.Connect(read, "Dest", set, "Source");
        b.doc.Connect(read, "Value", set, "Particles.Mass");
        b.doc.Connect(set, "Dest", first, "Source");
        const Guid second =
            b.doc.Output(PlumeScriptRole::ParticleEvent, EventReaderId(EventReaderSecondLow));
        b.doc.Connect(b.map, "Output", second, "Source");
        handlers[0].id = EventReaderId(EventReaderFirstLow);
        handlers[0].output = first;
        handlers[0].sourceEmitterId = StageEmitterId(0);
        handlers[0].sourceEventName = env.Intern("Hit");
        handlers[1] = handlers[0];
        handlers[1].id = EventReaderId(EventReaderSecondLow);
        handlers[1].output = second;
        handlers[1].mode = PlumeScriptExecutionMode::SpawnedParticles;
        handlers[1].spawnNumber = EventReaderSpawnNumber;
        handlers[1].maxEventsPerFrame = EventReaderMaxEvents;
        handlers[1].minSpawnNumber = EventReaderMinSpawn;
        handlers[1].randomSpawnNumber = true;
        handlers[1].updateInitialValues = false;

        const Guid spawnMap = system.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid state = system.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        system.SetValue(state, "System.ExecutionState", IntBytes({EventReaderStateActive}));
        system.Connect(spawnMap, "Output", state, "Source");
        spawn = system.Output(PlumeScriptRole::SystemSpawn);
        StageChain(system, state, "Dest",
                   {StageEmitterRef(system, StageEmitterId(0), PlumeScriptRole::EmitterSpawn),
                    StageEmitterRef(system, StageEmitterId(1), PlumeScriptRole::EmitterSpawn),
                    StageEmitterRef(system, StageEmitterId(2), PlumeScriptRole::EmitterSpawn)},
                   spawn);
        update = StageSystem(
            system, PlumeScriptRole::SystemUpdate,
            {StageEmitterRef(system, StageEmitterId(0), PlumeScriptRole::EmitterUpdate),
             StageEmitterRef(system, StageEmitterId(1), PlumeScriptRole::EmitterUpdate),
             StageEmitterRef(system, StageEmitterId(2), PlumeScriptRole::EmitterUpdate)});
    }

    PlumeCompiledSystem Compile() noexcept {
        PlumeSystemCompileEmitter emitters[] = {a.Entry(0, "A"), b.Entry(1, "B"), c.Entry(2, "C")};
        emitters[1].eventHandlers = handlers;
        emitters[2].enabled = false;
        system.Canonicalize();
        PlumeSystemCompileRequest request{system.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        auto compiled = CompilePlumeSystem(request);
        Need(static_cast<bool>(compiled), "CompilePlumeSystem failed");
        return Move(compiled.Value());
    }

    ScriptEnv& env;
    SystemEmitterDoc a;
    SystemEmitterDoc b;
    SystemEmitterDoc c;
    ScriptDoc system;
    Guid spawn;
    Guid update;
    PlumeSystemCompileEventHandler handlers[2];
};

Array<uint8> EventReaderWrite(const PlumeCompiledSystem& compiled) noexcept {
    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)),
         "event reader write failed");
    return bytes;
}

// EmitterScripts 구역에서 B(이미터 1)의 첫 처리기 스크립트 역할 칸 offset이다(구역 걷기 — 머리
// id·이름·표지·스크립트 수, 스크립트마다 역할·길이·byte·8 정렬, 단계 스크립트, 실행 상태·생성
// 정보).
usize EventReaderHandlerRoleOffset(Span<const uint8> section) noexcept {
    usize at = 0;
    const auto u32 = [&]() noexcept {
        Need(at + sizeof(uint32) <= section.Size(), "event reader walk ran past the section");
        const uint32 value = static_cast<uint32>(section[at]) |
                             (static_cast<uint32>(section[at + 1]) << 8) |
                             (static_cast<uint32>(section[at + 2]) << 16) |
                             (static_cast<uint32>(section[at + 3]) << 24);
        at += sizeof(uint32);
        return value;
    };

    const auto align = [&](usize alignment) noexcept {
        at += (alignment - at % alignment) % alignment;
    };

    const uint32 emitters = u32();
    for (uint32 emitter = 0; emitter < emitters; ++emitter) {
        at += EventReaderIdBytes;
        at += u32();
        align(EventReaderTextAlignment);
        u32();
        const uint32 scripts = u32();
        for (uint32 script = 0; script < scripts; ++script) {
            const usize role = at;
            u32();
            if (emitter == static_cast<uint32>(EventReaderReceiverSlot) &&
                script == EventReaderFirstHandlerScript) {
                return role;
            }

            at += u32();
            align(EventReaderCodeAlignment);
        }

        // 단계 스크립트(형식 14 — 수 다음 역할·byte).
        const uint32 stages = u32();
        for (uint32 stage = 0; stage < stages; ++stage) {
            u32();
            at += u32();
            align(EventReaderCodeAlignment);
        }

        u32();
        at += static_cast<usize>(u32()) * sizeof(uint32);
    }

    platform::Fatal("event reader handler script is missing");
    return 0;
}

// 컴파일 결과 byte의 이벤트 구역을 fault를 넣은 손 byte로 바꾼 byte다.
Array<uint8> EventReaderBuild(const Array<uint8>& base, EventReaderFault fault) noexcept {
    using F = EventReaderFault;
    const auto is = [fault](F expected) noexcept { return fault == expected; };

    // EventGenerators: A는 Hit(갱신 1), B·C는 없음.
    EventReaderSection generators;
    generators.U32(is(F::GeneratorEmitterCount) ? EventReaderEmitters - 1 : EventReaderEmitters);
    if (is(F::GeneratorSpawnTwice)) {
        // Alpha(생성 1)·Hit(생성 1·갱신 1) — 생성 쪽 번호 겹침.
        generators.U32(EventReaderTwoGenerators);
        generators.Generator("Alpha", {{"Value", "float"}}, EventReaderFirstDataSet,
                             EventReaderNone);
        generators.Generator("Hit", {{"Value", "float"}}, EventReaderFirstDataSet,
                             EventReaderFirstDataSet);
    } else if (is(F::GeneratorOrder) || is(F::GeneratorTwice) || is(F::GeneratorDataSetTwice)) {
        generators.U32(EventReaderTwoGenerators);
        generators.Generator(is(F::GeneratorOrder)   ? "Hit"
                             : is(F::GeneratorTwice) ? "Hit"
                                                     : "Alpha",
                             {{"Value", "float"}}, EventReaderNone, EventReaderFirstDataSet);
        generators.Generator(
            is(F::GeneratorOrder) ? "Alpha" : "Hit", {{"Value", "float"}}, EventReaderNone,
            is(F::GeneratorDataSetTwice) ? EventReaderFirstDataSet : EventReaderSecondDataSet);
    } else {
        generators.U32(EventReaderOneGenerator);
        const int32 update = is(F::GeneratorUnused)            ? EventReaderNone
                             : is(F::GeneratorDataSetRange)    ? EventReaderPastDataSets
                             : is(F::GeneratorDataSetGap)      ? EventReaderSecondDataSet
                             : is(F::GeneratorDataSetZero)     ? EventReaderParticleDataSet
                             : is(F::GeneratorDataSetNegative) ? EventReaderBelowNone
                                                               : EventReaderFirstDataSet;
        const int32 spawn = is(F::GeneratorSpawnRange) ? EventReaderPastDataSets
                            : is(F::GeneratorSpawnGap) ? EventReaderSecondDataSet
                                                       : EventReaderNone;
        const StringView name = is(F::GeneratorEmptyName) ? StringView() : StringView("Hit");
        if (is(F::GeneratorEmptyLayout)) {
            generators.Generator(name, {}, spawn, update);
        } else if (is(F::GeneratorBadLayout)) {
            generators.Generator(name, {{"Value", "float"}, {"Value", "float"}}, spawn, update);
        } else {
            generators.Generator(name, {{"Value", "float"}}, spawn, update);
        }
    }

    generators.U32(0);
    if (is(F::GeneratorDisabled)) {
        generators.U32(EventReaderOneGenerator);
        generators.Generator("Hit", {{"Value", "float"}}, EventReaderNone, EventReaderFirstDataSet);
    } else {
        generators.U32(0);
    }

    // EventHandlers: A 없음, B 둘(요청 차례), C 없음.
    EventReaderSection handlers;
    handlers.U32(is(F::HandlerEmitterCount) ? EventReaderEmitters - 1 : EventReaderEmitters);
    // 결함 이미터(A·C)에 넣는 처리기 한 줄이다.
    const auto stray = [&handlers]() noexcept {
        handlers.Handler(EventReaderFirstLow, EventReaderEveryParticle, 0, 0, 0,
                         EventReaderUpdateInitialFlag, EventReaderSourceSlot,
                         EventReaderFirstGenerator);
    };

    handlers.U32(is(F::HandlerCountMismatch) ? 1 : 0);
    if (is(F::HandlerCountMismatch)) {
        stray();
    }

    handlers.U32(EventReaderHandlerCount);
    const int32 firstSource = is(F::HandlerSourceRange)         ? EventReaderFarSlot
                              : is(F::HandlerSourceDisabled)    ? EventReaderDisabledSlot
                              : is(F::HandlerNoneWithGenerator) ? EventReaderNone
                              : is(F::HandlerSourceNegative)    ? EventReaderBelowNone
                                                                : EventReaderSourceSlot;
    const int32 firstGenerator = is(F::HandlerGeneratorRange)      ? EventReaderFirstGenerator + 1
                                 : is(F::HandlerGeneratorMissing)  ? EventReaderNone
                                 : is(F::HandlerGeneratorNegative) ? EventReaderBelowNone
                                                                   : EventReaderFirstGenerator;
    handlers.Handler(EventReaderFirstLow,
                     is(F::HandlerSingleParticle) ? EventReaderSingleParticle
                     : is(F::HandlerUnknownMode)  ? EventReaderUnknownMode
                                                  : EventReaderEveryParticle,
                     is(F::HandlerNegative) ? EventReaderNone : 0,
                     is(F::HandlerNegativeMax) ? EventReaderNone : 0,
                     is(F::HandlerNegativeMin) ? EventReaderNone : 0,
                     EventReaderUpdateInitialFlag |
                         (is(F::HandlerFlags) ? EventReaderUnknownFlag : 0),
                     firstSource, firstGenerator);
    handlers.Handler(is(F::HandlerTwice) ? EventReaderFirstLow : EventReaderSecondLow,
                     EventReaderSpawned, EventReaderSpawnNumber, EventReaderMaxEvents,
                     EventReaderMinSpawn, EventReaderRandomFlag,
                     is(F::SourceNone) ? EventReaderNone : EventReaderSourceSlot,
                     is(F::SourceNone) ? EventReaderNone : EventReaderFirstGenerator);
    handlers.U32(is(F::HandlerOnDisabled) ? 1 : 0);
    if (is(F::HandlerOnDisabled)) {
        stray();
    }

    // EmitterOrder: A 다음 B.
    EventReaderSection order;
    order.U32(is(F::OrderCount) ? EventReaderOrderCount - 1 : EventReaderOrderCount);
    order.I32(EventReaderSourceSlot);
    if (!is(F::OrderCount)) {
        order.I32(is(F::OrderDisabled)   ? EventReaderDisabledSlot
                  : is(F::OrderTwice)    ? EventReaderSourceSlot
                  : is(F::OrderRange)    ? EventReaderFarSlot
                  : is(F::OrderNegative) ? EventReaderNone
                                         : EventReaderReceiverSlot);
    }

    // 잘림은 마지막 int32를 반만 남기고, 남는 byte는 0 칸 하나를 더한다.
    const auto cut = [](EventReaderSection& section) noexcept {
        Need(static_cast<bool>(section.bytes.TryResize(section.bytes.Size() - EventReaderCutBytes)),
             "event reader cut failed");
    };

    if (is(F::GeneratorsTruncated)) {
        cut(generators);
    } else if (is(F::HandlersTruncated)) {
        cut(handlers);
    } else if (is(F::OrderTruncated)) {
        cut(order);
    } else if (is(F::GeneratorsTrailing)) {
        generators.U32(0);
    } else if (is(F::HandlersTrailing)) {
        handlers.U32(0);
    } else if (is(F::OrderTrailing)) {
        order.U32(0);
    }

    PlumeCompiledSections read;
    Need(static_cast<bool>(ReadPlumeCompiledSystem(base.View(), read)),
         "event reader base read failed");
    Array<uint8> emitterScripts(TestAllocator());
    Need(
        static_cast<bool>(emitterScripts.TryAppend(read.Get(PlumeCompiledSection::EmitterScripts))),
        "event reader copy failed");
    if (is(F::HandlerScriptRole)) {
        const usize role = EventReaderHandlerRoleOffset(emitterScripts.View());
        emitterScripts[role] = static_cast<uint8>(PlumeScriptRole::ParticleUpdate);
    }

    PlumeCompiledSectionView views[PlumeCompiledSectionCount];
    usize count = 0;
    for (uint32 kind = 1; kind <= PlumeCompiledSectionCount; ++kind) {
        const auto section = static_cast<PlumeCompiledSection>(kind);
        Span<const uint8> bytes = read.Get(section);
        if (section == PlumeCompiledSection::EmitterScripts) {
            bytes = emitterScripts.View();
        } else if (section == PlumeCompiledSection::EventGenerators) {
            bytes = is(F::MissingGenerators) ? Span<const uint8>() : generators.bytes.View();
        } else if (section == PlumeCompiledSection::EventHandlers) {
            bytes = is(F::MissingHandlers) ? Span<const uint8>() : handlers.bytes.View();
        } else if (section == PlumeCompiledSection::EmitterOrder) {
            bytes = is(F::MissingOrder) ? Span<const uint8>() : order.bytes.View();
        }

        views[count++] = PlumeCompiledSectionView{section, bytes};
    }

    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(
             WritePlumeCompiledSystem(Span<const PlumeCompiledSectionView>(views, count), bytes)),
         "event reader rewrite failed");
    return bytes;
}

bool EventReaderRejects(const Array<uint8>& base, EventReaderFault fault, StringView section,
                        StringView cause) noexcept {
    const Array<uint8> bytes = EventReaderBuild(base, fault);
    PlumeCompiledSystemData data;
    data.systemExecutionState = EventReaderUntouched;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    auto read = ReadPlumeCompiledSystemData(bytes.View(), data);
    String expected(TestAllocator());
    Need(expected.TryAppend("Section=") && expected.TryAppend(section) &&
             expected.TryAppend(";Cause=") && expected.TryAppend(cause) && expected.TryAppend(";"),
         "event reader text failed");
    return !read && read.Error() == ErrorCode::CorruptData &&
           data.systemExecutionState == EventReaderUntouched && data.emitters.IsEmpty() &&
           data.emitterOrder.IsEmpty() && logs.Count(LogLevel::Error, EventReaderCorrupt) == 1 &&
           logs.CountWith(LogLevel::Error, EventReaderCorrupt, expected.View()) == 1;
}

} // namespace

TEST(PlumeCompiler_CompiledEventFormatRoundTrip) {
    // 컴파일 결과를 쓰고 읽으면 생성기·처리기·처리기 스크립트·실행 순서가 같고, 두 번 쓴 byte가
    // 같다. 손으로 다시 만든 이벤트 구역(None)도 같은 byte다(손 byte가 형식과 맞는다는 확인).
    ScriptEnv env;
    EventReaderScene scene(env);
    const PlumeCompiledSystem compiled = scene.Compile();
    REQUIRE(compiled.succeeded);
    const Array<uint8> bytes = EventReaderWrite(compiled);
    CHECK(SystemSameBytes(bytes, EventReaderWrite(scene.Compile())));
    CHECK(SystemSameBytes(bytes, EventReaderBuild(bytes, EventReaderFault::None)));

    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    REQUIRE(data.emitters.Size() == EventReaderEmitters);
    const PlumeCompiledEmitterData& a = data.emitters[0];
    REQUIRE(a.eventGenerators.Size() == 1);
    CHECK(a.eventGenerators[0].name.View() == "Hit");
    CHECK(SystemLayoutIs(a.eventGenerators[0].layout, {"Value"}));
    CHECK(a.eventGenerators[0].spawnDataSet == EventReaderNone);
    CHECK(a.eventGenerators[0].updateDataSet == EventReaderFirstDataSet);
    CHECK(a.eventHandlers.IsEmpty());
    CHECK(a.eventHandlerScripts.IsEmpty());

    const PlumeCompiledEmitterData& b = data.emitters[1];
    CHECK(b.eventGenerators.IsEmpty());
    REQUIRE(b.eventHandlerScripts.Size() == EventReaderHandlerCount);
    REQUIRE(b.eventHandlers.Size() == EventReaderHandlerCount);
    for (usize index = 0; index < EventReaderHandlerCount; ++index) {
        const PlumeCompiledScriptData& script = b.eventHandlerScripts[index];
        const PlumeCompiledScript& expected = compiled.emitters[1].eventHandlerScripts[index];
        CHECK(script.role == PlumeScriptRole::ParticleEvent);
        // 바이트 코드 내용·uniform(이름·타입·slot)이 같다.
        CHECK(SystemSameBytes(script.bytecode, expected.vm.bytecode));
        CHECK(script.stats.bytecodeBytes == script.bytecode.Size());
        REQUIRE(script.uniforms.Size() == expected.uniforms.Size());
        for (usize uniform = 0; uniform < script.uniforms.Size(); ++uniform) {
            CHECK(script.uniforms[uniform].name.View() == expected.uniforms[uniform].name.View());
            CHECK(script.uniforms[uniform].firstSlot == expected.uniforms[uniform].firstSlot);
            CHECK(script.uniforms[uniform].slotCount == expected.uniforms[uniform].slotCount);
        }
    }

    const PlumeCompiledEventHandlerData& first = b.eventHandlers[0];
    CHECK(first.id == EventReaderId(EventReaderFirstLow));
    CHECK(first.mode == PlumeScriptExecutionMode::EveryParticle);
    CHECK(first.updateInitialValues);
    CHECK(!first.randomSpawnNumber);
    CHECK(first.sourceEmitter == EventReaderSourceSlot);
    CHECK(first.sourceGenerator == EventReaderFirstGenerator);
    const PlumeCompiledEventHandlerData& second = b.eventHandlers[1];
    CHECK(second.id == EventReaderId(EventReaderSecondLow));
    CHECK(second.mode == PlumeScriptExecutionMode::SpawnedParticles);
    CHECK(second.spawnNumber == EventReaderSpawnNumber);
    CHECK(second.maxEventsPerFrame == EventReaderMaxEvents);
    CHECK(second.minSpawnNumber == EventReaderMinSpawn);
    CHECK(second.randomSpawnNumber);
    CHECK(!second.updateInitialValues);
    CHECK(second.sourceEmitter == EventReaderSourceSlot);
    CHECK(second.sourceGenerator == EventReaderFirstGenerator);

    const PlumeCompiledEmitterData& c = data.emitters[2];
    CHECK(!c.enabled);
    CHECK(c.eventGenerators.IsEmpty() && c.eventHandlers.IsEmpty());
    REQUIRE(data.emitterOrder.Size() == EventReaderOrderCount);
    CHECK(data.emitterOrder[0] == EventReaderSourceSlot);
    CHECK(data.emitterOrder[1] == EventReaderReceiverSlot);

    // 비활성 원천(-1·-1) 처리기는 받는다.
    PlumeCompiledSystemData sourceNone;
    const Array<uint8> none = EventReaderBuild(bytes, EventReaderFault::SourceNone);
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(none.View(), sourceNone)));
    CHECK(sourceNone.emitters[1].eventHandlers[1].sourceEmitter == EventReaderNone);
    CHECK(sourceNone.emitters[1].eventHandlers[1].sourceGenerator == EventReaderNone);
}

TEST(PlumeCompiler_CompiledEventReaderRejects) {
    ScriptEnv env;
    EventReaderScene scene(env);
    const PlumeCompiledSystem compiled = scene.Compile();
    REQUIRE(compiled.succeeded);
    const Array<uint8> base = EventReaderWrite(compiled);
    using F = EventReaderFault;
    constexpr StringView Emitters = "the emitter count differs from EmitterScripts";
    constexpr StringView Names = "event generator names are empty, repeated or out of order";
    constexpr StringView DataSets = "event dataset numbers are out of range or not dense";
    constexpr StringView Order = "the emitter order is not a permutation of the enabled emitters";
    constexpr StringView Source = "an event handler source emitter is out of range or disabled";
    constexpr StringView Generator = "an event handler source generator is out of range";
    constexpr StringView Mode = "an event handler mode is unknown or SingleParticle";
    constexpr StringView Count = "the event handler count differs from the handler scripts";
    constexpr StringView Missing = "a required section is missing";

    CHECK(EventReaderRejects(base, F::GeneratorEmitterCount, "EventGenerators", Emitters));
    CHECK(EventReaderRejects(base, F::GeneratorEmptyName, "EventGenerators", Names));
    CHECK(EventReaderRejects(base, F::GeneratorOrder, "EventGenerators", Names));
    CHECK(EventReaderRejects(base, F::GeneratorTwice, "EventGenerators", Names));
    CHECK(EventReaderRejects(base, F::GeneratorEmptyLayout, "EventGenerators",
                             "an event generator layout is empty"));
    CHECK(EventReaderRejects(base, F::GeneratorBadLayout, "EventGenerators",
                             "the layout cannot be rebuilt (duplicate or invalid variable)"));
    CHECK(EventReaderRejects(base, F::GeneratorUnused, "EventGenerators",
                             "an event generator is used by no script"));
    CHECK(EventReaderRejects(base, F::GeneratorDataSetRange, "EventGenerators", DataSets));
    CHECK(EventReaderRejects(base, F::GeneratorDataSetGap, "EventGenerators", DataSets));
    CHECK(EventReaderRejects(base, F::GeneratorDataSetTwice, "EventGenerators", DataSets));
    CHECK(EventReaderRejects(base, F::GeneratorDataSetZero, "EventGenerators", DataSets));
    CHECK(EventReaderRejects(base, F::GeneratorDataSetNegative, "EventGenerators", DataSets));
    CHECK(EventReaderRejects(base, F::GeneratorSpawnRange, "EventGenerators", DataSets));
    CHECK(EventReaderRejects(base, F::GeneratorSpawnGap, "EventGenerators", DataSets));
    CHECK(EventReaderRejects(base, F::GeneratorSpawnTwice, "EventGenerators", DataSets));
    CHECK(EventReaderRejects(base, F::GeneratorDisabled, "EventGenerators",
                             "a disabled emitter has event generators"));
    CHECK(EventReaderRejects(base, F::HandlerEmitterCount, "EventHandlers", Emitters));
    CHECK(EventReaderRejects(base, F::HandlerCountMismatch, "EventHandlers", Count));
    CHECK(EventReaderRejects(base, F::HandlerOnDisabled, "EventHandlers",
                             "a disabled emitter has event handlers"));
    CHECK(EventReaderRejects(base, F::HandlerTwice, "EventHandlers",
                             "an event handler id appears twice"));
    CHECK(EventReaderRejects(base, F::HandlerSingleParticle, "EventHandlers", Mode));
    CHECK(EventReaderRejects(base, F::HandlerUnknownMode, "EventHandlers", Mode));
    for (const F negative : {F::HandlerNegative, F::HandlerNegativeMax, F::HandlerNegativeMin}) {
        CHECK(EventReaderRejects(base, negative, "EventHandlers",
                                 "an event handler count is negative"));
    }
    CHECK(EventReaderRejects(base, F::HandlerFlags, "EventHandlers",
                             "event handler flags have unknown bits"));
    CHECK(EventReaderRejects(base, F::HandlerSourceRange, "EventHandlers", Source));
    CHECK(EventReaderRejects(base, F::HandlerSourceDisabled, "EventHandlers", Source));
    CHECK(EventReaderRejects(base, F::HandlerSourceNegative, "EventHandlers", Source));
    CHECK(EventReaderRejects(base, F::HandlerNoneWithGenerator, "EventHandlers",
                             "a disabled event source has a generator"));
    CHECK(EventReaderRejects(base, F::HandlerGeneratorRange, "EventHandlers", Generator));
    CHECK(EventReaderRejects(base, F::HandlerGeneratorMissing, "EventHandlers", Generator));
    CHECK(EventReaderRejects(base, F::HandlerGeneratorNegative, "EventHandlers", Generator));
    CHECK(EventReaderRejects(base, F::OrderCount, "EmitterOrder", Order));
    CHECK(EventReaderRejects(base, F::OrderDisabled, "EmitterOrder", Order));
    CHECK(EventReaderRejects(base, F::OrderTwice, "EmitterOrder", Order));
    CHECK(EventReaderRejects(base, F::OrderRange, "EmitterOrder", Order));
    CHECK(EventReaderRejects(base, F::OrderNegative, "EmitterOrder", Order));
    CHECK(EventReaderRejects(base, F::MissingGenerators, "EventGenerators", Missing));
    CHECK(EventReaderRejects(base, F::MissingHandlers, "EventHandlers", Missing));
    CHECK(EventReaderRejects(base, F::MissingOrder, "EmitterOrder", Missing));
    CHECK(EventReaderRejects(base, F::HandlerScriptRole, "EmitterScripts",
                             "script roles are out of order"));
    constexpr StringView Past = "a value runs past the section";
    constexpr StringView LeftOver = "the section has bytes left over";
    CHECK(EventReaderRejects(base, F::GeneratorsTruncated, "EventGenerators", Past));
    CHECK(EventReaderRejects(base, F::HandlersTruncated, "EventHandlers", Past));
    CHECK(EventReaderRejects(base, F::OrderTruncated, "EmitterOrder", Past));
    CHECK(EventReaderRejects(base, F::GeneratorsTrailing, "EventGenerators", LeftOver));
    CHECK(EventReaderRejects(base, F::HandlersTrailing, "EventHandlers", LeftOver));
    CHECK(EventReaderRejects(base, F::OrderTrailing, "EmitterOrder", LeftOver));
}

} // namespace rocks::plume_compiler_test::event_reader_test
