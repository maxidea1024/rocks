#pragma once

#include "../Private/DebugDrawPortInstanceData.h"
#include "../Private/DebugDrawPortNames.h"
#include "../Private/DebugDrawPortRuntime.h"
#include "EnginePlumeDebugDrawVm.h"
#include "PlumeDebugDrawGoldens.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeCompileTagLookup.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>
#include <Platform/Fatal.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/Test.h>

#include <string.h>

// DebugDrawPort 실행 객체 하나와 인스턴스 데이터 블록이다(Docs/Design/Plume/09-DataPorts/
// 09.19-Pu8g2DebugDrawPort.ko.md 9.19.11절). 묶음처럼 0으로 채운 16 byte 정렬 블록에
// InitInstance하고, 시험이 tick·결합·VM 함수를 직접 부른다. instance는 경고 글·World 찾기·User
// 저장소·변환에, compiled는 지속 도형 태그에 쓴다. instance는 포트 계약처럼 null이 아니다(null이면
// Fatal — 경고 경로가 시스템 이름을 읽는다).
namespace rocks::engine_plume_debug_draw_test {

inline constexpr float DebugDrawHarnessDelta = 1.0f / 60.0f;
// golden 좌표 허용 차이다: 경우의 가장 큰 좌표 크기의 4 ulp(sin·cos 구현 차이 — 9.19.11절).
inline constexpr uint32 DebugDrawGoldenUlps = 4;

inline uint32 FloatBits(float value) noexcept {
    uint32 bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

inline float BitsFloat(uint32 bits) noexcept {
    float value = 0.0f;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

// 양의 유한 값 하나의 ulp다(0이면 0).
inline float UlpOf(float magnitude) noexcept {
    if (!(magnitude > 0.0f)) {
        return 0.0f;
    }

    return BitsFloat(FloatBits(magnitude) + 1) - magnitude;
}

// golden 선 범위(first부터 stored개)가 actual 앞부분과 같은가. 수는 lineCount와 같아야 한다.
inline bool LinesMatchGolden(Span<const DebugDrawPortLine> actual, uint32 first, uint32 lineCount,
                             uint32 stored) noexcept {
    using namespace plume_debug_draw_goldens;
    if (actual.Size() != lineCount || stored > lineCount) {
        return false;
    }

    float scale = 0.0f;
    for (uint32 line = 0; line < stored; ++line) {
        for (uint32 component = 0; component + 1 < LineComponents; ++component) {
            scale = math::Max(scale, math::Abs(BitsFloat(Lines[first + line][component])));
        }
    }

    const float tolerance = UlpOf(scale) * static_cast<float>(DebugDrawGoldenUlps);
    for (uint32 line = 0; line < stored; ++line) {
        const uint32* expected = Lines[first + line];
        const DebugDrawPortLine& got = actual[line];
        const float values[] = {got.start.x, got.start.y, got.start.z,
                                got.end.x,   got.end.y,   got.end.z};
        for (uint32 component = 0; component + 1 < LineComponents; ++component) {
            if (!(math::Abs(values[component] - BitsFloat(expected[component])) <= tolerance)) {
                return false;
            }
        }

        if (got.color != expected[LineComponents - 1]) {
            return false;
        }
    }

    return true;
}

// 이름이 name인 golden 즉시 경우다(없으면 Fatal).
inline const plume_debug_draw_goldens::ImmediateCase& ImmediateCaseNamed(StringView name) noexcept {
    for (const plume_debug_draw_goldens::ImmediateCase& golden :
         plume_debug_draw_goldens::ImmediateCases) {
        if (golden.name == name) {
            return golden;
        }
    }

    platform::Fatal("DebugDraw immediate golden case is missing");
}

// 이름이 name인 golden 지속 경우다(없으면 Fatal).
inline const plume_debug_draw_goldens::PersistentCase&
PersistentCaseNamed(StringView name) noexcept {
    for (const plume_debug_draw_goldens::PersistentCase& golden :
         plume_debug_draw_goldens::PersistentCases) {
        if (golden.name == name) {
            return golden;
        }
    }

    platform::Fatal("DebugDraw persistent golden case is missing");
}

struct DebugDrawHarness {
    DebugDrawHarness(const DebugDrawPortRuntime& portRuntime,
                     const PlumeSystemInstance* systemInstance,
                     const PlumeCompiledSystemData* compiledData = nullptr) noexcept
        : runtime(portRuntime) {
        if (systemInstance == nullptr) {
            platform::Fatal("DebugDraw harness needs a system instance");
        }

        context.instance = systemInstance;
        context.compiled = compiledData;
        memset(storage, 0, sizeof(storage));
        initialized = static_cast<bool>(runtime.InitInstance(storage, context));
    }

    ~DebugDrawHarness() {
        if (initialized) {
            runtime.DestroyInstance(storage, context);
        }
    }

    DebugDrawHarness(const DebugDrawHarness&) = delete;
    DebugDrawHarness& operator=(const DebugDrawHarness&) = delete;

    DebugDrawPortInstanceData& State() noexcept {
        return *reinterpret_cast<DebugDrawPortInstanceData*>(storage);
    }

    Span<const DebugDrawPortLine> Lines() noexcept {
        return State().lines.View();
    }

    // 앞 tick이다(늘 거짓 — 재초기화 요청 없음).
    bool Tick() noexcept {
        return runtime.TickInstance(storage, context, DebugDrawHarnessDelta);
    }

    // 뒤 tick이다(지속 도형 → 넘기기, 늘 거짓).
    bool PostTick() noexcept {
        return runtime.TickInstancePostSimulate(storage, context, DebugDrawHarnessDelta);
    }

    Result<PlumeVmBoundExternal>
    TryBind(StringView function, uint32 inputs,
            Span<const PlumeCompiledSpecifierData> specifiers = {},
            uint32 version = debug_draw_port::FunctionVersion) noexcept {
        PlumePortBindInfo info;
        info.function = function;
        info.functionVersion = version;
        info.specifiers = specifiers;
        info.inputCount = inputs;
        info.outputCount = 0;
        return runtime.Bind(info, storage);
    }

    // 지속 함수를 key로 결합한다(Identifier·CompilerTagKey 두 specifier).
    Result<PlumeVmBoundExternal> BindPersistent(StringView function, uint32 inputs,
                                                StringView key) noexcept {
        PlumeCompiledSpecifierData specifiers[2] = {
            PlumeCompiledSpecifierData(DebugDrawVmAllocator()),
            PlumeCompiledSpecifierData(DebugDrawVmAllocator())};
        plume_hand_test::Need(specifiers[0].key.TryAppend(debug_draw_port::IdentifierSpecifier) &&
                                  specifiers[0].value.TryAppend("Draw") &&
                                  specifiers[1].key.TryAppend(PlumeCompilerTagKeySpecifier) &&
                                  specifiers[1].value.TryAppend(key),
                              "debug draw specifiers were not made");
        return TryBind(function, inputs, Span<const PlumeCompiledSpecifierData>(specifiers, 2));
    }

    // 즉시 함수를 rows 행으로 부른다(rowBits는 행마다 inputCount 성분).
    bool Run(StringView function, uint32 inputCount, uint32 floatMask, Span<const uint32> rowBits,
             int32 rows = 1) noexcept {
        auto bound = TryBind(function, inputCount);
        if (!bound) {
            return false;
        }

        DebugDrawVmCall call;
        call.function = function;
        call.inputCount = inputCount;
        call.floatMask = floatMask;
        call.rowBits = rowBits;
        call.rows = rows;
        return RunDebugDrawVm(bound.Value(), call);
    }

    // golden 즉시 경우 하나를 한 행으로 부른다.
    bool RunCase(const plume_debug_draw_goldens::ImmediateCase& golden) noexcept {
        return Run(golden.function, golden.inputCount, golden.floatMask,
                   Span<const uint32>(golden.inputs, golden.inputCount));
    }

    const DebugDrawPortRuntime& runtime;
    PlumePortInstanceContext context;
    alignas(16) uint8 storage[sizeof(DebugDrawPortInstanceData)];
    bool initialized = false;
};

} // namespace rocks::engine_plume_debug_draw_test
