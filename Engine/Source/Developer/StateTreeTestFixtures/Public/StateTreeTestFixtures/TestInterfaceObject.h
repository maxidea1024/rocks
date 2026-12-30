#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <StateTreeTestFixtures/ITestContextInterface.h>

namespace rocks::state_tree_fixture {

// ITestContextInterface를 구현한 객체 클래스다(interface 호환 시험 — Docs/Design/StateTree 6.7절).
ROCKS_CLASS()
class TestInterfaceObject final : public Object, public ITestContextInterface {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY(Edit, Category = "Test") int32 value = 0;
};

} // namespace rocks::state_tree_fixture
