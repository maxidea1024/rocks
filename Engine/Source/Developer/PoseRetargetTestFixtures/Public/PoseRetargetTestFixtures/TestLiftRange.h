#pragma once

#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks::pose_retarget_fixture {

// 값의 짝이 맞아야 하는 구조체다. 리플렉션 경로의 쓰기는 검증 hook이 거절하면 게시하지 않는다.
ROCKS_STRUCT()
struct TestLiftRange {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Range") float minimum = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Range") float maximum = 1.0f;
    // 목록의 줄이 아니라서 줄을 찾는 열쇠가 아니다.
    ROCKS_PROPERTY(Edit, Category = "Range") Name chain;

    static Result<void> Validate(const TestLiftRange& value) noexcept {
        return value.minimum <= value.maximum ? Result<void>::Success()
                                              : Result<void>::Failure(ErrorCode::InvalidArgument);
    }
};

} // namespace rocks::pose_retarget_fixture
