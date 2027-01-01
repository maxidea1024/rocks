#pragma once

#include <PlumeTestFixtures/PlumeScriptStageTestEnv.h>

#include <Base/InitializerList.h>
#include <Plume/PlumeEngineTypes.h>
#include <PlumeCompiler/PlumeCollectionResolver.h>
#include <PlumeCompiler/PlumeSystemCompiler.h>

// PU4e2 시스템 합성 시험 도움 함수다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.12-Pu4eTests.ko.md): 이미터 그래프(출력 노드 넷 — 이미터 생성이 Emitter.ExecutionState를
// 씀), 시스템 그래프(System.ExecutionState를 쓰고 이미터 A의 EmitterRef 사슬), layout 이름 비교,
// 메시지 수. 실행 상태 쓰기는 결합 Warning(SystemStateNotWritten·EmitterStateNotWritten)이 나지
// 않게 한다(PU4e2c).
namespace rocks::plume_compiler_test {

inline constexpr usize SystemRows = 3;
inline constexpr float SystemSpawnAge = 1.5f;
inline constexpr float SystemUpdateMass = 2.0f;
inline constexpr float SystemEmitterRate = 4.0f;
inline constexpr int32 SystemSpawnedBefore = 10;
inline constexpr StringView SystemEmitterA = "A";
inline constexpr StringView SystemEmitterB = "B";
// SystemDoc이 EmitterRef를 둘 수 있는 이미터 slot 수다.
inline constexpr usize SystemDocMaxEmitters = 4;

// 이미터 그래프다: map 입력과 이미터 생성·갱신·입자 생성·갱신 출력 노드 넷.
struct SystemEmitterDoc {
    explicit SystemEmitterDoc(ScriptEnv& environment) noexcept : doc(environment) {
        map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        emitterSpawn = doc.Output(PlumeScriptRole::EmitterSpawn);
        emitterUpdate = doc.Output(PlumeScriptRole::EmitterUpdate);
        particleSpawn = doc.Output(PlumeScriptRole::ParticleSpawn);
        particleUpdate = doc.Output(PlumeScriptRole::ParticleUpdate);
    }

