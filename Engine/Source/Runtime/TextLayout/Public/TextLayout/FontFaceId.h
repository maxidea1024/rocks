#pragma once

#include <Core/Containers/SlotArray.h>

namespace rocks::text {

// FontFaceCache의 face 칸 번호와 세대다(Docs/Design/Font 13.3절). 글리프 cache 키·셰이핑 결과·
// 레이블 글리프가 face 포인터 대신 이것을 든다. 빈 값(IsNull)은 face 없음이다. 칸을 다시 쓰면
// 세대가 오르므로 옛 번호는 찾지 못할 뿐 다른 face로 읽히지 않는다. 번호는 발급한 FontFaceCache
// 에만 쓴다.
using FontFaceId = SlotHandle;

} // namespace rocks::text
