#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreePropertyRef.h>

namespace rocks::state_tree_fixture {

// property ref 시험의 대상 instance data다(Docs/Design/StateTree 8.8절): 받는 형식마다 선택 ref
// 하나다. 형식의 생성 헤더가 필요하므로 ref는 생성자(StateTreePropertyRefNodes.cpp)가 만든다.
ROCKS_STRUCT()
struct ROCKS_STATETREETESTFIXTURES_API PropertyRefData {
    ROCKS_GENERATED_BODY()

    PropertyRefData() noexcept;

    ROCKS_PROPERTY() StateTreePropertyRef count;
    // int32 또는 float다.
    ROCKS_PROPERTY() StateTreePropertyRef number;
    ROCKS_PROPERTY() StateTreePropertyRef flag;
    ROCKS_PROPERTY() StateTreePropertyRef mode;
    ROCKS_PROPERTY() StateTreePropertyRef text;
    ROCKS_PROPERTY() StateTreePropertyRef inner;
    ROCKS_PROPERTY() StateTreePropertyRef derived;
    ROCKS_PROPERTY() StateTreePropertyRef owner;
    ROCKS_PROPERTY() StateTreePropertyRef softOwner;
    ROCKS_PROPERTY() StateTreePropertyRef counts;
    ROCKS_PROPERTY() StateTreePropertyRef modes;
    ROCKS_PROPERTY() StateTreePropertyRef labels;
    // allocator로만 만드는 struct의 배열이다.
    ROCKS_PROPERTY() StateTreePropertyRef lines;
};

} // namespace rocks::state_tree_fixture
