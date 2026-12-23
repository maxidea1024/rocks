#pragma once

#include <Base/Types.h>

namespace rocks {

// 저장이 빼려는 bulk를 실행 취소가 되찾게 남길지 정하는 값이다(Docs/Design/AssetSystem
// 23.3절). 저장하는 패키지를 건드린 실행 취소 기록(되돌린 것 포함)의 가장 새 id와 가장 오래된 id다.
// 기록이 없으면 둘 다 0이고 아무것도 남기지 않는다.
//
// applied는 기록부가 실행 취소·다시 하기·Cancel을 적용한 횟수다. 앞 저장과 다르면 그 사이에 bulk가
// 되살아났다가 더 새 기록이 다시 지웠을 수 있어 꼬리표를 새로 적는다(23.2절 4).
//
// 사용 예:
//   const BulkRetention retention{.newest = 12, .oldest = 7, .applied = 3};
//   store.PrepareRebind(plan, path, fingerprint, offset, entries, remap, &retention);
struct BulkRetention {
    uint64 newest = 0;
    uint64 oldest = 0;
    uint64 applied = 0;
};

} // namespace rocks
