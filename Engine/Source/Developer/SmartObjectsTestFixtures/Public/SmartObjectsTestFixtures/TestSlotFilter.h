#pragma once

#include <SmartObjects/SmartObjectSlotValidationFilter.h>

namespace rocks::smart_object_fixture {

// 생성자가 시험이 준 함수로 값을 정하는 filter다. 클래스를 시험마다 만들지 않으려고다. 함수가
// 없으면 기본값 그대로다.
ROCKS_CLASS()
class ROCKS_SMARTOBJECTSTESTFIXTURES_API TestSlotFilter final
    : public SmartObjectSlotValidationFilter {
    ROCKS_GENERATED_BODY()

public:
    using Configure = void (*)(SmartObjectSlotValidationFilter&) noexcept;

    // 살아 있는 동안 configure를 쓴다. 한 번에 하나만 둔다.
    class ROCKS_SMARTOBJECTSTESTFIXTURES_API Scope {
    public:
        explicit Scope(Configure configure) noexcept;
        ~Scope();

        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    };

    explicit TestSlotFilter(Allocator& allocator) noexcept;
};

} // namespace rocks::smart_object_fixture
