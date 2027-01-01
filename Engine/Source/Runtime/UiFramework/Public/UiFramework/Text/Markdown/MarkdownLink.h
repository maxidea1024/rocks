#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 마크다운 문서의 링크 하나다. 주소는 MarkdownDocument::Href로 읽는다.
struct MarkdownLink {
    // 링크가 든 글자 블록의 번호다.
    usize block = 0;
    // 문서 저장소 안 구간(byte)이다.
    usize hrefOffset = 0;
    usize hrefLength = 0;
};

} // namespace rocks::ui
