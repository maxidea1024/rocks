#pragma once

#include <AnimationGraph/AnimationNodeType.h>
#include <Core/Containers/Span.h>

// 엔진의 노드 목록이다(Docs/Design/AnimationGraph 13.4·13.5절). 파일마다 한 묶음이다.
namespace rocks::animation_nodes {

// 파라미터, 상수, 결과, 저장한 pose다.
Span<const AnimationNodeType> GraphNodes() noexcept;
// 참조 pose, 움직임 없음, 클립과 블렌드의 재생이다.
Span<const AnimationNodeType> PlaybackNodes() noexcept;
// 목록에서 무작위로 골라 이어 가는 재생이다.
Span<const AnimationNodeType> RandomPlayNodes() noexcept;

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

// 아래의 재생에 동기 그룹을 정해 준다.
Span<const AnimationNodeType> SyncNodes() noexcept;
// 동기 그룹의 지점을 읽는 값 노드다.
Span<const AnimationNodeType> SyncValueNodes() noexcept;

// 바로 바뀐 자세의 차이를 줄이는 관성 노드다.
Span<const AnimationNodeType> InertializeNodes() noexcept;

// 가산 더하기와 만들기다.
Span<const AnimationNodeType> AdditiveNodes() noexcept;

// 자세의 커브를 바꾸고 지우는 노드다.
Span<const AnimationNodeType> CurveNodes() noexcept;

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

// 부른 그래프가 준 자세와, 다른 그래프를 부르는 노드다.
Span<const AnimationNodeType> CallNodes() noexcept;

// 상태 기계와 그 안의 상태, 분기점, 별칭, 입구, 전이, 조건의 결과다.
Span<const AnimationNodeType> StateMachineNodes() noexcept;
// 상태의 시간과 가중을 읽는 값 노드다.
Span<const AnimationNodeType> StateValueNodes() noexcept;
// 전이 그래프의 두 pose 노드와, 전이의 시간을 읽는 값 노드다.
Span<const AnimationNodeType> TransitionNodes() noexcept;

} // namespace rocks::animation_nodes
