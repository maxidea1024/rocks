#pragma once

#include <Core/Guid.h>
#include <Core/Result.h>
#include <PlumeTools/PlumeGraphBuilder.h>

namespace rocks {

// 이미터 그래프의 단계 틀 노드다(Docs/Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md
// 10.20.3절 PUD452): 맵 입력 하나와 단계 출력 넷(이미터 생성·갱신, 입자 생성·갱신). 단계마다 사슬은
// 부르는 쪽이 map에서 시작해 그 출력으로 잇는다(PlumeGraphChain).
struct PlumeEmitterGraphNodes {
    Guid map;
    Guid emitterSpawn;
    Guid emitterUpdate;
    Guid particleSpawn;
    Guid particleUpdate;
};

// graph(Begin을 마친 빈 이미터 문서)에 이미터 단계 틀을 더한다. 오류: 조립의 오류. 중간에
// 실패하면 앞에서 더한 노드가 문서에 남으므로(호출 하나만 되돌린다) 그 문서는 버린다.
//
// 사용 예:
//   auto stages = AddPlumeEmitterStages(graph);
//   PlumeGraphChain spawn(graph, stages.Value().map, "Output");
ROCKS_PLUMETOOLS_API Result<PlumeEmitterGraphNodes>
AddPlumeEmitterStages(PlumeGraphBuilder& graph) noexcept;

} // namespace rocks
