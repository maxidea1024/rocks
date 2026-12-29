#pragma once

#include <Base/Types.h>
#include <Collision/CollisionTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>
#include <Platform/Fatal.h>

#include "../Private/CollisionQueryPortInstanceData.h"
#include "../Private/CollisionQueryPortNames.h"
#include "../Private/CollisionQueryPortRuntime.h"
#include "EnginePlumePortVmRun.h"

#include <string.h>

// CollisionQueryPort 실행 객체 하나와 인스턴스 데이터 블록이다(Docs/Design/Plume/09-DataPorts/
// 09.22-Pu8g5CollisionQueryPort.ko.md 9.22.8절). 묶음처럼 0으로 채운 16 byte 정렬 블록에
// InitInstance하고, 시험이 tick·프레임 끝·두 VM 함수를 직접 부른다(묶음 차례: 앞 tick → VM → 뒤
// tick → 프레임 끝). instance는 World·LWC tile·경고 글에 쓴다(null이 아니다).
namespace rocks::engine_plume_collision_test {

using engine_plume_port_vm_test::PortVmResult;

inline constexpr float CollisionHarnessDelta = 1.0f / 60.0f;
inline constexpr int32 VmTrue = -1;
// 시험 한 호출의 행 수 상한이다.
inline constexpr usize MaxTraceRows = 8;

// 출력 성분 자리다(9.22.2절 서술 차례 — 동기 함수 기준, 비동기는 NextFrameQueryID 뒤로 1 밀린다).
inline constexpr uint32 OutValid = 0;
inline constexpr uint32 OutInside = 1;
inline constexpr uint32 OutPosition = 2;
inline constexpr uint32 OutNormal = 5;
inline constexpr uint32 OutFriction = 8;
inline constexpr uint32 OutRestitution = 9;
inline constexpr uint32 OutSurface = 10;
inline constexpr uint32 AsyncShift = 1;

inline uint32 Bits(float value) noexcept {
    return engine_plume_port_vm_test::FloatBits(value);
}

// 질의 한 행의 입력이다(위치는 시뮬레이션 좌표 — tile 상대).
struct TraceRow {
    Vec3 start;
    Vec3 end;
    int32 channel = static_cast<int32>(CollisionChannel::Visibility);
    bool skip = false;
    bool complex = false;
    // 비동기 함수의 PreviousFrameQueryID다.
    int32 previous = 0;
};

// 한 행의 결과다(first는 CollisionValid 성분 자리).
struct TraceOut {
    bool valid = false;
    bool inside = false;
    Vec3 position;
    Vec3 normal;
    float friction = 0.0f;
    float restitution = 0.0f;
    int32 surface = 0;
    // 비동기 함수의 NextFrameQueryID다(동기는 0).
    int32 next = 0;
    // 함수가 돌았는가(결합·VM 실패면 거짓 — 빈 출력으로 보지 않는다).
    bool ran = false;

