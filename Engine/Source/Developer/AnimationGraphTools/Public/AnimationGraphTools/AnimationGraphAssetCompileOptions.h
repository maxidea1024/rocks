#pragma once

#include <AnimationGraphTools/AnimationGraphAppliedSignature.h>
#include <Core/Containers/Span.h>

namespace rocks {

struct AnimationGraphSourceMap;

// 그래프 에셋을 컴파일할 때 편집기가 더 주는 것이다. 쿠킹은 기본값을 쓴다.
struct AnimationGraphAssetCompileOptions {
    // 편집 창이 붙잡은 그래프의 서명이다. 여기에 없는 그래프는 문서에서 읽는다.
    Span<const AnimationGraphAppliedSignature> appliedSignatures;
    // 있으면 노드 대응표를 채운다. 실패하면 비어 있다.
    AnimationGraphSourceMap* sourceMap = nullptr;
};

} // namespace rocks
