#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <SmartObjects/SmartObjectCollectionComponent.h>
#include <World/Actor.h>

namespace rocks {

// 스트리밍으로 언로드된 곳의 Smart Object도 찾고 예약하게 하는 Actor다(UE
// ASmartObjectPersistentCollection — Docs/Design/SmartObject 7.4절). 레벨에 하나 놓는다. 레벨을
// 저장할 때 canBePartOfCollection을 켠 SmartObjectComponent를 모은다. 월드 층이 자기와 같은 Actor의
// 것만 모으므로, 층에 든 Actor를 모으려면 층마다 그 층에 든 모음을 하나 놓는다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Smart Object Collection", Category = "AI")
class ROCKS_SMARTOBJECTS_API SmartObjectCollection : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit SmartObjectCollection(Allocator& allocator) noexcept : Actor(allocator) {
        SetDefaultSpatiallyLoaded(false);
    }

    // 셀이 없는 동안에도 객체를 알아야 하므로 늘 읽는다.
    bool CanBeSpatiallyLoaded() const noexcept override {
        return false;
    }

    // 목록을 가진 컴포넌트다. 파괴되면 null이다.
    ObjectHandle CollectionComponentHandle() const noexcept {
        return collectionComponent.Handle();
    }

protected:
    ROCKS_PROPERTY(Subobject) ObjectRef<SmartObjectCollectionComponent> collectionComponent;
};

} // namespace rocks
