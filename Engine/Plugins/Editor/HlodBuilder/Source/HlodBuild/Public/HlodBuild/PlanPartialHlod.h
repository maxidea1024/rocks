#pragma once

#include <Core/Result.h>
#include <HlodBuild/HlodPartialChoice.h>
#include <HlodBuild/HlodPartialPlan.h>

namespace rocks {

class NamePool;
struct HlodStandInPlan;
struct LevelStreamingOwners;
struct WorldStreamingSettings;

// 고른 것만 구울 때 대신마다 굽는지 잇는지 정한다(Docs/Design/Hlod 3.7.1절). plan은 같은 partial로
// 만든 PlanHlodStandIns의 결과다. 앞 결과를 그때의 상자로 다시 나누어 소스의 목록이 그대로인지
// 본다. 전역 상태, 파일, 로그를 쓰지 않는다. 앞 HLOD 레벨과 에셋은 HlodStandInRun::CheckKept가
// 본다.
//
// 사용 예:
//   HlodPartialPlan scopes(allocator);
//   if (auto planned = PlanPartialHlod(settings, names, owners, plan, {choice, previous}, scopes);
//       !planned) {
//       return planned;
//   }
//   if (scopes.problem != HlodPartialProblem::None) { ... 전체를 구우라고 알린다 ... }
//
// 오류: 격자 이름을 읽지 못함, 할당 실패.
ROCKS_HLODBUILD_API Result<void>
PlanPartialHlod(const WorldStreamingSettings& settings, NamePool& names,
                const LevelStreamingOwners& owners, const HlodStandInPlan& plan,
                const HlodPartialChoice& partial, HlodPartialPlan& out) noexcept;

} // namespace rocks
