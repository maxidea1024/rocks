#pragma once

#include <EnginePlume/ChannelEmitterSpawns.h>
#include "ChannelPortPins.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <EnginePlume/PlumeChannelPortTarget.h>
#include <Plume/PlumeChannelLayout.h>
#include <Plume/PlumeChannelStore.h>

namespace rocks {

class ChannelReadPortRuntime;
class PlumeSystemInstance;
struct ChannelReadPortInstanceData;

// 결합한 Read·Consume 함수 하나의 값이다(VM 함수의 userData — 가변 핀 표와 인스턴스 데이터).
struct ChannelReadPortBound {
    explicit ChannelReadPortBound(Allocator& allocator) noexcept
        : pins(allocator), pinKey(allocator) {
    }

    ChannelReadPortInstanceData* state = nullptr;
    ChannelPortPins pins;
    bool consume = false;
    String pinKey;
};

// 결합한 생성 함수 하나의 값이다(SpawnConditional의 조건 핀, SpawnDirect·ScaleSpawnCount의
// specifier 변수 — 12.15.7절). valid가 거짓이면 specifier 변수가 채널에 없거나 받지 않는 타입이라
// 아무것도 하지 않는다(PUD591).
struct ChannelReadSpawnBound {
    explicit ChannelReadSpawnBound(Allocator& allocator) noexcept
        : pins(allocator), pinKey(allocator) {
    }

    ChannelReadPortInstanceData* state = nullptr;
    ChannelPortPins pins;
    bool valid = true;
    // specifier 변수가 벡터·position이면 크기를 길이로 센다.
    bool vector = false;
    String pinKey;
};

// ChannelReadPort 인스턴스 하나의 값이다(UE FNDIDataChannelReadInstanceData —
// Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.6절).
// - target·layout: 찾은 채널 자료와 그때의 layout이다(바뀌면 재초기화).
// - store: 이번 step에 읽을 묶음이다(없으면 null — Num 0). count는 tick 때의 원소 수다.
// - consumed: Consume이 가져간 번호 수다(tick마다 0).
// - origin: 이번 step의 효과 좌표 World 원점이다.
// - spawnBound·spawnOpen·spawns: 생성 함수가 결합되었는가, 이번 step에 생성 함수가 세는가(자료가
//   있고 원소가 있고 warmup이 아니고 고정 틱 칸을 지킴 — 12.15.7절), 이미터 slot마다 생성 표다.
// - run*: 지금 이 포트가 낸 항목으로 도는 생성 실행이다(runEmitter −1이면 없음, runElement −1이면
//   합친 항목 — GetNDCSpawnData가 읽는다).
// 스레드: tick과 VM(Consume은 RequiresSerial)이 같은 스레드에서 바꾼다. Read·Num은 읽기만 한다.
struct ChannelReadPortInstanceData {
    explicit ChannelReadPortInstanceData(Allocator& allocator) noexcept
        : bound(allocator), spawnBinds(allocator), spawns(allocator) {
    }

    const PlumeSystemInstance* instance = nullptr;
    const ChannelReadPortRuntime* runtime = nullptr;
    PlumeChannelPortTarget target;
    bool hasTarget = false;
    SharedPtr<const PlumeChannelLayout> layout;
    const PlumeChannelStore* store = nullptr;
    usize count = 0;
    usize consumed = 0;
    Vec3d origin;
    Array<UniquePtr<ChannelReadPortBound>> bound;
    Array<UniquePtr<ChannelReadSpawnBound>> spawnBinds;
    bool spawnBound = false;
    bool spawnOpen = false;
    Array<ChannelEmitterSpawns> spawns;
    int32 runEmitter = -1;
    int32 runElement = -1;
    int32 runCount = 0;
};

static_assert(alignof(ChannelReadPortInstanceData) <= 16, "port instance data is 16 byte aligned");

} // namespace rocks
