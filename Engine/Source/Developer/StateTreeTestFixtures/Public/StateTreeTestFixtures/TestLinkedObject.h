#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <StateTreeTestFixtures/PropertyRefRequiredData.h>
#include <StateTreeTestFixtures/TestContextEnum.h>
#include <StateTreeTestFixtures/TestContextObject.h>
#include <StateTreeTestFixtures/TestContextValue.h>

namespace rocks::state_tree_fixture {

// 객체의 멤버를 읽는 binding 시험의 객체다(Docs/Design/StateTree 12.10절): 값·bit·enum·struct·배열
// 필드, getter 필드, 다른 객체로 가는 세 종류의 참조, 복사할 수 없는 property ref를 담는다.
ROCKS_CLASS()
class TestLinkedObject final : public TestContextObject {
    ROCKS_GENERATED_BODY()

public:
    // getter가 메모리와 다른 값을 준다.
    static constexpr int32 ShownScale = 2;

    explicit TestLinkedObject(Allocator& allocator) noexcept : counts(allocator), soft(allocator) {
    }

    ROCKS_PROPERTY() int32 count = 0;
    ROCKS_PROPERTY() uint8 ready : 1 = 0;
    ROCKS_PROPERTY() TestContextEnum mode = TestContextEnum::First;
    ROCKS_PROPERTY() TestContextValue inner;
    ROCKS_PROPERTY() Array<int32> counts;
    ROCKS_PROPERTY(Getter = "ShownLevel") int32 level = 0;
    ROCKS_PROPERTY() ObjectRef<TestLinkedObject> next;
    ROCKS_PROPERTY() WeakObjectRef<TestContextObject> peer;
    ROCKS_PROPERTY() WeakObjectRef<TestLinkedObject> links[2];
    ROCKS_PROPERTY() SoftObjectRef<TestLinkedObject> soft;
    ROCKS_PROPERTY() PropertyRefRequiredData held;

    int32 ShownLevel() const noexcept {
        return level * ShownScale;
    }
};

} // namespace rocks::state_tree_fixture
