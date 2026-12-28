#pragma once

#include <Object/AssetId.h>

namespace rocks {

struct AnimationGraphSignature;

// 문서에서 읽는 대신 쓸 불린 그래프의 서명이다(Docs/Design/AnimationGraph 21.4절). 편집 창이 그
// 그래프를 고치는 동안에는 문서가 고치는 중인 상태이므로, 마지막으로 적용한 서명을 준다.
struct AnimationGraphAppliedSignature {
    AssetId graph;
    // 입력 pose와 파라미터만 쓴다. 깊이, 수, 자기 부르기는 늘 지금 문서에서 구한다. 컴파일하는
    // 동안 살아 있어야 하고 비어 있으면 안 된다.
    const AnimationGraphSignature* signature = nullptr;
};

} // namespace rocks
