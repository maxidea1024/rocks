#pragma once

#include <Ai/Eqs/Contexts/EnvQueryContext.h>
#include <Meta/Annotations.h>

namespace rocks::ai_fixture {

// 시험 context 표지다(Docs/Design/AiRuntime 11.17절). 시험이 RegisterEnvQueryContext로 실행 객체를
// 넣는다.
ROCKS_STRUCT()
struct TestEqsContext : public EnvQueryContext {
    ROCKS_GENERATED_BODY()
};

} // namespace rocks::ai_fixture
