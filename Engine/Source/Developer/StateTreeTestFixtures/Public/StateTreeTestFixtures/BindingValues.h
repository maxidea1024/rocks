#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <StateTreeTestFixtures/TestContextEnum.h>
#include <StateTreeTestFixtures/TestContextObject.h>
#include <StateTreeTestFixtures/TestContextValue.h>
#include <StateTreeTestFixtures/TestDerivedContextObject.h>
#include <StateTreeTestFixtures/TestDerivedContextValue.h>
#include <StateTreeTestFixtures/TestOtherValue.h>

namespace rocks::state_tree_fixture {

// property binding 컴파일 시험의 instance data다(Docs/Design/StateTree 7.7·7.10절): 복사 종류
// 판정(같은 형식·enum·수 승격·bit·struct·참조 파생·배열 승격)의 소스와 대상 멤버를 모두 담는다.
ROCKS_STRUCT()
struct BindingValues {
    ROCKS_GENERATED_BODY()

    explicit BindingValues(Allocator& allocator) noexcept
        : counts(allocator), ratios(allocator), labels(allocator), softOwner(allocator),
          modes(allocator) {
    }

    ROCKS_PROPERTY() int32 count = 0;
    ROCKS_PROPERTY() int64 wide = 0;
    ROCKS_PROPERTY() uint8 small = 0;
    ROCKS_PROPERTY() float amount = 0.0f;
    ROCKS_PROPERTY() double precise = 0.0;
    ROCKS_PROPERTY() bool flag = false;
    ROCKS_PROPERTY() uint8 ready : 1 = 0;
    ROCKS_PROPERTY() TestContextEnum mode = TestContextEnum::First;
    ROCKS_PROPERTY() TestContextValue inner;
    ROCKS_PROPERTY() TestDerivedContextValue derived;
    ROCKS_PROPERTY() TestOtherValue other;
    ROCKS_PROPERTY() Array<int32> counts;
    ROCKS_PROPERTY() Array<double> ratios;
    ROCKS_PROPERTY() Array<TestContextValue> labels;
    ROCKS_PROPERTY() int32 fixed[3] = {};
    ROCKS_PROPERTY() InstancedStruct<> payload;
    ROCKS_PROPERTY() WeakObjectRef<TestContextObject> owner;
    ROCKS_PROPERTY() WeakObjectRef<TestDerivedContextObject> derivedOwner;
    ROCKS_PROPERTY() SoftObjectRef<TestContextObject> softOwner;
    // 묶음의 형식 지움 enum Array와 주고받는다(Docs/Design/StateTree 8.8절).
    ROCKS_PROPERTY() Array<TestContextEnum> modes;
};

} // namespace rocks::state_tree_fixture
