#pragma once

#include <AnimationGraph/AnimationNodeType.h>
#include <Core/Containers/Span.h>

// 엔진의 노드 목록이다(Docs/Design/AnimationGraph 13.4·13.5절). 파일마다 한 묶음이다.
namespace rocks::animation_nodes {

// 파라미터, 상수, pose 노드, 결과다.
Span<const AnimationNodeType> GraphNodes() noexcept;
// 사칙, 최소·최대, 자르기, 범위 바꾸기, 절댓값이다.
Span<const AnimationNodeType> ArithmeticNodes() noexcept;
// 비교, 논리, 고르기다.
Span<const AnimationNodeType> LogicNodes() noexcept;
// 정수로 바꾸기, 저절로 들어가는 변환, 커브다.
Span<const AnimationNodeType> ConversionNodes() noexcept;
// 벡터의 만들기, 나누기, 배율, 길이다.
Span<const AnimationNodeType> VectorNodes() noexcept;

} // namespace rocks::animation_nodes
