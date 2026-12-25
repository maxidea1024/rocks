#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeRendererColumn.h>
#include <Plume/PlumeTypeId.h>

#include "PlumeLayoutPlaceStatus.h"

namespace rocks {

// 렌더러 layout 열 찾기(PlumeLayoutPlace — Docs/Design/Plume/10-Renderers/
// 10.14-Pu7RibbonMeshLight.ko.md 10.14.5절)에서 binding 하나를 찾은 결과다.
// - column: float·half 열이면 그 첫 성분(half 표시), int·bool·id 열이면 int32 첫 성분(half 거짓).
// - type: 찾은 열의 타입(Placed·WrongType), 또는 binding 타입 이름을 등록표에서 찾은 타입(Parameter
//   — 없으면 빈 타입).
struct PlumeLayoutPlacement {
    explicit PlumeLayoutPlacement(Allocator& allocator) noexcept : name(allocator) {
    }

    PlumeLayoutPlaceStatus status = PlumeLayoutPlaceStatus::Unbound;
    String name;
    PlumeRendererColumn column;
    PlumeTypeId type;
};

} // namespace rocks
