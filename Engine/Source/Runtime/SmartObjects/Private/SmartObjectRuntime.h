#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectHandle.h>
#include <SmartObjects/SmartObjectEvent.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <SpatialIndex/LooseOctreeTypes.h>
#include <Tags/TagIdSet.h>
#include <WorldConditions/WorldConditionInvalidator.h>
#include <WorldConditions/WorldConditionState.h>

namespace rocks {

// 태그가 바뀌면 지울 조건의 캐시다(4.10절).
struct SmartObjectTagWatcher {
    uint32 id = 0;
    // 자리 번호다. 객체의 태그면 IndexNone이다.
    usize slot = IndexNone;
    WorldConditionInvalidator invalidator;
};

// 자리 하나의 실행 상태다(UE FSmartObjectRuntimeSlot — Docs/Design/SmartObject 4.2절).
struct SmartObjectSlotRuntime {
    SmartObjectSlotRuntime(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : tags(dictionary, allocator), conditions(allocator), data(allocator) {
    }

    // priority로 예약할 수 있는 상태인지다(4.4절 2). 켜짐은 보지 않는다.
    bool CanTake(SmartObjectClaimPriority requested) const noexcept {
        return state == SmartObjectSlotState::Free ||
               (state == SmartObjectSlotState::Claimed && priority < requested);
    }

    tags::TagIdSet tags;
    // 자리의 선택 조건이다. 정의에 없으면 초기화하지 않는다.
    WorldConditionState conditions;
    // 예약한 쪽의 값이다. 알림을 보내는 동안 자리가 비워져도 payload가 살아 있게 나눠 가진다.
    SharedPtr<const InstancedStruct<>> userData;
    // 예약하는 동안의 값이다. 형식마다 하나다.
    Array<InstancedStruct<>> data;
    SmartObjectSubsystem::InvalidatedDelegate invalidated;
    SmartObjectUserHandle user;
    SmartObjectClaimPriority priority = SmartObjectClaimPriority::None;
    SmartObjectSlotState state = SmartObjectSlotState::Free;
    // 자리 자신의 값이다. 객체가 꺼졌는지는 담지 않는다.
    bool enabled = true;
    // 마지막에 알린, 객체와 합친 값이다.
    bool announcedEnabled = true;
};

// 객체 하나의 실행 상태다(UE FSmartObjectRuntime — Docs/Design/SmartObject 4.2절).
struct SmartObjectRuntime {
    SmartObjectRuntime(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : tags(dictionary, allocator), watchers(allocator), conditions(allocator),
          slots(allocator) {
    }

    bool IsEnabled() const noexcept {
        return disabledReasons == 0;
    }

    // 등록 순서다. 찾은 결과를 이 순서로 놓는다(SMOD7).
    uint64 serial = 0;
    SharedPtr<const SmartObjectTemplate> definition;
    Transform transform;
    ObjectHandle component;
    // 이 객체를 남기는 모음 컴포넌트다(7.4절). 없으면 비었다.
    ObjectHandle collection;
    // 레벨이 다시 로드돼도 같은 id다. 모음에 들 수 있는 객체만 있다.
    Guid collectionId;
    InstancedStruct<> ownerData;
    tags::TagIdSet tags;
    Array<SmartObjectTagWatcher> watchers;
    // 객체 전체의 선택 조건이다. 정의에 없으면 초기화하지 않는다.
    WorldConditionState conditions;
    Array<SmartObjectSlotRuntime> slots;
    // 처음 듣는 쪽이 생길 때 만든다. 따로 할당하므로 보내는 동안 객체가 없어지거나 옮겨져도 된다.
    SharedPtr<MulticastDelegate<void(const SmartObjectEvent&)>> event;
    spatial::SpatialProxyHandle proxy;
    // 켜짐을 알린 횟수다. 알리는 동안 다시 바뀌었는지 안다.
    uint32 announcements = 0;
    // 끈 까닭마다 1bit다.
    uint16 disabledReasons = 0;
    bool announcedEnabled = true;
    // 컴포넌트가 움직였고 색인에 아직 반영하지 않았다.
    bool moved = false;
    // 색인을 옮기지 못한 것을 이미 알렸다.
    bool moveFailed = false;
    bool destroying = false;
    // ComponentUnbound를 이미 보냈고 아직 컴포넌트를 풀지 않았다.
    bool unbinding = false;
};

} // namespace rocks
