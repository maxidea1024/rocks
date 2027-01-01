#pragma once

#include <Base/Types.h>
#include <Core/Optional.h>

namespace rocks::ui {

// 목록에서 보고 있는 자리다(Docs/Design/UiToolkit 38.7절). 항목 기준이라 앞의 행을 아직 재지
// 않았어도 같은 곳을 가리킨다.
struct ListPlace {
    // 보이는 첫 항목이다. 비면 맨 위다.
    Optional<uint64> key{};
    // 그 행의 위 끝에서 보이는 위 끝까지다.
    double offset = 0;
    bool operator==(const ListPlace&) const noexcept = default;
};

} // namespace rocks::ui
