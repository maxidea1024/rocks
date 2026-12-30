#pragma once

#include "../Private/AiVariables.h"

#include <Config/Tests/ConfigTestSupport.h>

#include <Config/ConfigContext.h>
#include <Platform/Fatal.h>

namespace rocks::test {

// AI 모듈의 CVar를 콘솔로 바꾸는 설정이다.
//
// 사용 예:
//   AiVariables variables;
//   REQUIRE(variables.Run("ai.eqs.recorded_queries 0"));
struct AiVariables {
    AiVariables() noexcept : fixture(config::DevelopmentRules()) {
        if (!ai_variables::Register(fixture.Context()) || !fixture.Context().Sync() ||
            !fixture.Context().CompleteStartup()) {
            platform::Fatal("Test settings could not be made");
        }
    }

    bool Run(StringView line) noexcept {
        const auto queued = fixture.Context().ExecuteConsoleLine(line, nullptr);
        return queued && queued.Value() == rocks::config::ConsoleLineResult::Queued &&
               fixture.Context().Sync();
    }

    config::ConfigFixture fixture;
};

} // namespace rocks::test
