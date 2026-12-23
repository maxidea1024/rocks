#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <StateTreeTestFixtures/TestContextValue.h>

namespace rocks::state_tree_fixture {

// 비리플렉션 빈 base 둘이다. 그 뒤에 둔 리플렉션 base는 MSVC 배치에서 offset이 0이 아니다.
struct TestContextMarkA {};

struct TestContextMarkB {};

// TestContextValue 파생 struct다(호환 판정 IsA 시험 — Docs/Design/StateTree 6.7절, 하위 객체 주소가
// 다른 파생 문맥 view 시험 — 7.10절).
ROCKS_STRUCT()
struct TestDerivedContextValue : TestContextMarkA, TestContextMarkB, TestContextValue {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Test") int32 extra = 0;
};

} // namespace rocks::state_tree_fixture
