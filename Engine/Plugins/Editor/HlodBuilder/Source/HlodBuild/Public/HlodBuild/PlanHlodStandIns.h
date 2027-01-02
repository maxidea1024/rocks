#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <HlodBuild/HlodLayerParent.h>
#include <HlodBuild/HlodStandInPlan.h>

namespace rocks {

class NamePool;
struct HlodCollectedSources;
struct HlodPartialChoice;
struct LevelStreamingOwners;
struct WorldStreamingSettings;

// 모든 단계의 셀과 대신을 굽기 전에 정한다(Docs/Design/Hlod 3.3절). 소스의 상자만 보므로 굽는
// 결과에 기대지 않는다. 쿠킹과 같은 함수로 나누어 셀이 같다. 전역 상태, 파일, 로그를 쓰지 않는다.
//
// settings는 맵의 스트리밍 설정이고 owners와 collected는 그 맵에서 모은 것이다. layers에는 쓰인
// 층과 그 위의 부모가 모두 있어야 한다. 부모 사슬은 CheckHlodLayerChain을 지난 것이어야 한다.
//
// partial을 주면 고르지 않은 단계 0의 대신은 앞 결과의 상자를 쓴다(3.7.1절). 쿠킹이 기록의 상자로
// 다시 나누므로, 잇는 대신은 구울 때의 상자로 나눠야 셀이 같다.
//
// 사용 예:
//   HlodStandInPlan plan(allocator);
//   if (auto planned = PlanHlodStandIns(settings, names, owners, collected, layers, plan);
//       !planned) {
//       return planned;
//   }
//   if (plan.problem != HlodGridProblem::None) { ... InvalidHlodSetup ... }
//
// 오류: layers에 없는 층 NotFound, 단계가 MaxHlodStages를 넘음 CapacityExceeded, PlanHlodGrids와
// PlanHlodCells의 오류, 할당 실패. 실패하거나 problem이 있으면 plan의 표는 쓸 수 없다.
ROCKS_HLODBUILD_API Result<void>
PlanHlodStandIns(const WorldStreamingSettings& settings, NamePool& names,
                 const LevelStreamingOwners& owners, const HlodCollectedSources& collected,
                 Span<const HlodLayerParent> layers, HlodStandInPlan& out,
                 const HlodPartialChoice* partial = nullptr) noexcept;

} // namespace rocks
