#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <PoseRetargetTestFixtures/TestLiftRange.h>

namespace rocks::pose_retarget_fixture {

// 검사 함수를 시험하는 설정이다. 검사가 값을 보지 않는 글자도 있다.
ROCKS_STRUCT()
struct TestLiftSettings {
    ROCKS_GENERATED_BODY()

    explicit TestLiftSettings(Allocator& allocator) noexcept : note(allocator) {
    }

    // 적으면 이 글자를 잘못으로 알린다.
    ROCKS_PROPERTY(Edit, Category = "Lift") String note;
    // height만큼 올리는 일을 되풀이하는 수다.
    ROCKS_PROPERTY(Edit, Category = "Lift") int32 count = 1;
    ROCKS_PROPERTY(Edit, Category = "Lift") Vec3 offset = Vec3::Zero();
    // 적으면 원본 rig의 사슬이어야 한다.
    ROCKS_PROPERTY(Edit, Category = "Lift") Name sourceChain;
    // needsPose면 대상의 리타깃 pose여야 한다.
    ROCKS_PROPERTY(Edit, Category = "Lift") Name poseName;
    ROCKS_PROPERTY(Edit, Category = "Lift") bool needsPose = false;
    ROCKS_PROPERTY(Edit, Category = "Lift") TestLiftRange range;
    // step의 이름이 아니다.
    ROCKS_PROPERTY(Edit, Category = "Lift") Name name;
    ROCKS_PROPERTY(ReadOnly, Edit, Category = "Lift") int32 fixed = 7;
};

} // namespace rocks::pose_retarget_fixture
