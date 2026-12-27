#pragma once

#include "SmartObjectRuntime.h"
#include "SmartObjectSpatialIndex.h"

#include <Base/Guid.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/SlotArray.h>
#include <Tags/TagDictionary.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// SmartObjectSubsystem이 있는 때다(Docs/Design/SmartObject 4.2절).
enum class SmartObjectPhase : uint8 {
    // 등록을 모은다.
    BeforeStart,
    // CVar를 끈 채 시작했다. 아무것도 받지 않는다.
    Disabled,
    Running,
    // World가 끝났거나 시작에 실패해 남은 객체를 없애는 중이다.
    Ending
};

// 게임 규칙의 까닭(SmartObjectGameplayReason)이 SmartObjectRuntime::disabledReasons에서 쓰는 bit다.
inline constexpr uint32 SmartObjectGameplayReasonBit = 0;

// 등록한 모음 하나다(Docs/Design/SmartObject 7.4절).
struct SmartObjectCollectionRecord {
    // 등록을 부른 순서다.
    uint64 order = 0;
    // 모음의 레벨 인스턴스 GUID다. 객체를 만들 때 정한다. 풀 때는 레벨에 묻지 못할 수 있다.
    Guid levelInstance;
};

// 콘솔 명령이 다룰 수 있는 subsystem 하나다. 시작한 차례로 잇는다(Docs/Design/SmartObject 8.6절).
struct SmartObjectCommandTarget {
    SmartObjectSubsystem* objects = nullptr;
    config::ConfigContext* settings = nullptr;
    // 바로 앞에 시작한 것이다. 다른 설정 문맥의 것일 수 있다.
    SmartObjectCommandTarget* previous = nullptr;
};

// SmartObjectSubsystem의 상태다.
struct SmartObjectWorldState {
    explicit SmartObjectWorldState(Allocator& allocator) noexcept
        : noTags(allocator), objects(allocator), index(allocator), pending(allocator),
          released(allocator), collections(allocator), byCollectionId(allocator), moved(allocator) {
    }

    // World에 태그 사전이 없을 때 쓰는 빈 사전이다. 객체의 집합들보다 먼저 만들고 나중에 없앤다.
    tags::TagDictionary noTags;
    const tags::TagDictionary* dictionary = nullptr;
    SlotArray<SmartObjectRuntime> objects;
    SmartObjectSpatialIndex index;
    // 시작을 기다리는 컴포넌트와 등록을 부른 순서다.
    HashMap<ObjectHandle, uint64> pending;
    // UnregisterAllComponents가 푼 컴포넌트와 등록했던 순서다. 멈추면 pending으로 간다.
    HashMap<ObjectHandle, uint64> released;
    // 등록한 모음이다. World가 다시 시작해도 남는다.
    HashMap<ObjectHandle, SmartObjectCollectionRecord> collections;
    // 고정 id로 찾는 객체다. canBePartOfCollection을 켠 컴포넌트와 모음의 객체만 있다.
    HashMap<Guid, SmartObjectHandle> byCollectionId;
    // 움직였는데 색인에 반영하지 않은 객체다. 그사이 없어진 것도 있다.
    Array<SmartObjectHandle> moved;
    // moved에 넣지 못했거나 색인에 반영하지 못한 객체가 있다. 객체의 moved 표지로 찾는다.
    bool movedIncomplete = false;
    // 끈 까닭의 태그다. SmartObjectGameplayReasonBit번은 게임 규칙의 까닭이라 비워 둔다.
    tags::Tag reasons[SmartObjectSubsystem::MaxEnabledReasons];
    uint32 reasonCount = 1;
    uint64 nextSerial = 1;
    // 객체가 생기거나 없어지거나 옮겨질 때마다 오른다.
    uint64 layoutSerial = 0;
    uint32 lastUser = 0;
    uint32 lastWatch = 0;
    SmartObjectPhase phase = SmartObjectPhase::BeforeStart;
    // Ending 뒤에 다시 시작할 수 있다. 그동안의 등록은 다음 시작을 기다린다.
    bool collectsWhileEnding = false;
    SmartObjectCommandTarget commandTarget;
};

inline SlotHandle ToSlotHandle(SmartObjectHandle object) noexcept {
    return SlotHandle{object.index, object.generation};
}

inline SmartObjectHandle ToSmartObjectHandle(SlotHandle handle) noexcept {
    SmartObjectHandle object;
    object.index = handle.index;
    object.generation = handle.generation;
    return object;
}

// object의 index번째 자리의 handle이다.
inline SmartObjectSlotHandle SlotOf(SmartObjectHandle object, usize index) noexcept {
    SmartObjectSlotHandle slot;
    slot.object = object;
    slot.slot = static_cast<uint16>(index);
    return slot;
}

} // namespace rocks
