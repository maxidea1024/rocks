#pragma once

namespace rocks::editor {

// 격자 화면의 보기 설정이다(Docs/Design/AnimationBlend 10.5.1절 — 단추 셋). 창이 기억한다.
struct AnimationBlendGridOptions {
    bool showsTriangles = true;
    bool showsNames = false;
    // 끄면 격자를 정사각형으로 그린다. 축이 둘일 때만 쓴다.
    bool stretches = true;

    bool operator==(const AnimationBlendGridOptions&) const noexcept = default;
};

} // namespace rocks::editor
