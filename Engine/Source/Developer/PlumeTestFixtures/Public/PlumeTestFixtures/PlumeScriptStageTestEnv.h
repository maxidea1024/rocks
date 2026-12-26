#pragma once

#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeStageEmitter.h>
#include <PlumeSchema/PlumeEmitterRefNodeProperties.generated.h>

// PU4e1 시스템·이미터 단계 시험 도움 함수다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.12-Pu4eTests.ko.md). 이미터 그래프(이미터 생성·갱신 출력 노드), Plume.EmitterRef 노드,
// 시스템 단계 사슬(map → EmitterRef… → 출력) 조립과 결과 이름 찾기.
namespace rocks::plume_compiler_test {

inline constexpr uint64 StageEmitterIdHigh = 0x504c554d45435345ull;
inline constexpr usize StageRows = 3;

// 시험 이미터 id다.
inline Guid StageEmitterId(uint64 index) noexcept {
    return Guid{StageEmitterIdHigh, index};
}

// 이미터 그래프다: map 입력과 이미터 생성·갱신 출력 노드(사슬은 시험이 잇는다).
struct StageEmitterDoc {
    explicit StageEmitterDoc(ScriptEnv& environment) noexcept : doc(environment) {
        map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        spawn = doc.Output(PlumeScriptRole::EmitterSpawn);
        update = doc.Output(PlumeScriptRole::EmitterUpdate);
    }

    // 정규 순서로 두고 slot 원소를 만든다(문서는 원소보다 오래 산다).
    PlumeStageEmitter Entry(uint64 index, StringView name) noexcept {
        doc.Canonicalize();
        PlumeStageEmitter emitter;
        emitter.id = StageEmitterId(index);
        emitter.name = name;
        emitter.document = &doc.document;
        emitter.spawnOutput = spawn;
        emitter.updateOutput = update;
        return emitter;
    }

    // map → set{name} → 단계 출력(값은 set 핀 저장 값 value)이다.
    void WriteFloat(Guid output, StringView name, float value) noexcept {
        const Guid set = doc.MapSet({{name, "float"}});
        doc.SetValue(set, name, FloatBytes({value}));
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
    }

    ScriptDoc doc;
    Guid map;
    Guid spawn;
    Guid update;
};

// Plume.EmitterRef 노드다.
inline Guid StageEmitterRef(ScriptDoc& doc, Guid emitter, PlumeScriptRole role) noexcept {
    PlumeEmitterRefNodeProperties properties;
    properties.emitterId = emitter;
    properties.role = role;
    return doc.Add(PlumeNodeKind::EmitterRef, properties);
}

// front의 맵 출력(frontPin) → refs 차례 → output 사슬을 잇는다(refs 수가 실행 때 정해지는 판).
inline void StageChainSpan(ScriptDoc& doc, Guid front, StringView frontPin, Span<const Guid> refs,
                           Guid output) noexcept {
    Guid from = front;
    StringView fromPin = frontPin;
    for (const Guid ref : refs) {
        doc.Connect(from, fromPin, ref, "InputMap");
        from = ref;
        fromPin = "OutputMap";
    }

    doc.Connect(from, fromPin, output, "Source");
}

// front의 맵 출력(frontPin) → refs 차례 → output 사슬을 잇는다.
inline void StageChain(ScriptDoc& doc, Guid front, StringView frontPin,
                       std::initializer_list<Guid> refs, Guid output) noexcept {
    StageChainSpan(doc, front, frontPin, Span<const Guid>(refs.begin(), refs.size()), output);
}

// map → refs → 시스템 단계 출력이다. 출력 노드 id다.
inline Guid StageSystem(ScriptDoc& doc, PlumeScriptRole role,
                        std::initializer_list<Guid> refs) noexcept {
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(role);
    StageChain(doc, map, "Output", refs, output);
    return output;
}

inline const PlumeCompiledUniform* StageUniform(const PlumeCompiledScript& compiled,
                                                StringView name) noexcept {
    for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
        if (uniform.name.View() == name) {
            return &uniform;
        }
    }

    return nullptr;
}

inline bool StageWritten(ScriptEnv& env, const PlumeCompiledScript& compiled,
                         StringView name) noexcept {
    const Name written = env.Intern(name);
    for (const Name& attribute : compiled.attributesWritten) {
        if (attribute == written) {
            return true;
        }
    }

    return false;
}

// 메시지 code의 첫 메시지다(없으면 nullptr).
inline const PlumeCompileMessage* StageMessage(const PlumeCompiledScript& compiled,
                                               PlumeCompileMessageCode code) noexcept {
    for (const PlumeCompileMessage& message : compiled.messages) {
        if (message.code == code) {
            return &message;
        }
    }

    return nullptr;
}

} // namespace rocks::plume_compiler_test
