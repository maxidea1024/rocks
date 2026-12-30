#pragma once

#include <Meta/Annotations.h>
#include <StateTreeTestFixtures/TestSchema.h>

namespace rocks::state_tree_fixture {

// TestSchema와 같은 동작의 다른 스키마 클래스다(부모 문맥 생성자의 스키마 다름 시험 — 6.7절).
ROCKS_CLASS()
class TestOtherSchema final : public TestSchema {
    ROCKS_GENERATED_BODY()

public:
    explicit TestOtherSchema(Allocator& allocator) noexcept : TestSchema(allocator) {
    }
};

} // namespace rocks::state_tree_fixture
