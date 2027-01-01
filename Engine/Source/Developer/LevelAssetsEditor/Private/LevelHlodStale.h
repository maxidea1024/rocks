#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Text/NamePool.h>
#include <World/Streaming/WorldStreamingSettings.h>

#include "LevelHlodCook.h"

// 구운 뒤에 레벨이 바뀌었는지 본다(Docs/Design/Hlod 5.4절). 쿠킹은 HLOD를 굽지 않으므로 어긋남을
// 알리기만 한다. 메시나 머티리얼만 바뀐 것은 여기서 알 수 없고 굽기 명령의 검사가 찾는다.
namespace rocks::level_detail {

// 낡은 결과 하나를 레벨의 진단으로 둔다. 원인 로그는 부르는 쪽이 남겼다. fail이 거짓이면 경고이고
// 성공, 참이면 진단을 두고 InvalidArgument다. 오류: 그 밖에 할당 실패.
Result<void> ReportStaleHlod(CookContext& context, bool fail, AssetId data) noexcept;

// 읽은 굽기 결과를 지금 셀과 설정에 견주어 다르면 레벨마다 한 번 알린다(ReportStaleHlod). 로그에는
// 종류마다의 수와 앞 세 셀의 이름을 적는다. 보는 것: 구운 뒤에 생긴 셀, 행이 바뀐 셀, 대신할 셀이
// 없어져 뺀 Actor(dropped = state.actors의 번호), 달라진 격자 설정.
// sourceCells는 보통 셀의 id다(셀 번호 순).
//
// 오류(진단은 바깥 레벨의 문맥): 낡았고 state.failOnStale이면 InvalidArgument, 이름 pool 오류, 할당
// 실패.
Result<void> CheckStaleHlod(LevelHlodSplitState& state, NamePool& names,
                            const WorldStreamingSettings& settings, Span<const Guid> sourceCells,
                            Span<const uint32> dropped) noexcept;

} // namespace rocks::level_detail