    // output 사슬의 첫 맵이다: 이미터 생성이고 writeState면 map → set{Emitter.ExecutionState}의
    // 출력, 아니면 map 출력이다.
    void Front(Guid output, Guid& node, StringView& pin) noexcept {
        node = map;
        pin = "Output";
        if (output != emitterSpawn || !writeState) {
            return;
        }

        const Guid state = doc.MapSet({{"Emitter.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "Emitter.ExecutionState", IntBytes({0}));
        doc.Connect(map, "Output", state, "Source");
        node = state;
        pin = "Dest";
    }

    // map → output이다(쓰기 없음 — 이미터 생성은 실행 상태 쓰기).
    void Pass(Guid output) noexcept {
        Guid node;
        StringView pin;
        Front(output, node, pin);
        doc.Connect(node, pin, output, "Source");
    }

    // map → set{name} → output이다(값은 set 핀 저장 값). set 노드 id다.
    Guid WriteFloat(Guid output, StringView name, float value) noexcept {
        Guid node;
        StringView pin;
        Front(output, node, pin);
        const Guid set = doc.MapSet({{name, "float"}});
        doc.SetValue(set, name, FloatBytes({value}));
        doc.Connect(node, pin, set, "Source");
        doc.Connect(set, "Dest", output, "Source");
        return set;
    }

    // map → set{name} → WriteEvent{eventName, payload "Value" float = payload} → output이다
    // (PU5g2 — 조건 핀은 기본값 없음 = 참). WriteEvent 노드 id다.
    Guid WriteEventChain(Guid output, StringView name, float value, StringView eventName,
                         float payload) noexcept {
        Guid node;
        StringView pin;
        Front(output, node, pin);
        const Guid set = doc.MapSet({{name, "float"}});
        doc.SetValue(set, name, FloatBytes({value}));
        const Guid write = doc.Event(PlumeNodeKind::WriteEvent, eventName, {{"Value", "float"}});
        doc.SetValue(write, "Value", FloatBytes({payload}));
        doc.Connect(node, pin, set, "Source");
        doc.Connect(set, "Dest", write, "Source");
        doc.Connect(write, "Dest", output, "Source");
        return write;
    }

    // 정규 순서로 두고 slot 원소를 만든다(문서는 원소보다 오래 산다).
    PlumeSystemCompileEmitter Entry(uint64 index, StringView name) noexcept {
        doc.Canonicalize();
        PlumeSystemCompileEmitter emitter;
        emitter.id = StageEmitterId(index);
        emitter.name = name;
        emitter.document = &doc.document;
        emitter.emitterSpawnOutput = emitterSpawn;
        emitter.emitterUpdateOutput = emitterUpdate;
        emitter.particleSpawnOutput = particleSpawn;
        emitter.particleUpdateOutput = particleUpdate;
        return emitter;
    }

    ScriptDoc doc;
    Guid map;
    Guid emitterSpawn;
    Guid emitterUpdate;
    Guid particleSpawn;
    Guid particleUpdate;
    // 이미터 생성이 Emitter.ExecutionState를 쓰는가(Pass·WriteFloat 앞에 정한다).
    bool writeState = true;
};

// 시스템 그래프다: 생성·갱신 사슬이 이미터 A의 EmitterRef를 지난다.
struct SystemDoc {
    // writeState면 시스템 생성이 EmitterRef 앞에서 System.ExecutionState를 쓴다. probeRead가 있으면
    // 시스템 생성이 그 이름(float)을 읽어 System.Probe에 쓴다(시스템 틀 읽기). spawnZeros의 속성은
    // 시스템 생성이 EmitterRef 앞에서 0(성분 하나 — float 0·int 0·bool 거짓)으로 써 인스턴스
    // 속성으로 만든다(System State 대신 시험이 프레임마다 값을 고치는 System. 값 — 06.12.24절).
    // openUpdate면 시스템 갱신의 입력 맵(updateMap)과 출력만 만들고 잇지 않는다: 시험이
    // updateMap에서 사슬(모듈 호출·덮기·probe)을 만든 뒤 CloseUpdate로 EmitterRef → 출력을 잇는다
    // (시스템 갱신 모듈 — 06.12.25절). emitterCount는 EmitterRef를 둘 이미터 slot 수다(slot 0부터
    // 차례로 — 이미터가 여럿인 요청은 모든 slot이 EmitterRef를 가져야 한다, EmitterRefMissing).
    explicit SystemDoc(ScriptEnv& environment, bool writeState = true,
                       StringView probeRead = StringView(),
                       std::initializer_list<ScriptPin> spawnZeros = {}, bool openUpdate = false,
                       usize emitterCount = 1) noexcept
        : doc(environment), refCount(emitterCount) {
        Need(emitterCount >= 1 && emitterCount <= SystemDocMaxEmitters,
             "SystemDoc emitter count is out of range");
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        Guid front = map;
        StringView frontPin = "Output";
        if (writeState) {
            const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
            doc.SetValue(state, "System.ExecutionState", IntBytes({0}));
            doc.Connect(map, "Output", state, "Source");
            front = state;
            frontPin = "Dest";
        }

        if (!probeRead.IsEmpty()) {
            const Guid get = doc.MapGet({{probeRead, "float"}});
            const Guid set = doc.MapSet({{"System.Probe", "float"}});
            doc.Connect(map, "Output", get, "Source");
            doc.Connect(front, frontPin, set, "Source");
            doc.Connect(get, probeRead, set, "System.Probe");
            front = set;
            frontPin = "Dest";
        }

        for (const ScriptPin& zero : spawnZeros) {
            const Guid set = doc.MapSet({zero});
            doc.SetValue(set, zero.name, IntBytes({0}));
            doc.Connect(front, frontPin, set, "Source");
            front = set;
            frontPin = "Dest";
        }

        for (usize slot = 0; slot < refCount; ++slot) {
            spawnRefs[slot] =
                StageEmitterRef(doc, StageEmitterId(slot), PlumeScriptRole::EmitterSpawn);
        }

        spawnEmitterRef = spawnRefs[0];
        StageChainSpan(doc, front, frontPin, Span<const Guid>(spawnRefs, refCount), spawn);
        for (usize slot = 0; slot < refCount; ++slot) {
            updateRefs[slot] =
                StageEmitterRef(doc, StageEmitterId(slot), PlumeScriptRole::EmitterUpdate);
        }

        updateEmitterRef = updateRefs[0];
        updateMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        update = doc.Output(PlumeScriptRole::SystemUpdate);
        if (!openUpdate) {
            CloseUpdate(updateMap, "Output");
            updateMap = Guid();
        }
    }

    // openUpdate 문서의 시스템 갱신 사슬을 닫는다: node의 맵 출력(pin) → EmitterRef들 → 출력.
    void CloseUpdate(Guid node, StringView pin) noexcept {
        StageChainSpan(doc, node, pin, Span<const Guid>(updateRefs, refCount), update);
    }

    // 이 문서와 필드로 만든 요청이다(문서를 정규 순서로 둔다 — 키 시험도 같은 요청을 쓴다).
    PlumeSystemCompileRequest Request(ScriptEnv& env,
                                      Span<const PlumeSystemCompileEmitter> emitters) noexcept {
        doc.Canonicalize();
        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        request.trimAttributes = trim;
        request.ignoreParticleReadsForTrim = ignoreParticleReads;
        request.compressAttributes = compress;
        request.optimize = optimize;
        request.scripts = scripts;
        request.rapidIteration = rapidIteration;
        request.rapidIterationValues = rapidIterationValues;
        request.userParameters = userParameters;
        request.staticValues = staticValues;
        request.collections = collections;
        return request;
    }

    PlumeCompiledSystem Compile(ScriptEnv& env,
                                Span<const PlumeSystemCompileEmitter> emitters) noexcept {
        auto compiled = CompilePlumeSystem(Request(env, emitters));
        Need(static_cast<bool>(compiled), "CompilePlumeSystem failed");
        return Move(compiled.Value());
    }

    ScriptDoc doc;
    Guid spawn;
    Guid update;
    // 이미터 A의 EmitterRef 노드다(시스템 생성·갱신 — 메시지 callPath의 바깥 원소).
    Guid spawnEmitterRef;
    Guid updateEmitterRef;
    // slot마다 EmitterRef 노드다(앞 refCount개).
    usize refCount = 1;
    Guid spawnRefs[SystemDocMaxEmitters];
    Guid updateRefs[SystemDocMaxEmitters];
    // openUpdate 문서의 시스템 갱신 입력 맵 노드다(아니면 빈 id).
    Guid updateMap;
    // 요청 trimAttributes다(PU4e2b).
    bool trim = false;
    // 요청 ignoreParticleReadsForTrim이다(PU8f4 — 09.15.6절).
    bool ignoreParticleReads = false;
    // 요청 compressAttributes다(PU4e2b2).
    bool compress = false;
    // 요청 optimize다.
    bool optimize = true;
    // 요청 scripts·rapidIteration·rapidIterationValues·userParameters다(PU4e2c).
    const PlumeScriptResolver* scripts = nullptr;
    bool rapidIteration = true;
    Span<const PlumeCompileConstant> rapidIterationValues;
    Span<const PlumeUserParameterDecl> userParameters;
    // 요청 staticValues다(PU4e4 키 시험).
    Span<const PlumeStaticValue> staticValues;
    // 요청 collections다(PU11a1 — 12.11.12절).
    const PlumeCollectionResolver* collections = nullptr;
};

// layout 변수 이름이 names와 같은 순서로 같은가.
inline bool SystemLayoutIs(const PlumeDataSetLayout& layout,
                           std::initializer_list<StringView> names) noexcept {
    if (layout.VariableCount() != static_cast<int32>(names.size())) {
        return false;
    }

    int32 index = 0;
    for (const StringView name : names) {
        if (layout.Variable(index++).name != name) {
            return false;
        }
    }

    return true;
}

// 메시지 code의 수다.
inline usize SystemCount(const PlumeCompiledSystem& compiled,
                         PlumeCompileMessageCode code) noexcept {
    usize count = 0;
    for (const PlumeCompileMessage& message : compiled.messages) {
        count += message.code == code ? 1 : 0;
    }

    return count;
}

// 메시지가 code·subject 하나뿐인가.
inline bool SystemOnly(const PlumeCompiledSystem& compiled, PlumeCompileMessageCode code,
                       StringView subject) noexcept {
    const bool only = compiled.messages.Size() == 1 && compiled.messages[0].code == code &&
                      compiled.messages[0].subject.View() == subject;
    if (!only) {
        PrintCompileMessages(compiled.messages);
    }

    return only;
}

// A 이미터 그래프의 기본 사슬이다: 이미터 생성이 Emitter.Rate를 쓰고, 입자 생성이 Age, 입자
// 갱신이 Mass를 쓴다.
inline void SystemDefaultChains(SystemEmitterDoc& emitter) noexcept {
    emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitter.Pass(emitter.emitterUpdate);
    emitter.WriteFloat(emitter.particleSpawn, "Particles.Age", SystemSpawnAge);
    emitter.WriteFloat(emitter.particleUpdate, "Particles.Mass", SystemUpdateMass);
}

// SystemDefaultChains와 같되 입자 갱신이 Mass를 쓴 뒤 이벤트 eventName(payload "Value" float =
// payload)을 쓴다(PU5g2). WriteEvent 노드 id다.
inline Guid SystemEventChains(SystemEmitterDoc& emitter, StringView eventName,
                              float payload) noexcept {
    emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitter.Pass(emitter.emitterUpdate);
    emitter.WriteFloat(emitter.particleSpawn, "Particles.Age", SystemSpawnAge);
    return emitter.WriteEventChain(emitter.particleUpdate, "Particles.Mass", SystemUpdateMass,
                                   eventName, payload);
}

} // namespace rocks::plume_compiler_test
