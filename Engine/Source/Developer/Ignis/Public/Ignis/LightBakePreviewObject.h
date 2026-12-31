#pragma once

#include <Core/Math/Shapes.h>
#include <StaticLighting/LightBakeKey.h>

namespace rocks {

// 미리보기로 굽는 물체 하나다(LightBakeSession::PreviewObjects). 화면에 보이는 물체를 골라
// LightBakeSession::SetPreviewPriority로 먼저 굽게 할 때 쓴다.
struct LightBakePreviewObject {
    LightBakeKey key;
    // 구운 장면에서 물체를 감싼 상자다(world cm). 모든 LOD를 감싼다.
    Box<double> bounds;
};

} // namespace rocks
