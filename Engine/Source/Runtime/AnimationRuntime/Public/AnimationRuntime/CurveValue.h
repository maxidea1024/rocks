#pragma once

#include <Core/Text/Name.h>

namespace rocks {

// 이름 붙은 커브 값 하나다(Docs/Design/AnimationRuntime 7.7.1절, UE UE::Anim::FCurveElement — 표시
// 없이 이름·값만).
struct CurveValue {
    Name name;
    float value = 0.0f;
};

} // namespace rocks
