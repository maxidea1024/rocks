#pragma once

#include "../Private/CameraPortInstanceData.h"
#include "../Private/CameraPortNames.h"
#include <EnginePlume/CameraPortRuntime.h>
#include "EnginePlumeCameraVm.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Plume/PlumeParticleId.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <TestSupport/Test.h>

#include <string.h>

// CameraPort 실행 객체 하나와 인스턴스 데이터 블록이다(Docs/Design/Plume/09-DataPorts/
// 09.18-Pu8g1CameraPort.ko.md 9.18.10절). 묶음처럼 0으로 채운 16 byte 정렬 블록에 InitInstance하고,
// 시험이 tick과 결합된 함수를 직접 부른다. instance는 경고 글과 카메라 찾기(FromInstance)에 쓴다.
namespace rocks::engine_plume_camera_test {

inline constexpr float CameraHarnessDelta = 1.0f / 60.0f;
inline constexpr uint32 CameraPropertyCount = camera_port::CameraPropertiesOutputs;
// GetCameraProperties 출력 차례(위치·Forward·Up·Right xyz, Viewport xy, Near)다.
inline constexpr uint32 PropertyPosition = 0;
inline constexpr uint32 PropertyForward = 3;
inline constexpr uint32 PropertyUp = 6;
inline constexpr uint32 PropertyRight = 9;
inline constexpr uint32 PropertyViewport = 12;
inline constexpr uint32 PropertyNear = 14;
// 거리·질의 시험의 행 수 상한이다.
inline constexpr int32 CameraHarnessMaxRows = 8;

struct CameraHarness {
    CameraHarness(const CameraPortRuntime& portRuntime,
                  const PlumeSystemInstance* systemInstance) noexcept
        : runtime(portRuntime) {
        context.instance = systemInstance;
        memset(storage, 0, sizeof(storage));
        initialized = static_cast<bool>(runtime.InitInstance(storage, context));
    }

    ~CameraHarness() {
        if (initialized) {
            runtime.DestroyInstance(storage, context);
        }
    }

    CameraHarness(const CameraHarness&) = delete;
    CameraHarness& operator=(const CameraHarness&) = delete;

    CameraPortInstanceData& State() noexcept {
        return *reinterpret_cast<CameraPortInstanceData*>(storage);
    }

    // 시뮬레이션 앞 tick이다(늘 거짓 — 재초기화 요청 없음).
    bool Tick() noexcept {
        return runtime.TickInstance(storage, context, CameraHarnessDelta);
    }

    PlumeVmBoundExternal Bind(StringView function, uint32 inputs, uint32 outputs) noexcept {
        PlumePortBindInfo info;
        info.function = function;
        info.functionVersion = camera_port::FunctionVersion;
        info.inputCount = inputs;
        info.outputCount = outputs;
        auto bound = runtime.Bind(info, storage);
        plume_hand_test::Need(static_cast<bool>(bound), "camera function was not bound");
        return bound.Value();
    }

    float FieldOfView() noexcept {
        static constexpr bool outputs[] = {true};
        float value = 0.0f;
        float* columns[] = {&value};
        CameraVmCall call;
        call.function = camera_port::GetFieldOfView;
        call.outputFloat = Span<const bool>(outputs);
        call.floatOutputs = Span<float* const>(columns);
        CHECK(RunCameraVm(Bind(call.function, 0, camera_port::FieldOfViewOutputs), call));
        return value;
    }

    int32 SplitScreen() noexcept {
        static constexpr bool outputs[] = {false};
        int32 value = 0;
        int32* columns[] = {&value};
        CameraVmCall call;
        call.function = camera_port::GetSplitscreenInfo;
        call.outputFloat = Span<const bool>(outputs);
        call.intOutputs = Span<int32* const>(columns);
        CHECK(RunCameraVm(Bind(call.function, 0, camera_port::SplitscreenOutputs), call));
        return value;
    }

