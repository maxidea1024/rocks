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

class ChannelWritePortRuntime;
class PlumeChannelSubsystem;
class PlumeSystemInstance;
struct ChannelWritePortInstanceData;

// 결합한 Write·Append 함수 하나의 값이다(VM 함수의 userData — 가변 핀 표와 인스턴스 데이터).
// function·pinKey는 같은 결합을 다시 쓰는 열쇠다(다시 결합해도 목록이 자라지 않는다).
struct ChannelWritePortBound {
    explicit ChannelWritePortBound(Allocator& allocator) noexcept
        : pins(allocator), pinKey(allocator) {
    }

    ChannelWritePortInstanceData* state = nullptr;
    ChannelPortPins pins;
    bool append = false;
    String pinKey;
};

// ChannelWritePort 인스턴스 하나의 값이다(UE FNDIDataChannelWriteInstanceData —
// Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.5절).
// InitInstance가 묶음의 블록에 만들고 DestroyInstance가 없앤다.
// - target·layout: 찾은 채널 자료와 그때의 layout이다(결합한 가변 핀 표가 이 layout을 가리킨다 —
//   바뀌면 재초기화).
// - store: 이번 step에 쓸 원소 자리다(allocated개를 잡고 count개를 썼다).
// - active: 이번 step에 쓸 수 있는가(가시성·채널·warmup·고정 틱 칸).
// - origin: 이번 step의 효과 좌표 World 원점(tile × 크기)이다.
// 스레드: tick과 VM(RequiresSerial — 한 스레드)이 같은 스레드에서 바꾼다.
struct ChannelWritePortInstanceData {
    explicit ChannelWritePortInstanceData(Allocator& allocator) noexcept : bound(allocator) {
    }

    const PlumeSystemInstance* instance = nullptr;
    const ChannelWritePortRuntime* runtime = nullptr;
    PlumeChannelPortTarget target;
    bool hasTarget = false;
    SharedPtr<const PlumeChannelLayout> layout;
    UniquePtr<PlumeChannelStore> store;
    usize allocated = 0;
    usize count = 0;
    bool active = false;
    Vec3d origin;
    Array<UniquePtr<ChannelWritePortBound>> bound;
};

static_assert(alignof(ChannelWritePortInstanceData) <= 16, "port instance data is 16 byte aligned");

} // namespace rocks
