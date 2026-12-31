#pragma once

#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <PlumeTools/PlumeGraphBuilder.h>

namespace rocks {

// 시스템 그래프 하나가 이미터 참조를 둘 수 있는 이미터 수 상한이다(장면 도구 — 시스템 쿠킹은 상한이
// 없다).
inline constexpr usize PlumeSystemGraphMaxEmitters = 8;

// 시스템 그래프의 단계 틀 노드다(Docs/Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md
// 10.20.3절 PUD452): 시스템 생성은 맵 → System.ExecutionState 쓰기(0 — 활성) → 이미터마다 이미터
// 생성 참조 → 출력, 시스템 갱신은 맵 → 이미터마다 이미터 갱신 참조 → 출력이다. 실행 상태를 쓰므로
// SystemStateNotWritten 경고가 나지 않는다(PU4e2c).
struct PlumeSystemGraphNodes {
    Guid spawn;
    Guid update;
    // 이미터 slot마다 참조 노드다(앞 emitterCount개).
    Guid spawnRefs[PlumeSystemGraphMaxEmitters];
    Guid updateRefs[PlumeSystemGraphMaxEmitters];
    usize emitterCount = 0;
};

// graph(Begin을 마친 빈 시스템 문서)에 시스템 단계 틀을 더한다. emitterIds는 시스템의 이미터 slot
// id 차례다(PlumeEmitterSlot::id — 1개 이상 PlumeSystemGraphMaxEmitters개 이하, 아니면
// InvalidArgument). 그 밖의 오류: 조립의 오류. 중간에 실패하면 앞에서 더한 노드가 문서에
// 남으므로(호출 하나만 되돌린다) 그 문서는 버린다.
//
// 사용 예:
//   const Guid emitters[] = {redSlotId, blueSlotId};
//   auto stages = AddPlumeSystemStages(graph, Span<const Guid>(emitters));
ROCKS_PLUMETOOLS_API Result<PlumeSystemGraphNodes>
AddPlumeSystemStages(PlumeGraphBuilder& graph, Span<const Guid> emitterIds) noexcept;

} // namespace rocks
