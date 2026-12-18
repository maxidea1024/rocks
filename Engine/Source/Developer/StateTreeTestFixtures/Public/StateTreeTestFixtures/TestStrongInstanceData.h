#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

namespace rocks::state_tree_fixture {

// 강한 참조를 담아 복사 op가 없는 instance data다(Docs/Design/StateTree 3.8절 — 컴파일 Error 시험).
ROCKS_STRUCT()
struct TestStrongInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() ObjectRef<Object> target;
};

} // namespace rocks::state_tree_fixture
