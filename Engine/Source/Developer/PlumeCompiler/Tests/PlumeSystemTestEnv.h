#pragma once

#include "PlumeScriptStageTestEnv.h"

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeSystemCompiler.h>

// PU4e2 시스템 합성 시험 도움 함수다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.12-Pu4eTests.ko.md): 이미터 그래프(출력 노드 넷), 시스템 그래프(이미터 A의 EmitterRef
// 사슬), layout 이름 비교, 메시지 수.
namespace rocks::plume_compiler_test {

inline constexpr usize SystemRows = 3;
inline constexpr float SystemSpawnAge = 1.5f;
inline constexpr float SystemUpdateMass = 2.0f;
inline constexpr float SystemEmitterRate = 4.0f;
inline constexpr int32 SystemSpawnedBefore = 10;
inline constexpr StringView SystemEmitterA = "A";
inline constexpr StringView SystemEmitterB = "B";

// 이미터 그래프다: map 입력과 이미터 생성·갱신·입자 생성·갱신 출력 노드 넷.
struct SystemEmitterDoc {
    explicit SystemEmitterDoc(ScriptEnv& environment) noexcept : doc(environment) {
        map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        emitterSpawn = doc.Output(PlumeScriptRole::EmitterSpawn);
        emitterUpdate = doc.Output(PlumeScriptRole::EmitterUpdate);
        particleSpawn = doc.Output(PlumeScriptRole::ParticleSpawn);
        particleUpdate = doc.Output(PlumeScriptRole::ParticleUpdate);
    }

    // map → output이다(쓰기 없음).
    void Pass(Guid output) noexcept {
        doc.Connect(map, "Output", output, "Source");
    }

    // map → set{name} → output이다(값은 set 핀 저장 값). set 노드 id다.
    Guid WriteFloat(Guid output, StringView name, float value) noexcept {
        const Guid set = doc.MapSet({{name, "float"}});
        doc.SetValue(set, name, FloatBytes({value}));
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
        return set;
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
};

// 시스템 그래프다: 생성·갱신 사슬이 이미터 A의 EmitterRef를 지난다.
struct SystemDoc {
    explicit SystemDoc(ScriptEnv& environment) noexcept : doc(environment) {
        spawn =
            StageSystem(doc, PlumeScriptRole::SystemSpawn,
                        {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn)});
        update =
            StageSystem(doc, PlumeScriptRole::SystemUpdate,
                        {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate)});
    }

    PlumeCompiledSystem Compile(ScriptEnv& env,
                                Span<const PlumeSystemCompileEmitter> emitters) noexcept {
        doc.Canonicalize();
        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        request.trimAttributes = trim;
        request.compressAttributes = compress;
        auto compiled = CompilePlumeSystem(request);
        Need(static_cast<bool>(compiled), "CompilePlumeSystem failed");
        return Move(compiled.Value());
    }

    ScriptDoc doc;
    Guid spawn;
    Guid update;
    // 요청 trimAttributes다(PU4e2b).
    bool trim = false;
    // 요청 compressAttributes다(PU4e2b2).
    bool compress = false;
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
    return compiled.messages.Size() == 1 && compiled.messages[0].code == code &&
           compiled.messages[0].subject.View() == subject;
}

// A 이미터 그래프의 기본 사슬이다: 이미터 생성이 Emitter.Rate를 쓰고, 입자 생성이 Age, 입자
// 갱신이 Mass를 쓴다.
inline void SystemDefaultChains(SystemEmitterDoc& emitter) noexcept {
    emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitter.Pass(emitter.emitterUpdate);
    emitter.WriteFloat(emitter.particleSpawn, "Particles.Age", SystemSpawnAge);
    emitter.WriteFloat(emitter.particleUpdate, "Particles.Mass", SystemUpdateMass);
}
} // namespace rocks::plume_compiler_test
