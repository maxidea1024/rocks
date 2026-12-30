#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <StateTreeTestFixtures/TestContextObject.h>
#include <StateTreeTestFixtures/TestContextValue.h>

namespace rocks::state_tree_fixture {

// 문맥 자동 binding 시험의 instance data다(Docs/Design/StateTree 7.6절 — 형식과 이름이 가장 가까운
// 문맥 data에 묶인다).
ROCKS_STRUCT()
struct BindingContextData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(BindContext) TestContextValue value;
    ROCKS_PROPERTY(BindContext) WeakObjectRef<TestContextObject> object;
};

} // namespace rocks::state_tree_fixture
