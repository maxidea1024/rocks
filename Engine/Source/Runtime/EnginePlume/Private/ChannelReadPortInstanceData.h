#pragma once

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

// ChannelReadPort 인스턴스 하나의 값이다(UE FNDIDataChannelReadInstanceData —
// Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.6절).
// - target·layout: 찾은 채널 자료와 그때의 layout이다(바뀌면 재초기화).
// - store: 이번 step에 읽을 묶음이다(없으면 null — Num 0). count는 tick 때의 원소 수다.
// - consumed: Consume이 가져간 번호 수다(tick마다 0).
// - origin: 이번 step의 효과 좌표 World 원점이다.
// 스레드: tick과 VM(Consume은 RequiresSerial)이 같은 스레드에서 바꾼다. Read·Num은 읽기만 한다.
struct ChannelReadPortInstanceData {
    explicit ChannelReadPortInstanceData(Allocator& allocator) noexcept : bound(allocator) {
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
};

static_assert(alignof(ChannelReadPortInstanceData) <= 16, "port instance data is 16 byte aligned");

} // namespace rocks
