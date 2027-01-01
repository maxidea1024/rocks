#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

namespace editor {

class SceneViewElements;

} // namespace editor

// 화면에 보일 붓이다(Docs/Design/Foliage 11.7절).
struct FoliageBrushShape {
    Vec3d center{};
    // 길이 1이다.
    Vec3d normal = Vec3d(0.0, 0.0, 1.0);
    // cm다.
    double radius = 0.0;
    // 하나씩 놓는 붓이다. 색이 다르다.
    bool isSingle = false;
    // 반구의 진하기(0–1)다. 0이면 원만 그린다.
    float opacity = 0.0f;
};

// 면에 붙은 원과 그 위의 반투명한 반구를 더한다. 장면에 가린다. 반지름이 0 이하면 아무것도 더하지
// 않는다. 오류: 할당 실패.
Result<void> AppendFoliageBrush(const FoliageBrushShape& brush,
                                editor::SceneViewElements& elements) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
