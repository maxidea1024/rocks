#pragma once

#include <Recast.h>

namespace rocks::navigation {

// Recast 빌드 문맥이다(Docs/Design/Navigation 2.3절). Recast 경고·오류 로그를 LogNavigationRecast로
// 넘긴다(진행 로그는 버린다). 타이머는 쓰지 않는다.
class RecastLogContext final : public rcContext {
public:
    RecastLogContext() noexcept : rcContext(true) {
    }

protected:
    void doLog(const rcLogCategory category, const char* message, const int length) override;
};

} // namespace rocks::navigation
