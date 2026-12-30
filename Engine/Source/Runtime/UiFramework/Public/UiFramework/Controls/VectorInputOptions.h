#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 벡터 입력의 성분 최대 수다(X·Y·Z·W).
inline constexpr uint32 MaxVectorComponents = 4;
// 벡터 입력의 성분 최소 수다.
inline constexpr uint32 MinVectorComponents = 2;

// 벡터 입력을 만들 때 정하는 값이다(UE SNumericVectorInputBox 인자 기본값 — Docs/Design/UiToolkit
// 24.7절).
struct VectorInputOptions {
    // 성분 수(2–4)다.
    uint32 componentCount = 3;
    // 값이 있을 때 스핀(끌기)을 쓸지다(UE AllowSpin 기본 끔).
    bool allowSpin = false;
    // 성분마다 좁은 축 색 레이블을 둘지다(UE bColorAxisLabels).
    bool colorAxisLabels = false;
    // 표시 순서다. i번째 칸이 성분 swizzle[i]다(UE Swizzle). 성분 수 안의 순열이어야 한다.
    uint32 swizzle[MaxVectorComponents] = {0, 1, 2, 3};
    // 성분마다 활성 토글을 둘지다(UE DisplayToggle).
    bool displayToggle = false;
};

} // namespace rocks::ui
