#pragma once

#include <Base/Types.h>

namespace rocks::ui::gallery {

// Lists 탭 숫자 항목이다(Docs/Design/UiToolkit 39.2절 — UE SListGalleryWidget의 TSharedPtr<int32>
// 배열). 키는 더할 때마다 늘어나는 번호라 같은 값이 다시 들어와도 겹치지 않는다(UE는 Add가 지금
// 개수를 값으로 넣어 값이 겹칠 수 있다 — 값은 UE와 같게 둔다).
struct NumberItem {
    uint64 key = 0;
    int32 value = 0;
};

} // namespace rocks::ui::gallery
