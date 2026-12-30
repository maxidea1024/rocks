#pragma once

#include <Ai/Eqs/Contexts/EnvQueryContext.h>
#include <Meta/Annotations.h>

namespace rocks::ai_fixture {

// 등록하지 않는 시험 context 표지다(Docs/Design/AiRuntime 11.17절 — template 형식 검사의 "등록 안
// 됨" 경우).
ROCKS_STRUCT()
struct TestEqsUnregisteredContext : public EnvQueryContext {
    ROCKS_GENERATED_BODY()
};

} // namespace rocks::ai_fixture
