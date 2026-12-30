#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::smart_object_fixture {

// 음수를 받지 않는 자유 값이다.
ROCKS_STRUCT()
struct TestCheckedData {
    ROCKS_GENERATED_BODY()

    static Result<void> Validate(const TestCheckedData& value) noexcept {
        return value.level >= 0 ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ROCKS_PROPERTY(Edit, Category = "Test") int32 level = 0;
};

} // namespace rocks::smart_object_fixture
