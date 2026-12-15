#pragma once

#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>

// 시스템 결합·결과 형식 시험이 같이 쓰는 그래프
// 도움이다(Docs/Design/Plume/06-ScriptGraphAndCompile/ 06.12.11-Composition.ko.md PU4e2c·PU4e3):
// 이름 읽기 → 쓰기 사슬, Module.Accel 모듈, byte 비교.
namespace rocks::plume_compiler_test {

// Module.Accel float 기본값이다.
inline constexpr float SystemAccelDefault = 2.0f;

// 읽기 하나 → 쓰기 하나다.
struct SystemRead {
    StringView read;
    StringView type;
    StringView write;
};

// output 사슬 앞(이미터 생성이면 실행 상태 쓰기) → set{write ← get(read)} → output이다.
inline void SystemReads(SystemEmitterDoc& emitter, Guid output,
                        std::initializer_list<SystemRead> reads) noexcept {
    ScriptDoc& doc = emitter.doc;
    Guid node;
    StringView pin;
    emitter.Front(output, node, pin);
    Guid previous = node;
    StringView previousPin = pin;
    for (const SystemRead& entry : reads) {
        const Guid get = doc.MapGet({{entry.read, entry.type}});
        const Guid set = doc.MapSet({{entry.write, entry.type}});
        doc.Connect(emitter.map, "Output", get, "Source");
        doc.Connect(previous, previousPin, set, "Source");
        doc.Connect(get, entry.read, set, entry.write);
        previous = set;
        previousPin = "Dest";
    }

    doc.Connect(previous, previousPin, output, "Source");
}

inline bool SystemSameBytes(const Array<uint8>& bytes, const Array<uint8>& expected) noexcept {
    if (bytes.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < bytes.Size(); ++index) {
        if (bytes[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

// Module.Accel(타입 type, float면 기본값 SystemAccelDefault)을 Particles.<write>에 쓰는 모듈이다.
inline void SystemAccelModule(ScriptDoc& callee, StringView type, StringView write) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid get = callee.MapGet({{"Module.Accel", type}});
    const Guid set = callee.MapSet({{write, type}});
    if (type == "float") {
        callee.SetValue(get, "Module.Accel Default", FloatBytes({SystemAccelDefault}));
    }

    callee.Connect(shell.map, "Output", get, "Source");
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(get, "Module.Accel", set, write);
    callee.Connect(set, "Dest", shell.output, "Source");
}

} // namespace rocks::plume_compiler_test
