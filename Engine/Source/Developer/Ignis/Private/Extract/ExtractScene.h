#pragma once

#include <Core/Result.h>

namespace rocks {

struct BakeExtractOptions;
struct BakeExtractResult;

} // namespace rocks

namespace rocks::bake_extract {

class ExtractGameLane;

// 굽기 장면을 추출한다. World와 패키지는 lane으로만 만지므로, 맡기는 창구를 주면 어느 스레드에서
// 불러도 된다. 그때 options의 World 쪽 값(buildLevels·profile·formats)은 돌아올 때까지 바뀌지
// 않아야 한다. 나머지 계약은 ExtractBakeScene과 같다. 다만 추출이 연 패키지를 닫는 것은 창구의
// 몫이다. 바로 하는 창구는 닫지 않으므로 부른 쪽이 닫는다.
//
// options.packages는 읽지 않는다(창구의 것을 쓴다). 오류: ExtractBakeScene과 같고, 창구가 닫혔거나
// options.cancel이 취소됐으면 Cancelled다. options.cache가 있고 추출하는 사이에 읽은 에셋이
// 바뀌었으면 NotReady다. 실패하면 out은 빈 결과다.
ROCKS_IGNIS_API Result<void> ExtractScene(ExtractGameLane& lane, const BakeExtractOptions& options,
                                          BakeExtractResult& out) noexcept;

} // namespace rocks::bake_extract
