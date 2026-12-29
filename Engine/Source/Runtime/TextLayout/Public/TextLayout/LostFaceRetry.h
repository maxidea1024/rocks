#pragma once

#include <TextLayout/FontFaceCache.h>

namespace rocks::text {

// 셰이핑·metric 계산 call을 부르고, 열린 face를 새로 잃어서 실패했으면 다시 부른다(Docs/Design/Font
// 13.4절). 잃은 face는 cache가 기억하므로 다음 호출은 다른 face를 고른다. 되풀이할 때마다 face가
// 하나 이상 빠지므로 face 수 안에서 끝난다. call은 Result를 돌려주고 처음부터 다시 시작할 수 있어야
// 한다. ShapeText·ShapeParagraphRuns·LineMetrics는 스스로 되풀이하므로, 셰이핑한 글리프를
// 래스터까지 하는 쪽이 전체를 감쌀 때 쓴다.
//
// 사용 예:
//   return text::RetryLostFaces(faces, [&]() noexcept { return ShapeAndRasterize(label); });
template <typename Call>
auto RetryLostFaces(FontFaceCache& faces, Call&& call) noexcept -> decltype(call()) {
    for (;;) {
        auto result = call();
        if (result || faces.CollectLostFaces() == 0) {
            return result;
        }
    }
}

} // namespace rocks::text
