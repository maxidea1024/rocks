#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <HlodBuild/HlodMissingSource.h>
#include <HlodBuildInterface/HlodSource.h>
#include <HlodBuildInterface/HlodSourceContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class HlodSourceTable;

// 앞 단계의 대신(HlodActor)을 다음 단계의 소스로 바꿔 out 뒤에 더한다(Docs/Design/Hlod 3.3절).
// context.world는 대신이 있는 HlodLevelDraft의 World이고 Settle된 것이어야 한다. 더한
// 소스는 0단계처럼 Actor의 ID와 Component 이름 차례다(actors의 차례와 무관하다). Component가 없는
// 대신은 소스를 내지 않는다.
//
// 0단계와 달리 숨김과 includeInHlod를 보지 않는다. 대신은 늘 숨겨 저장하고, 모두 소스가 된다.
//
// 사용 예:
//   auto collected = CollectHlodStandInSources(context, actors, table, sources, missing);
//
// 읽지 못하거나 변환이 없는 Component는 missing에 담는다(cell은 0). 오류: HlodActor가 아님
// InvalidArgument, 할당 실패.
ROCKS_HLODBUILD_API Result<void>
CollectHlodStandInSources(const HlodSourceContext& context, Span<const ObjectHandle> actors,
                          const HlodSourceTable& table, Array<HlodSource>& out,
                          Array<HlodMissingSource>& missing) noexcept;

} // namespace rocks
