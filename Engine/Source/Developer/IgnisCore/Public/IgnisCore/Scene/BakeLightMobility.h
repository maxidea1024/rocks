#pragma once

#include <Base/Types.h>

namespace rocks {

// 굽는 광원·하늘의 Mobility다(Docs/Design/Ignis 4.1절 — Movable은 굽지 않는다). Static은 직접광까지
// 라이트맵에 굽고, Stationary는 간접광과 그림자만 굽는다.
enum class BakeLightMobility : uint8 {
    Static,
    Stationary,
};

} // namespace rocks
