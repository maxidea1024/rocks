#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 인스턴스가 다른 물체에 가려졌는지 보고 그리기를 건너뛸지 정하는 방식이다(Docs/Design/Renderer
// 27.10절 — UE ENiagaraOcclusionQueryMode). 판정은 물체의 bounds 하나로 한다.
//
// 사용 예(bounds보다 크게 번지는 효과를 가려져도 늘 그린다):
//   desc.occlusionTest = render::RenderOcclusionTest::Never;
enum class RenderOcclusionTest : uint8 {
    // 렌더러가 정한다. bounds를 믿을 수 없거나(변위 한도가 없는 WPO) custom depth를 그리는 물체,
    // 깊이를 보지 않는 반투명은 판정하지 않는다.
    Automatic,
    // 판정하지 않는다. 가려져도 늘 그린다.
    Never,
    // 늘 판정한다. 위 예외도 가려지면 그리지 않는다. bounds가 맞는지는 부른 쪽이 책임진다.
    Always
};

} // namespace rocks::render
