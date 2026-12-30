#pragma once

#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectActorUser.h>
#include <WorldConditionsTestFixtures/TestMood.h>

namespace rocks::smart_object_fixture {

// 기분을 가진 사용자다. 문맥 data와 이름만 같은 멤버와 형식만 같은 멤버도 있다.
ROCKS_STRUCT()
struct TestMoodUser : SmartObjectActorUser {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() world_condition_fixture::TestMood otherMood;
    ROCKS_PROPERTY() world_condition_fixture::TestMood mood;
    // 정수라서 문맥의 SlotHandle에 들어가지 않는다.
    ROCKS_PROPERTY() int32 slotHandle = 0;
};

} // namespace rocks::smart_object_fixture