    // 함수가 돌았고 모든 출력이 0·거짓인가(hit 없음 — 9.22.6절).
    bool IsEmpty() const noexcept {
        return ran && !valid && !inside && position == Vec3::Zero() && normal == Vec3::Zero() &&
               friction == 0.0f && restitution == 0.0f && surface == 0;
    }
};

inline TraceOut ReadOut(const PortVmResult& result, int32 row, bool async) noexcept {
    const uint32 shift = async ? AsyncShift : 0;
    TraceOut out;
    out.ran = result.ran;
    out.valid = result.Int(row, shift + OutValid) == VmTrue;
    out.inside = result.Int(row, shift + OutInside) == VmTrue;
    out.position = result.Vec(row, shift + OutPosition);
    out.normal = result.Vec(row, shift + OutNormal);
    out.friction = result.Float(row, shift + OutFriction);
    out.restitution = result.Float(row, shift + OutRestitution);
    out.surface = result.Int(row, shift + OutSurface);
    out.next = async ? result.Int(row, 0) : 0;
    return out;
}

// 행 입력 성분 bit다(서술 차례 — 비동기면 PreviousFrameQueryID가 앞).
inline void AppendRow(const TraceRow& row, bool async, Array<uint32>& bits) noexcept {
    const auto push = [&bits](uint32 value) noexcept {
        plume_hand_test::Need(static_cast<bool>(bits.TryPushBack(value)),
                              "collision query input bits were not stored");
    };
    if (async) {
        push(static_cast<uint32>(row.previous));
    }

    push(Bits(row.start.x));
    push(Bits(row.start.y));
    push(Bits(row.start.z));
    push(Bits(row.end.x));
    push(Bits(row.end.y));
    push(Bits(row.end.z));
    push(static_cast<uint32>(row.channel));
    push(static_cast<uint32>(row.skip ? VmTrue : 0));
    push(static_cast<uint32>(row.complex ? VmTrue : 0));
}

struct CollisionQueryHarness {
    CollisionQueryHarness(const CollisionQueryPortRuntime& portRuntime,
                          const PlumeSystemInstance* systemInstance) noexcept
        : runtime(portRuntime) {
        if (systemInstance == nullptr) {
            platform::Fatal("CollisionQuery harness needs a system instance");
        }

        context.instance = systemInstance;
        Init();
    }

    ~CollisionQueryHarness() {
        Destroy();
    }

    CollisionQueryHarness(const CollisionQueryHarness&) = delete;
    CollisionQueryHarness& operator=(const CollisionQueryHarness&) = delete;

    void Init() noexcept {
        memset(storage, 0, sizeof(storage));
        initialized = static_cast<bool>(runtime.InitInstance(storage, context));
    }

    void Destroy() noexcept {
        if (initialized) {
            runtime.DestroyInstance(storage, context);
            initialized = false;
        }
    }

    CollisionQueryPortInstanceData& State() noexcept {
        return *reinterpret_cast<CollisionQueryPortInstanceData*>(storage);
    }

    bool Tick() noexcept {
        return runtime.TickInstance(storage, context, CollisionHarnessDelta);
    }

    bool PostTick() noexcept {
        return runtime.TickInstancePostSimulate(storage, context, CollisionHarnessDelta);
    }

    void FrameEnd() noexcept {
        runtime.FrameEndInstance(storage, context);
    }

    // 함수 하나를 rows로 부른다(실패면 result.ran이 거짓, VM 오류는 result.error).
    PortVmResult Run(bool async, Span<const TraceRow> rows) noexcept {
        Array<uint32> bits(engine_plume_port_vm_test::PortVmAllocator());
        for (const TraceRow& row : rows) {
            AppendRow(row, async, bits);
        }

        return engine_plume_port_vm_test::RunPortVm(
            collision_query_port::Type, collision_query_port::FunctionVersion, runtime, storage,
            async ? collision_query_port::AsyncTrace : collision_query_port::SyncTrace, bits.View(),
            static_cast<int32>(rows.Size()));
    }

    // 동기 함수 한 행이다(실행이 실패하면 Fatal 대신 빈 결과 — ran은 Run으로 본다).
    TraceOut Sync(const TraceRow& row) noexcept {
        const PortVmResult result = Run(false, Span<const TraceRow>(&row, 1));
        return result.ran ? ReadOut(result, 0, false) : TraceOut{};
    }

    // 비동기 함수 한 행이다.
    TraceOut Async(const TraceRow& row) noexcept {
        const PortVmResult result = Run(true, Span<const TraceRow>(&row, 1));
        return result.ran ? ReadOut(result, 0, true) : TraceOut{};
    }

    const CollisionQueryPortRuntime& runtime;
    PlumePortInstanceContext context;
    alignas(16) uint8 storage[sizeof(CollisionQueryPortInstanceData)];
    bool initialized = false;
};

} // namespace rocks::engine_plume_collision_test
