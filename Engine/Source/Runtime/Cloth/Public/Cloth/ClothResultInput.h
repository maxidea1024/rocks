#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

// 천 결과를 출력 공간으로 꺼낼 때의 입력이다(Docs/Design/ClothSimulation 9.8.4절 — UE
// AppendSimulationData의 OwnerComponent·OverrideComponent 값). 컴포넌트 연결(CX7)이 채우고,
// 시험·도구는 직접 채운다.
//
// 사용 예:
//   ClothResultInput input;
//   input.componentToWorld = context.componentToWorld;
//   input.componentSpaceTransforms = component.ComponentSpaceTransforms();
//   ClothSimResult result(allocator);
//   auto written = solver.GetResult(cloth, input, result);
//
// 수명: 두 span이 가리키는 배열은 GetResult 호출이 끝날 때까지만 살아 있으면 된다.
namespace rocks {

struct ClothResultInput {
    // 컴포넌트 → 월드다(UE Context->ComponentToWorld — 마지막 시뮬레이션 문맥의 값). IsValid여야
    // 한다.
    Transform componentToWorld;
    // 지금 pose의 본마다 컴포넌트 공간 transform이다(UE GetComponentSpaceTransforms — leader
    // pose면 leader 컴포넌트의 것). 천 데이터 referenceBoneIndex(leader map을 거친 번호)가 이 안을
    // 가리켜야 하고 그 칸은 IsValid여야 한다.
    Span<const Transform3f> componentSpaceTransforms;
    // leader pose면 천 메시 본 → leader 본 번호다(UE GetLeaderBoneMap). 비어 있으면 번호를 바꾸지
    // 않는다.
    Span<const int32> leaderBoneMap;
};

} // namespace rocks
