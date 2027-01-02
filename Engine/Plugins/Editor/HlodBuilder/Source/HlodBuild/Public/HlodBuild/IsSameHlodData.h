#pragma once

namespace rocks {

struct HlodDataValues;

// 두 굽기 결과의 내용이 같은지다. 구울 때마다 새것인 publishId와 hlodLevel은 보지 않는다. 표의
// 차례도 같아야 한다. 같은 레벨을 같은 설정으로 구우면 차례가 같다.
//
// 사용 예:
//   if (!IsSameHlodData(previous, plan.data)) { ... 지금 구우면 자료가 달라진다 ... }
ROCKS_HLODBUILD_API bool IsSameHlodData(const HlodDataValues& left,
                                        const HlodDataValues& right) noexcept;

} // namespace rocks
