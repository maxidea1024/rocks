#pragma once

#include <AnimationGraph/AnimationNodeType.h>
#include <Core/Containers/Span.h>

// 엔진의 노드 목록이다(Docs/Design/AnimationGraph 13.4·13.5절). 파일마다 한 묶음이다.
namespace rocks::animation_nodes {

// 파라미터, 상수, 결과, 저장한 pose다.
Span<const AnimationNodeType> GraphNodes() noexcept;
// 참조 pose, 움직임 없음, 클립과 블렌드의 재생이다.
Span<const AnimationNodeType> PlaybackNodes() noexcept;
// 시간이나 위치를 값으로 받는 클립과 블렌드의 표본이다.
Span<const AnimationNodeType> SampleNodes() noexcept;

// 둘 섞기와 여럿 섞기다.
Span<const AnimationNodeType> MixNodes() noexcept;

// 참·거짓, 번호, 이름으로 고르기다.
Span<const AnimationNodeType> SelectNodes() noexcept;

// 본별 섞기다.
Span<const AnimationNodeType> LayeredNodes() noexcept;

// 컴포지션을 보이는 슬롯이다.
Span<const AnimationNodeType> SlotNodes() noexcept;

// 바로 바뀐 자세의 차이를 줄이는 관성 노드다.
Span<const AnimationNodeType> InertializeNodes() noexcept;

// 가산 더하기와 만들기다.
Span<const AnimationNodeType> AdditiveNodes() noexcept;

// 부드럽게 따라가기와 애니메이션 커브다.
Span<const AnimationNodeType> FollowNodes() noexcept;

// 사칙, 최소·최대, 자르기, 범위 바꾸기, 절댓값이다.
Span<const AnimationNodeType> ArithmeticNodes() noexcept;
// 비교, 논리, 고르기다.
Span<const AnimationNodeType> LogicNodes() noexcept;
// 정수로 바꾸기, 저절로 들어가는 변환, 커브다.
Span<const AnimationNodeType> ConversionNodes() noexcept;
// 벡터의 만들기, 나누기, 배율, 길이다.
Span<const AnimationNodeType> VectorNodes() noexcept;

} // namespace rocks::animation_nodes