    // GetCameraProperties 출력 15개를 한 행으로 읽는다.
    void Properties(float (&values)[CameraPropertyCount]) noexcept {
        bool outputs[CameraPropertyCount];
        float* columns[CameraPropertyCount];
        for (uint32 index = 0; index < CameraPropertyCount; ++index) {
            outputs[index] = true;
            values[index] = 0.0f;
            columns[index] = &values[index];
        }

        CameraVmCall call;
        call.function = camera_port::GetCameraProperties;
        call.outputFloat = Span<const bool>(outputs);
        call.floatOutputs = Span<float* const>(columns);
        CHECK(RunCameraVm(Bind(call.function, 0, CameraPropertyCount), call));
    }

    // CalculateParticleDistancesCPU를 particles·positions(행마다 xyz) 행으로 부른다.
    void Distances(Span<const PlumeParticleId> particles, Span<const float> x, Span<const float> y,
                   Span<const float> z) noexcept {
        static constexpr bool inputs[] = {false, false, true, true, true};
        int32 indices[CameraHarnessMaxRows] = {};
        int32 tags[CameraHarnessMaxRows] = {};
        const int32 rows = static_cast<int32>(particles.Size());
        plume_hand_test::Need(rows <= CameraHarnessMaxRows && x.Size() == particles.Size() &&
                                  y.Size() == particles.Size() && z.Size() == particles.Size(),
                              "camera distance rows do not match");
        for (int32 row = 0; row < rows; ++row) {
            indices[row] = particles[row].index;
            tags[row] = particles[row].acquireTag;
        }

        const int32* ints[] = {indices, tags};
        const float* floats[] = {x.Data(), y.Data(), z.Data()};
        CameraVmCall call;
        call.function = camera_port::CalculateParticleDistances;
        call.inputFloat = Span<const bool>(inputs);
        call.intInputs = Span<const int32* const>(ints);
        call.floatInputs = Span<const float* const>(floats);
        call.rows = rows;
        call.flags = PlumeVmExternalRequiresSerial;
        CHECK(RunCameraVm(Bind(call.function, camera_port::CalculateDistancesInputs, 0), call));
    }

    // QueryClosestParticlesCPU를 particles 행으로 부른다. counts는 행마다 Max Valid Results다(UE는
    // 첫 행만 읽는다). 결과는 행마다 VM bool이다.
    void Query(Span<const PlumeParticleId> particles, Span<const int32> counts,
               Span<int32> results) noexcept {
        static constexpr bool inputs[] = {false, false, false};
        static constexpr bool outputs[] = {false};
        int32 indices[CameraHarnessMaxRows] = {};
        int32 tags[CameraHarnessMaxRows] = {};
        const int32 rows = static_cast<int32>(particles.Size());
        plume_hand_test::Need(rows <= CameraHarnessMaxRows && counts.Size() == particles.Size() &&
                                  results.Size() == particles.Size(),
                              "camera query rows do not match");
        for (int32 row = 0; row < rows; ++row) {
            indices[row] = particles[row].index;
            tags[row] = particles[row].acquireTag;
        }

        const int32* ints[] = {indices, tags, counts.Data()};
        int32* outs[] = {results.Data()};
        CameraVmCall call;
        call.function = camera_port::QueryClosestParticles;
        call.inputFloat = Span<const bool>(inputs);
        call.outputFloat = Span<const bool>(outputs);
        call.intInputs = Span<const int32* const>(ints);
        call.intOutputs = Span<int32* const>(outs);
        call.rows = rows;
        CHECK(RunCameraVm(
            Bind(call.function, camera_port::QueryClosestInputs, camera_port::QueryClosestOutputs),
            call));
    }

    const CameraPortRuntime& runtime;
    PlumePortInstanceContext context;
    alignas(16) uint8 storage[sizeof(CameraPortInstanceData)];
    bool initialized = false;
};

} // namespace rocks::engine_plume_camera_test
