#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <HlodBuild/HlodCollectedSources.h>
#include <HlodBuild/HlodLevelScope.h>
#include <HlodBuildInterface/HlodSourceContext.h>

namespace rocks {

class HlodSourceTable;
struct LevelStreamingOwners;

// 셀마다 HLOD 소스를 모아 층으로 나눈다(Docs/Design/Hlod 2.3.1·2.3.2·3.2절). scopes는
// OpenHlodLevelInstances가 연 Level이고 owners는 같은 World를 저장된 행으로 나눈 셀이다. World는
// 바꾸지 않는다. 같은 레벨이면 늘 같은 차례로 낸다.
//
// 예:
//   HlodCollectedSources sources(allocator);
//   if (auto collected = CollectHlodSources(context, scopes.View(), owners, table, sources);
//   !collected) {
//       return collected;
//   }
//   for (const HlodCellSources& cell : sources.cells) { ... }   // 셀과 층마다 HlodActor 하나
//
// 읽지 못한 Component는 out.missing에 담고 나머지를 이어 모은다. 오류: owners의 Actor나 배치가
// World에 없음 CorruptData(Error 로그. 레벨을 다시 저장해야 한다), 할당 실패. 실패하면 out은 쓸 수
// 없다.
ROCKS_HLODBUILD_API Result<void> CollectHlodSources(const HlodSourceContext& context,
                                                    Span<const HlodLevelScope> scopes,
                                                    const LevelStreamingOwners& owners,
                                                    const HlodSourceTable& table,
                                                    HlodCollectedSources& out) noexcept;

} // namespace rocks
