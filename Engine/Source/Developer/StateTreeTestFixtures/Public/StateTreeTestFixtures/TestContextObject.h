#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::state_tree_fixture {

// 문맥·외부 data 시험 객체 클래스다(Docs/Design/StateTree 6.7절).
ROCKS_CLASS()
class TestContextObject : public Object {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY(Edit, Category = "Test") int32 value = 0;
};

} // namespace rocks::state_tree_fixture
