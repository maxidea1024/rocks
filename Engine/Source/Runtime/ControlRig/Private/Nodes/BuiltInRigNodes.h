#pragma once

#include <ControlRig/RigNodeType.h>
#include <Core/Containers/Span.h>

// 엔진의 노드 목록이다(Docs/Design/ControlRig 9·10장). 파일마다 한 묶음이다.
namespace rocks::rig_nodes {

// 사칙, 거듭제곱, 배열의 합이다.
Span<const RigNodeType> ArithmeticNodes() noexcept;
// 반올림, 범위, 섞기, 수의 타입 바꾸기다.
Span<const RigNodeType> RangeNodes() noexcept;
// 삼각 함수와 각도다.
Span<const RigNodeType> TrigonometryNodes() noexcept;
// 길이, 방향, 벡터 둘의 관계다.
Span<const RigNodeType> VectorNodes() noexcept;
// 참·거짓과 비교다.
Span<const RigNodeType> LogicNodes() noexcept;
// 성분을 묶고 나누기다.
Span<const RigNodeType> MakeNodes() noexcept;
// 배열의 원소마다 성분을 묶고 나누기다.
Span<const RigNodeType> ListPartNodes() noexcept;
// 회전을 만들고 잇고 나누기다.
Span<const RigNodeType> RotationNodes() noexcept;
// 변환을 잇고 공간을 바꾸기다.
Span<const RigNodeType> TransformNodes() noexcept;
// 평면, 반직선, 상자다.
Span<const RigNodeType> GeometryNodes() noexcept;
// 배열에서 값을 얻거나 새 배열을 만들기다.
Span<const RigNodeType> ArrayNodes() noexcept;
// 변수의 배열을 제자리에서 고치기다.
Span<const RigNodeType> ArrayEditNodes() noexcept;
// 이름의 글을 다루기다.
Span<const RigNodeType> NameNodes() noexcept;
// 요소의 변환을 읽고 쓰기다.
Span<const RigNodeType> ElementTransformNodes() noexcept;
// 여러 요소를 한꺼번에 돌리고 고치기다.
Span<const RigNodeType> ListTransformNodes() noexcept;
// 다른 요소나 World를 기준으로 읽고 쓰기다.
Span<const RigNodeType> SpaceNodes() noexcept;
// 컨트롤의 값, 제한, 오프셋, 모양이다.
Span<const RigNodeType> ControlNodes() noexcept;
// 따르는 부모와 가중이다.
Span<const RigNodeType> ParentNodes() noexcept;
// 커브의 값이다.
Span<const RigNodeType> CurveNodes() noexcept;
// 계층에서 요소를 찾기다.
Span<const RigNodeType> SearchNodes() noexcept;
// 요소와 그 배열을 다루기다.
Span<const RigNodeType> ItemNodes() noexcept;
// 요소에 이름으로 단 값이다.
Span<const RigNodeType> MetadataNodes() noexcept;
// 조립 rig의 모듈과 커넥터를 묻기다.
Span<const RigNodeType> ModuleNodes() noexcept;
// 커넥터를 이을 곳을 고르기다.
Span<const RigNodeType> CandidateNodes() noexcept;
// 요소의 이름표다.
Span<const RigNodeType> TagNodes() noexcept;
// 만들기에서 요소를 더하고 빼고 부모를 정하기다.
Span<const RigNodeType> BuildNodes() noexcept;
// 만들기에서 메시의 본을 더하기다.
Span<const RigNodeType> ImportNodes() noexcept;
// 여러 요소의 자세를 담고 섞고 되돌리기다.
Span<const RigNodeType> PoseNodes() noexcept;
// pose를 배열들로 묶고 나누기다.
Span<const RigNodeType> PoseListNodes() noexcept;
// 두 pose에서 달라진 요소를 찾기다.
Span<const RigNodeType> ComparePosesNodes() noexcept;
// 만들기에서 컨트롤을 더하기다.
Span<const RigNodeType> AddControlNodes() noexcept;
// 시간과 그에 따라 변하는 값의 모양이다.
Span<const RigNodeType> TimeNodes() noexcept;
// 난수와 소음이다.
Span<const RigNodeType> RandomNodes() noexcept;
// 다른 요소를 가중으로 따르기다.
Span<const RigNodeType> ConstraintNodes() noexcept;
// 축을 목표로 돌리기다.
Span<const RigNodeType> AimNodes() noexcept;
// 두 마디 팔다리다.
Span<const RigNodeType> TwoBoneNodes() noexcept;
// 긴 사슬과 갈라지는 사슬이다.
Span<const RigNodeType> ChainNodes() noexcept;
// 사슬을 비틀고 밀고 재기다.
Span<const RigNodeType> ChainShapeNodes() noexcept;
// 사슬을 곡선에 놓기다.
Span<const RigNodeType> CurveChainNodes() noexcept;
// 몸 전체를 여러 목표로 끌기다.
Span<const RigNodeType> FullBodyNodes() noexcept;
// 물결과 기울이기다.
Span<const RigNodeType> HarmonicsNodes() noexcept;
// 마디마다의 진자다.
Span<const RigNodeType> PendulumNodes() noexcept;
// 양끝을 붙든 스프링이다.
Span<const RigNodeType> SpringNodes() noexcept;
// 값을 쌓고 앞 실행과 견주기다.
Span<const RigNodeType> AccumulateNodes() noexcept;
// 지난 값의 평균과 지난 값이다.
Span<const RigNodeType> SampleNodes() noexcept;
// 목표를 뒤늦게 따라가기다.
Span<const RigNodeType> FollowNodes() noexcept;
// 시간을 세기다.
Span<const RigNodeType> ClockNodes() noexcept;
// 보기마다의 값을 가까움으로 섞기다.
Span<const RigNodeType> RbfNodes() noexcept;
// 방향의 가까움을 읽기다.
Span<const RigNodeType> PoseReaderNodes() noexcept;
// 스플라인을 만들고 읽기다.
Span<const RigNodeType> SplineNodes() noexcept;
// 사슬을 스플라인의 틀에 붙이기다.
Span<const RigNodeType> SplineChainNodes() noexcept;
// World의 충돌을 묻기다.
Span<const RigNodeType> CollisionNodes() noexcept;
// pose의 애니메이션 속성을 읽고 쓰기다.
Span<const RigNodeType> AttributeNodes() noexcept;
// 화면에 그리고 적기다.
Span<const RigNodeType> DebugNodes() noexcept;

} // namespace rocks::rig_nodes
