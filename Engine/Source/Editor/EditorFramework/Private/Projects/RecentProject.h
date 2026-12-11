#pragma once

#include <Core/Text/String.h>
#include <Core/Time/DateTime.h>

namespace rocks::editor {

// 최근 프로젝트 한 항목이다(Docs/Design/RocksStrata 30장 STD125·30.4절 8 ST7c1). path는 절대
// 기술자 경로(구분자 '/'), openedUtc는 마지막으로 연 UTC 시각이다.
struct RecentProject {
    explicit RecentProject(Allocator& allocator) noexcept : path(allocator) {
    }

    String path;
    DateTime openedUtc{};
};

} // namespace rocks::editor
