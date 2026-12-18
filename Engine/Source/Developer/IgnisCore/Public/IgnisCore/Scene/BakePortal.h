#pragma once

#include <IgnisCore/Scene/BakeTransform.h>
#include <StaticLighting/LightBakeKey.h>

namespace rocks {

// 굽기 portal이다(Docs/Design/Ignis 14.8.2·14.8.3절). 단위 상자(반폭 1)를 transform으로 놓은
// 창문이고 장면 원점 기준이다.
struct BakePortal {
    LightBakeKey key;
    BakeTransform transform;

    friend constexpr bool operator==(const BakePortal&, const BakePortal&) noexcept = default;
};

} // namespace rocks
