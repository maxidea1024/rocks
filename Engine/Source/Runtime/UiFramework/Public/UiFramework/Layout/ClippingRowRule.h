#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 넘침 줄(ClippingRow) 항목 하나가 자리를 받는 규칙이다(Docs/Design/RocksStrata 44.4.7절 6 — UE
// FMenuEntryResizeParams). 기본값은 "왼쪽부터 자리를 받고 넘치면 넘침 메뉴로 간다"이다.
//
// 사용 예(오른쪽 끝에 붙는 묶음과 늘 보이는 단추):
//   (void)row.SetItemRule(stretchIndex, {.allowClipping = false, .stretch = true,
//                                        .appearsInOverflow = false});
//   (void)row.SetItemRule(cameraIndex, {.priority = 1100});
struct ClippingRowRule {
    // 높은 항목부터 자리를 받는다. 같으면 왼쪽부터다.
    int32 priority = 0;
    // 거짓이면 폭이 모자라도 잘리지 않는다.
    bool allowClipping = true;
    // 남는 폭을 나눠 받는다(여럿이면 똑같이).
    bool stretch = false;
    // 잘렸을 때 넘침 메뉴에 나오는가다. 거짓인 항목만 잘리면 넘침 버튼을 보이지 않는다.
    bool appearsInOverflow = true;
    bool operator==(const ClippingRowRule&) const noexcept = default;
};

} // namespace rocks::ui
